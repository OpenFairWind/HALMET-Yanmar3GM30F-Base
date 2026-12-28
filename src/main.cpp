// HALMET firmware for a Yanmar 3GM30F engine.
//
// This file wires the whole application together. It is a good place to
// start reading the project, because it shows the complete path of every
// measurement, from the physical input pin to the network outputs:
//
//   physical input  ->  sensor object  ->  (transforms)  ->  outputs
//   (pin, ADC)          (produces values)                  (Signal K,
//                                                           NMEA 2000,
//                                                           OLED display)
//
// What is measured:
//   - A1: fuel tank sender (resistive), read through the ADS1115 ADC.
//   - A2: ignition-switched panel voltage (key on/off, alternator charging).
//   - D1: tacho (engine speed), counted with the ESP32 PCNT peripheral.
//   - D2, D3, D4: alarm switches (saildrive seal, water temperature, oil
//     pressure).
//   - 1-Wire: four DS18B20 temperature sensors (seawater inlet, exhaust outlet,
//     engine room, alternator).
//
// A key idea to understand before reading on: SensESP is a *reactive*
// framework. Instead of writing a big loop that polls every sensor, you build
// a graph of objects once, in setup(). A "producer" (for example a sensor)
// emits values, and every "consumer" connected to it with connect_to() is
// called automatically whenever a new value appears. After setup() has built
// the graph, the program simply runs the event loop forever.
//
// See README.md and the docs/ folder for wiring, data model and calibration.

// Compile-time feature switches. A #define that is commented out makes the
// preprocessor drop every block guarded by "#ifdef <name>", so the disabled
// feature costs no flash or RAM at all.

// Comment out this line to disable NMEA 2000 output.
#define ENABLE_NMEA2000_OUTPUT

// Comment out this line to disable Signal K support. At the moment, disabling
// Signal K support also disables all WiFi functionality.
#define ENABLE_SIGNALK

// Third-party drivers: the ADS1115 analog-to-digital converter and the SSD1306
// OLED display (Adafruit_GFX is the graphics layer the display driver uses).
#include <Adafruit_ADS1X15.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#include <algorithm>
#include <iterator>
#include <memory>

// Project-local NMEA 2000 driver that also counts transmitted messages.
#include "counting_nmea2000.h"

// SensESP framework headers. Each one provides a building block of the
// producer/consumer graph described at the top of this file.
#include "n2k_senders.h"
#include "sensesp/net/discovery.h"
#include "sensesp/sensors/analog_input.h"
#include "sensesp/sensors/digital_input.h"
#include "sensesp/sensors/sensor.h"
#include "sensesp/signalk/signalk_output.h"
#include "sensesp/system/lambda_consumer.h"
#include "sensesp/system/observablevalue.h"
#include "sensesp/system/system_status_led.h"
#include "sensesp/transforms/lambda_transform.h"
#include "sensesp/transforms/linear.h"
#include "sensesp/ui/config_item.h"
#include "sensesp/ui/status_page_item.h"
#include "sensesp/ui/ui_controls.h"
// SensESP offers two "app builders". The full one (SensESPAppBuilder) sets up
// WiFi, the web UI and the Signal K connection for you. The minimal one sets
// up almost nothing, so the #else branch must include the web handlers that we
// add by hand later in setup(). BUILDER_CLASS lets the rest of the code use the
// same name whichever builder is selected.
#ifdef ENABLE_SIGNALK
#include "sensesp_app_builder.h"
#define BUILDER_CLASS SensESPAppBuilder
#else
#include "sensesp/net/web/app_command_handler.h"
#include "sensesp/net/web/base_command_handler.h"
#include "sensesp/net/web/config_handler.h"
#include "sensesp/net/web/static_file_handler.h"
#include "sensesp_minimal_app_builder.h"
#define BUILDER_CLASS SensESPMinimalAppBuilder
#endif

// HALMET board helpers that live in this repository (src/halmet_*).
#include "halmet_analog.h"
#include "halmet_const.h"
#include "halmet_digital.h"
#include "halmet_display.h"
#include "halmet_serial.h"
#include "halmet_temperature.h"
#include "sensesp/net/http_server.h"
#include "sensesp/net/networking.h"

// Let us write ObservableValue instead of sensesp::ObservableValue, and so on.
using namespace sensesp;
using namespace halmet;

#ifndef ENABLE_SIGNALK
// SensESPMinimalApp creates none of these; the web UI needs them.
// They are global so that they live for the whole run of the program.
std::shared_ptr<SensESPMinimalApp> sensesp_app;
std::shared_ptr<Networking> networking;
std::shared_ptr<MDNSDiscovery> mdns_discovery;
std::shared_ptr<HTTPServer> http_server;
std::shared_ptr<SystemStatusLed> system_status_led;
#endif

/////////////////////////////////////////////////////////////////////
// Declare some global variables required for the firmware operation.
//
// Why globals? Most values below are shared between several callbacks
// (lambdas) created in setup(). Callbacks run later, from the event loop,
// long after the code that created them has moved on, so the data they share
// must outlive any single function call. "static" at file scope keeps a
// variable private to this file.

#ifdef ENABLE_NMEA2000_OUTPUT
CountingNMEA2000* nmea2000;
// elapsedMillis is a number of milliseconds that grows by itself; writing 0 to
// it restarts the count. The watchdog below uses it to detect bus silence.
elapsedMillis n2k_time_since_rx = 0;
// Received-message counter shown on the status page.
ObservableValue<int> n2k_rx_counter{0};
#endif

TwoWire* i2c;              // The I2C bus shared by the ADS1115 and the OLED.
Adafruit_SSD1306* display;  // Stays unset if no display is fitted.

// Store alarm states in an array for local display output:
// [0] not charging, [1] saildrive seal, [2] water temperature, [3] oil pressure
bool alarm_states[4] = {false, false, false, false};

// Raw (ungated) alarm input levels: true when the input pin reads LOW.
// "Raw" means "exactly what the wire says". A raw alarm is NOT yet a real
// alarm: with the key off, every alarm line reads LOW (see the digital alarm
// inputs section). The engine state section turns raw levels into trustworthy,
// "gated" alarms.
static bool raw_saildrive_alarm = false;
static bool raw_temperature_alarm = false;
static bool raw_oil_alarm = false;

// Engine state derived from A2 (panel 12 V) and D1 (tacho).
static bool ignition_on = false;
static bool charging = false;
// True while the tacho reads above the running threshold.
static bool tacho_turning = false;
// True while A2 is at alternator output level (above the plain charging
// threshold, so battery surface charge does not count).
static bool alternator_output = false;
// millis() when the engine started counting as running WITHOUT the tacho
// (forced non-zero), or 0. Used to confirm a tacho loss before the oil
// pressure alarm trusts the alternator alone.
static unsigned long no_tacho_since = 0;
// millis() when the engine was first seen running (forced non-zero), or 0.
// Storing a start time instead of a flag lets us ask "how long has the engine
// been running?", which the oil pressure and charging delays need.
static unsigned long running_since = 0;

// Gated outputs, re-emitted every 500 ms by the engine state section.
// An ObservableValue is a variable that is also a producer: every call to
// set() notifies everything connected to it (Signal K and NMEA 2000 outputs).
static ObservableValue<bool> ignition_state{false};
static ObservableValue<bool> engine_running{false};
static ObservableValue<bool> charging_state{false};
static ObservableValue<bool> saildrive_alarm{false};
static ObservableValue<bool> temperature_alarm{false};
static ObservableValue<bool> oil_pressure_alarm{false};
static ObservableValue<bool> not_charging_alarm{false};

// Set the ADS1115 GAIN to adjust the analog input voltage range.
// On HALMET, this refers to the voltage range of the ADS1115 input
// AFTER the 33.3/3.3 voltage divider.
//
// The trade-off: a higher gain gives finer resolution (smaller mV per bit) but
// a smaller input range. Pick the highest gain whose range still covers the
// largest voltage you expect after the divider.

// GAIN_TWOTHIRDS: 2/3x gain +/- 6.144V  1 bit = 3mV      0.1875mV (default)
// GAIN_ONE:       1x gain   +/- 4.096V  1 bit = 2mV      0.125mV
// GAIN_TWO:       2x gain   +/- 2.048V  1 bit = 1mV      0.0625mV
// GAIN_FOUR:      4x gain   +/- 1.024V  1 bit = 0.5mV    0.03125mV
// GAIN_EIGHT:     8x gain   +/- 0.512V  1 bit = 0.25mV   0.015625mV
// GAIN_SIXTEEN:   16x gain  +/- 0.256V  1 bit = 0.125mV  0.0078125mV

// GAIN_ONE (+/- 4.096 V at the ADC) covers about 40 V at the HALMET terminal,
// comfortably above the ~14 V seen on a charging 12 V system.
const adsGain_t kADS1115Gain = GAIN_ONE;

/////////////////////////////////////////////////////////////////////
// Test output pin configuration. If ENABLE_TEST_OUTPUT_PIN is defined,
// GPIO 33 will output a pulse wave at 380 Hz with a 50% duty cycle.
// If this output and GND are connected to one of the digital inputs, it can
// be used to test that the frequency counter functionality is working.
#define ENABLE_TEST_OUTPUT_PIN
#ifdef ENABLE_TEST_OUTPUT_PIN
const int kTestOutputPin = GPIO_NUM_33;
// With the default pulse rate of 100 pulses per revolution (configured in
// halmet_digital.cpp), this frequency corresponds to 3.8 r/s or about 228 rpm.
const int kTestOutputFrequency = 380;
#endif

/////////////////////////////////////////////////////////////////////
// The setup function performs one-time application initialization.
//
// The Arduino runtime calls setup() once at boot. Here it builds the whole
// producer/consumer graph and then, at the very end, never returns: see the
// comment above the final while loop for the reason.
void setup() {
  SetupLogging(ESP_LOG_DEBUG);

  // These calls can be used for fine-grained control over the logging level.
  // esp_log_level_set("*", esp_log_level_t::ESP_LOG_DEBUG);

  // The serial port is where debug messages appear (pio device monitor).
  Serial.begin(115200);

  /////////////////////////////////////////////////////////////////////
  // Initialize the application framework

  // Construct the global SensESPApp() object
  //
  // This uses the "builder" pattern: each set_...() call configures one option
  // and returns the builder again, so the calls can be chained. get_app()
  // finally creates the application object with all the chosen options.
  BUILDER_CLASS builder;
  sensesp_app = (&builder)
                    // EDIT: Set a custom hostname for the app.
                    ->set_hostname("Yanmar3GM30F")
                    // EDIT: Optionally, hard-code the WiFi and Signal K server
                    // settings. This is normally not needed. These three calls
                    // exist only on SensESPAppBuilder and do not compile when
                    // ENABLE_SIGNALK is commented out (SensESPMinimalAppBuilder).
                    //->set_wifi("My WiFi SSID", "my_wifi_password")
                    //->set_sk_server("192.168.10.3", 80)
                    // EDIT: Enable OTA updates with a password.
                    //->enable_ota("my_ota_password")
                    ->get_app();

  // Disable WiFi modem power save. The Arduino core defaults to
  // WIFI_PS_MIN_MODEM in station mode, so the radio only wakes on router
  // beacons and each incoming packet waits 100-300 ms: the web UI becomes very
  // slow once the device joins an infrastructure network (soft-AP mode is
  // unaffected). Costs roughly 20-30 mA extra while connected.
  WiFi.setSleep(false);

#ifndef ENABLE_SIGNALK
  // Initialize components that would normally be present in SensESPApp
  networking = std::make_shared<Networking>("/System/WiFi Settings", "", "");
  mdns_discovery = std::make_shared<MDNSDiscovery>();
  http_server = std::make_shared<HTTPServer>();
  // Nothing drives the LED here; SensESPApp is what connects it to the
  // system status controller.
  system_status_led = std::make_shared<SystemStatusLed>(LED_BUILTIN);
  add_static_file_handlers(http_server);
  add_base_app_http_command_handlers(http_server);
  add_app_http_command_handlers(http_server, networking);
  add_config_handlers(http_server);
#endif

  // initialize the I2C bus
  // I2C is a two-wire bus (data SDA + clock SCL) on which several chips share
  // the same wires and are told apart by their address. Here it carries the
  // ADS1115 ADC and the optional OLED display.
  i2c = new TwoWire(0);
  i2c->begin(kSDAPin, kSCLPin);

  // Initialize ADS1115
  // The ESP32's own ADC is noisy and non-linear, so HALMET uses this external
  // 16-bit ADC for the four analog inputs A1..A4.
  auto ads1115 = new Adafruit_ADS1115();

  ads1115->setGain(kADS1115Gain);
  bool ads_initialized = ads1115->begin(kADS1115Address, i2c);
  if (!ads_initialized) {
    // Without A2 there is no ignition state, so no alarm can be raised. The
    // reads keep retrying and recover if the ADC starts answering.
    ESP_LOGE("HALMET", "ADS1115 not found: engine alarms are inactive");
  }

#ifdef ENABLE_TEST_OUTPUT_PIN
  // The LEDC peripheral is meant for dimming LEDs, but it is really a hardware
  // PWM generator: once started it produces the square wave on its own, with
  // no CPU work.
  pinMode(kTestOutputPin, OUTPUT);
  // Set the LEDC peripheral to a 13-bit resolution
  ledcAttach(kTestOutputPin, kTestOutputFrequency, 13);
  // Set the duty cycle to 50%
  // Duty cycle value is calculated based on the resolution
  // For 13-bit resolution, max value is 8191, so 50% is 4096
  ledcWrite(kTestOutputPin, 4096);
#endif

#ifdef ENABLE_NMEA2000_OUTPUT
  /////////////////////////////////////////////////////////////////////
  // Initialize NMEA 2000 functionality
  //
  // NMEA 2000 is the marine instrument network, built on the CAN bus. Data
  // travels in numbered message types called PGNs (Parameter Group Numbers),
  // for example PGN 127488 for fast engine data such as rpm.

  nmea2000 = new CountingNMEA2000(kCANTxPin, kCANRxPin);

  // The send buffer was reduced from this example's earlier 250 frames to 96
  // (about 2.5 KB) to reclaim contiguous heap for the mbedTLS record
  // allocation -- raising it back can reintroduce MBEDTLS_ERR_SSL_ALLOC_FAILED;
  // re-check the largest free block on the status page before doing so. The
  // receive side is not set: NMEA2000_twai uses fixed 40-entry TWAI queues and
  // ignores SetN2kCANReceiveFrameBufSize.
  nmea2000->SetN2kCANSendFrameBufSize(96);

  // Set Product information
  // This is how the device introduces itself to chart plotters and displays
  // on the bus (it appears in their "device list").
  // EDIT: Change the values below to match your device.
  nmea2000->SetProductInformation(
      "20261212",  // Manufacturer's Model serial code (max 32 chars)
      104,         // Manufacturer's product code
      "Yanmar3GM30F",    // Manufacturer's Model ID (max 33 chars)
      "1.0.0",     // Manufacturer's Software version code (max 40 chars)
      "1.0.0"      // Manufacturer's Model version (max 24 chars)
  );

  // For device class/function information, see:
  // http://www.nmea.org/Assets/20120726%20nmea%202000%20class%20&%20function%20codes%20v%202.00.pdf

  // For mfg registration list, see:
  // https://actisense.com/nmea-certified-product-providers/
  // The format is inconvenient, but the manufacturer code below should be
  // one not already on the list.

  // EDIT: Change the class and function values below to match your device.
  nmea2000->SetDeviceInformation(
      GetBoardSerialNumber(),  // Unique number. Use e.g. Serial number.
      140,                     // Device function: Engine
      50,                      // Device class: Propulsion
      172);                   // Manufacturer code (2046 generic DIY)

  // NodeOnly: this device sends and receives its own messages but does not
  // act as a gateway. 71 is only the preferred address: if another device
  // already uses it, the address-claim procedure picks a free one.
  nmea2000->SetMode(tNMEA2000::N2km_NodeOnly,
                    71  // Default N2k node address
  );
  // Do not copy bus traffic to the serial port; it would flood the log.
  nmea2000->EnableForward(false);

  // Count received N2K messages and feed the watchdog.
  // The lambda (an unnamed function written in place) is called for every
  // message received. Resetting n2k_time_since_rx proves the bus is alive.
  nmea2000->SetMsgHandler([](const tN2kMsg&) {
    n2k_rx_counter.set(n2k_rx_counter.get() + 1);
    n2k_time_since_rx = 0;
  });

  nmea2000->Open();

  // No need to parse the messages at every single loop iteration; 1 ms will do
  // onRepeat(interval, callback) is the event-loop way of saying "run this
  // periodically". It replaces the delay()-based timing used in simple Arduino
  // sketches, which would block every other task.
  event_loop()->onRepeat(1, []() { nmea2000->ParseMessages(); });

  // NMEA 2000 message counters on the status page. TX is tallied by
  // CountingNMEA2000 on each accepted SendMsg; RX by the handler above.
  // connect_to() copies these shared_ptrs into the producer's observer list, so
  // they keep themselves alive.
  auto n2k_rx_status = std::make_shared<StatusPageItem<int>>(
      "NMEA 2000 Received Messages", 0, "NMEA 2000", 300);
  n2k_rx_counter.connect_to(n2k_rx_status);
  auto n2k_tx_status = std::make_shared<StatusPageItem<int>>(
      "NMEA 2000 Transmitted Messages", 0, "NMEA 2000", 310);
  nmea2000->tx_count_.connect_to(n2k_tx_status);
#endif  // ENABLE_NMEA2000_OUTPUT

  // Initialize the OLED display
  // The display is optional: the result tells the rest of setup() whether to
  // connect anything to it.
  bool display_present = InitializeSSD1306(sensesp_app->get(), &display, i2c);

  ///////////////////////////////////////////////////////////////////
  // Analog inputs

  // A plain variable mirroring the ENABLE_SIGNALK switch, so it can be passed
  // as an ordinary argument to the helper functions below.
#ifdef ENABLE_SIGNALK
  bool enable_signalk_output = true;
#else
  bool enable_signalk_output = false;
#endif

  // Connect the tank senders.
  // ConnectTankSender (src/halmet_analog.cpp) reads ADS1115 channel 0 (A1),
  // converts the sender resistance into a tank level from 0.0 (empty) to 1.0
  // (full) through a calibration curve, and publishes it to Signal K under
  // tanks.fuel.main (currentLevel and currentVolume). It returns the producer
  // of the level (despite the variable name, not the volume), so we can connect
  // more consumers to it below.
  // EDIT: To enable more tanks, uncomment the lines below.
  auto tank_a1_volume = ConnectTankSender(ads1115, 0, "Fuel", "fuel.main", 3000,
                                          enable_signalk_output);
  // auto tank_a2_volume = ConnectTankSender(ads1115, 1, "A2");
  // auto tank_a3_volume = ConnectTankSender(ads1115, 2, "A3");
  // auto tank_a4_volume = ConnectTankSender(ads1115, 3, "A4");

#ifdef ENABLE_NMEA2000_OUTPUT
  // Tank 1, instance 0. Capacity 200 liters. You can change the capacity
  // in the web UI as well.
  // EDIT: Make sure this matches your tank configuration above.
  N2kFluidLevelSender* tank_a1_sender = new N2kFluidLevelSender(
      "/Tanks/Fuel/NMEA 2000", 0, N2kft_Fuel, 200, nmea2000);

  // ConfigItem makes an object's settings editable in the web UI. The string
  // "/Tanks/Fuel/NMEA 2000" above is the key under which those settings are
  // saved in flash; renaming it would reset them on devices in the field.
  ConfigItem(tank_a1_sender)
      ->set_title("Tank A1 NMEA 2000")
      ->set_description("NMEA 2000 tank sender for tank A1")
      ->set_sort_order(3005);

  // One producer, many consumers: the same tank level now feeds Signal K
  // (inside ConnectTankSender), NMEA 2000 (here) and the display (below).
  tank_a1_volume->connect_to(&(tank_a1_sender->tank_level_));
#endif  // ENABLE_NMEA2000_OUTPUT

  if (display_present) {
    // A LambdaConsumer is the simplest consumer: it calls your function with
    // every new value. Here it prints the level as a percentage on line 2.
    // EDIT: Duplicate the lines below to make the display show all your tanks.
    tank_a1_volume->connect_to(new LambdaConsumer<float>(
        [](float value) { PrintValue(display, 2, "Tank A1", 100 * value); }));
  }

  // Read the voltage level of analog input A2
  // On this engine A2 is wired to the ignition-switched panel 12 V. It is the
  // input that tells us whether the key is on and whether the alternator is
  // charging (see the engine state section below).
  auto a2_voltage = new ADS1115VoltageInput(ads1115, 1, "/Voltage A2");

  ConfigItem(a2_voltage)
      ->set_title("Analog Voltage A2")
      ->set_description("Voltage level of analog input A2")
      ->set_sort_order(3000);

  // Print every reading to the serial log: handy on the bench.
  a2_voltage->connect_to(new LambdaConsumer<float>(
      [](float value) { debugD("Voltage A2: %f", value); }));

  if (display_present) {
    // Show the panel voltage on line 6, in volts.
    a2_voltage->connect_to(new LambdaConsumer<float>([](float value) {
      PrintValue(display, 6, "A2", String(value, 1) + " V");
    }));
  }

#ifdef ENABLE_SIGNALK
  // Ignition-switched panel supply = engine alternator potential
  // (same value as PGN 127489 "alternator potential").
  auto a2_sk_output = new SKOutputFloat(
      "propulsion.main.alternatorVoltage",
      "/Engine State/Panel Voltage SK Path",
      new SKMetadata("V", "Alternator voltage",
                     "Ignition-switched panel supply: 0 V key off, "
                     "~12 V key on, ~14 V charging"));
  ConfigItem(a2_sk_output)
      ->set_title("Panel Voltage Signal K Path")
      ->set_sort_order(3020);
  a2_voltage->connect_to(a2_sk_output);
#endif

  ///////////////////////////////////////////////////////////////////
  // 1-Wire temperature sensors
  //
  // Four DS18B20 sensors share the data line of the 1-Wire header (GPIO 4).
  // They are told apart by their factory address, not by their position on the
  // cable: check once, in the web UI, that each name got the right sensor (see
  // docs/configuration-and-calibration.md). They are measurements only and
  // raise no alarm.
  // EDIT: Add, remove or rename sensors here. The name is part of the config
  // path, so renaming a sensor resets its settings.
  auto temperatures = ConnectTemperatureSensors(
      kOneWirePin,
      {
          {"Seawater Inlet", "propulsion.main.seawaterInletTemperature",
           "Raw water entering the engine cooling circuit", 3100},
          {"Exhaust Outlet", "propulsion.main.exhaustTemperature",
           "Seawater and exhaust gas mix after the mixing elbow", 3110},
          {"Engine Room", "environment.inside.engineRoom.temperature",
           "Air in the engine compartment", 3120},
          {"Alternator", "electrical.alternators.main.temperature",
           "Alternator case", 3130},
      },
      enable_signalk_output);

#ifdef ENABLE_NMEA2000_OUTPUT
  // Each temperature is sent as PGN 130316, in the same order as above. The
  // source type tells displays what is measured. NMEA 2000 has none for an
  // alternator, so that one uses a user-defined number.
  // EDIT: Keep this list in step with the sensors above. Instances and source
  // types can also be changed in the web UI.
  const uint8_t kAlternatorTempSource = 129;
  const struct {
    const char* config_path;
    const char* title;
    uint8_t source;
  } n2k_temperatures[] = {
      {"/NMEA 2000/Temperature Seawater Inlet",
       "Seawater Inlet Temperature NMEA 2000", N2kts_SeaTemperature},
      {"/NMEA 2000/Temperature Exhaust Outlet",
       "Exhaust Outlet Temperature NMEA 2000", N2kts_ExhaustGasTemperature},
      {"/NMEA 2000/Temperature Engine Room",
       "Engine Room Temperature NMEA 2000", N2kts_EngineRoomTemperature},
      {"/NMEA 2000/Temperature Alternator", "Alternator Temperature NMEA 2000",
       kAlternatorTempSource},
  };
  for (size_t i = 0; i < temperatures.size() && i < std::size(n2k_temperatures);
       i++) {
    const auto& output = n2k_temperatures[i];
    // Instances 0 to 3, in list order.
    auto sender = new N2kTemperatureSender(output.config_path, i, output.source,
                                           nmea2000);
    ConfigItem(sender)
        ->set_title(output.title)
        ->set_description("NMEA 2000 temperature, PGN 130316")
        ->set_sort_order(3102 + 10 * i);
    temperatures[i]->connect_to(new LambdaConsumer<float>(
        [sender](float value) { sender->set_temperature(value); }));
  }
#endif  // ENABLE_NMEA2000_OUTPUT

  ///////////////////////////////////////////////////////////////////
  // Digital alarm inputs
  //
  // Yanmar 3GM30F harness, HALMET wired in parallel with the cockpit panel:
  //   D2  saildrive seal alarm     (green-yellow)
  //   D3  water temperature alarm  (blue-white)
  //   D4  oil pressure alarm       (yellow-white)
  // Each sender switch closes to engine GND on alarm, so pin LOW = alarm and
  // HIGH = OK. The lines are pulled up only through the panel bulbs, which
  // are fed from the ignition-switched 12 V: with the key off every line reads
  // LOW. The oil pressure switch is also closed at key-on and while cranking.
  // The raw levels are therefore only stored here; the gated alarms are
  // computed in the engine state section below.
  //
  // The raw Signal K output of ConnectAlarmSender (alarm.Dx) is disabled.

  // EDIT: More alarm inputs can be defined by duplicating the lines below.
  // Make sure to not define a pin for both a tacho and an alarm.
  auto alarm_d2_input = ConnectAlarmSender(kDigitalInputPin2, "D2", false);
  auto alarm_d3_input = ConnectAlarmSender(kDigitalInputPin3, "D3", false);
  auto alarm_d4_input = ConnectAlarmSender(kDigitalInputPin4, "D4", false);

  // Each input emits the pin level (true = HIGH). Because the switches are
  // active-low, "!level" turns "pin is LOW" into "raw alarm is true".
  alarm_d2_input->connect_to(
      new LambdaConsumer<bool>([](bool level) { raw_saildrive_alarm = !level; }));
  alarm_d3_input->connect_to(new LambdaConsumer<bool>(
      [](bool level) { raw_temperature_alarm = !level; }));
  alarm_d4_input->connect_to(
      new LambdaConsumer<bool>([](bool level) { raw_oil_alarm = !level; }));

#ifdef ENABLE_NMEA2000_OUTPUT
  // Connected to the gated alarms in the engine state section below.
  // "Dynamic" engine parameters travel in PGN 127489: temperatures,
  // alternator voltage and a set of alarm bits, sent about once per second.
  N2kEngineParameterDynamicSender* engine_dynamic_sender =
      new N2kEngineParameterDynamicSender("/NMEA 2000/Engine 1 Dynamic", 0,
                                          nmea2000);

  ConfigItem(engine_dynamic_sender)
      ->set_title("Engine 1 Dynamic")
      ->set_description("NMEA 2000 dynamic engine parameters for engine 1")
      ->set_sort_order(3010);
#endif  // ENABLE_NMEA2000_OUTPUT

  ///////////////////////////////////////////////////////////////////
  // Digital tacho inputs

  // Connect the tacho senders. Engine name is "main".
  // ConnectTachoSender (src/halmet_digital.cpp) counts pulses with the PCNT
  // hardware counter and divides by the pulses-per-revolution setting, so the
  // value it emits is engine speed in revolutions per SECOND (Hz), the unit
  // used by both Signal K and NMEA 2000. Multiply by 60 to get rpm.
  // EDIT: More tacho inputs can be defined by duplicating the line below.
  auto tacho_d1_frequency =
      ConnectTachoSender(kDigitalInputPin1, "main", enable_signalk_output);

#ifdef ENABLE_NMEA2000_OUTPUT
  // Connect outputs to the N2k senders.
  // "Rapid update" engine parameters travel in PGN 127488, sent several times
  // per second because rpm changes quickly.
  // EDIT: Make sure this matches your tacho configuration above.
  //       Duplicate the lines below to connect more tachos, but be sure to
  //       use different engine instances.
  N2kEngineParameterRapidSender* engine_rapid_sender =
      new N2kEngineParameterRapidSender("/NMEA 2000/Engine 1 Rapid Update", 0,
                                        nmea2000);  // Engine 1, instance 0

  ConfigItem(engine_rapid_sender)
      ->set_title("Engine 1 Rapid Update")
      ->set_description("NMEA 2000 rapid update engine parameters for engine 1")
      ->set_sort_order(3015);

  tacho_d1_frequency->connect_to(&(engine_rapid_sender->engine_speed_));
#endif  // ENABLE_NMEA2000_OUTPUT

  if (display_present) {
    // Convert rev/s to rpm (x 60) for a human-friendly display on line 3.
    tacho_d1_frequency->connect_to(new LambdaConsumer<float>(
        [](float value) { PrintValue(display, 3, "RPM D1", 60 * value); }));
  }

  ///////////////////////////////////////////////////////////////////
  // Engine state and alarm gating
  //
  // A2 reads the ignition-switched panel 12 V: ~0 V key off, ~12 V key on and
  // not charging, ~14 V while the alternator is charging. Together with the
  // D1 tacho it decides which raw alarm inputs are meaningful.
  //
  // The section works in three steps:
  //   1. A2 consumer: voltage -> ignition_on, charging, alternator_output.
  //   2. D1 consumer: engine speed -> tacho_turning.
  //   3. A 500 ms timer decides whether the engine runs, keeps running_since,
  //      combines states and raw alarms into gated alarms and publishes them.
  //
  // Running is "ignition on AND (tacho turning OR alternator output OR oil
  // pressure present)". Each of the three only happens while the engine
  // turns, so any one failed sensor cannot make a running engine look
  // stopped:
  //   - Tacho failed: alternator output keeps the oil pressure alarm armed.
  //   - Tacho and alternator failed: oil pressure present (D4 HIGH) keeps the
  //     engine counted as running, so the not-charging alarm still fires.
  //
  // Alternator output uses a higher threshold (13.8 V) than "charging"
  // (13.3 V): after shutdown the battery surface charge can hold A2 above
  // 13 V for minutes, but it falls below 13.6 V within seconds. And when the
  // tacho stops while A2 is still high, the oil pressure alarm waits
  // kTachoLossDelayMs before trusting the alternator alone. A real stop
  // brings A2 down in that time; a failed tacho does not. Without these two
  // measures, turning the engine off with the key on would raise a false
  // oil pressure alarm.
  //
  // The gating rules, and the reason for each:
  //   - Saildrive seal, temperature: need ignition on, because with the key
  //     off every alarm line reads LOW.
  //   - Oil pressure: needs the engine running for 5 s, because the switch is
  //     closed (alarm) at key-on and while the engine builds up pressure.
  //     Without the tacho, the alternator must also have kept A2 high for
  //     10 s since the tacho stopped (see above).
  //   - Not charging: needs the engine running for 30 s, to give the
  //     alternator time to cut in.
  //
  // Safety note: the original panel remains the primary alarm indicator.
  // Do not weaken these rules without stating the safety impact.

  // EDIT: Engine state thresholds.
  //
  // Each state uses TWO thresholds ("hysteresis"). With a single threshold,
  // a voltage hovering around it (for example 10.0 V +/- noise) would flip the
  // state on and off many times per second. With a gap between the "on" and
  // "off" levels, the state changes only when the voltage clearly crosses
  // the gap, and in between it keeps its previous value.
  const float kIgnitionOnVoltage = 10.0;   // A2 above this: key on
  const float kIgnitionOffVoltage = 8.0;   // A2 below this: key off
  const float kChargingOnVoltage = 13.3;   // A2 above this: charging
  const float kChargingOffVoltage = 13.0;  // A2 below this: not charging
  // Alternator output: above the resting voltage of a charged battery, below
  // the 14.2-14.6 V an alternator regulates to. Check A2 while running: if it
  // reads below 13.8 V, lower these (and recheck the shutdown test).
  const float kAlternatorOnVoltage = 13.8;   // A2 above this: alternator out
  const float kAlternatorOffVoltage = 13.6;  // A2 below this: no output
  const float kRunningRevs = 5.0;            // rev/s (300 rpm): engine running
  const unsigned long kOilPressureDelayMs = 5000;  // Oil alarm grace period
  const unsigned long kChargeDelayMs = 30000;      // Alternator cut-in grace
  // How long A2 must stay at alternator level after the tacho stops before
  // the oil alarm trusts the alternator alone. Long enough for A2 to fall
  // after a real stop, short enough to keep the gap after a tacho failure
  // small. Verify with the shutdown test in docs/testing-and-validation.md.
  const unsigned long kTachoLossDelayMs = 10000;

  // Step 1: derive ignition and charging state from the A2 voltage.
  // "[=]" captures the constants above by value, so the lambda keeps its own
  // copies after setup()'s local scope is gone.
  a2_voltage->connect_to(new LambdaConsumer<float>([=](float v) {
    if (v > kIgnitionOnVoltage) {
      ignition_on = true;
    } else if (v < kIgnitionOffVoltage) {
      ignition_on = false;
    }
    // Between 8 V and 10 V: no assignment, so ignition_on keeps its value.
    if (v > kChargingOnVoltage) {
      charging = true;
    } else if (v < kChargingOffVoltage) {
      charging = false;
    }
    if (v > kAlternatorOnVoltage) {
      alternator_output = true;
    } else if (v < kAlternatorOffVoltage) {
      alternator_output = false;
    }
  }));

  // Step 2: is the tacho showing the engine turning under its own power?
  tacho_d1_frequency->connect_to(new LambdaConsumer<float>(
      [=](float revs) { tacho_turning = revs > kRunningRevs; }));

  // Step 3: combine everything and publish, twice per second.
  //
  // Emit every output on every tick, not only on change: the RepeatExpiring
  // fields of the N2K dynamic sender expire after 5 s without input.
  // In other words, a value that is not refreshed is treated as unknown. If we
  // emitted only on change, an alarm that stays active for minutes would be
  // sent once and then silently expire after 5 s.
  event_loop()->onRepeat(500, [=]() {
    // Three independent signs of a running engine (see the section header).
    // D4 HIGH means the oil pressure switch is open: there is pressure.
    bool oil_pressure_present = !raw_oil_alarm;
    // One timestamp for the whole tick, never 0 because 0 means "not running".
    // The start times below must never be later than the "now" they are
    // subtracted from: the unsigned difference would wrap to about 49 days and
    // skip the alarm grace periods.
    unsigned long now = millis();
    if (now == 0) now = 1;
    bool running = ignition_on &&
                   (tacho_turning || alternator_output || oil_pressure_present);
    if (running) {
      // Record only the first moment; later ticks must not reset the clock.
      if (running_since == 0) running_since = now;
    } else {
      running_since = 0;
    }
    if (running && !tacho_turning) {
      if (no_tacho_since == 0) no_tacho_since = now;
    } else {
      no_tacho_since = 0;
    }
    // Unsigned subtraction gives the right elapsed time even when millis()
    // wraps around to 0 (after about 49.7 days of uptime).
    unsigned long run_ms = running ? now - running_since : 0;
    unsigned long no_tacho_ms = no_tacho_since ? now - no_tacho_since : 0;

    // Is there proof, other than oil pressure itself, that the engine turns?
    // Oil pressure cannot arm its own alarm: when it drops, it stops being
    // proof of anything.
    bool turning_proven =
        tacho_turning || (alternator_output && no_tacho_ms > kTachoLossDelayMs);

    // The gating rules described at the top of this section, as code.
    bool saildrive = ignition_on && raw_saildrive_alarm;
    bool temperature = ignition_on && raw_temperature_alarm;
    bool oil = running && turning_proven && run_ms > kOilPressureDelayMs &&
               raw_oil_alarm;
    bool not_charging = running && run_ms > kChargeDelayMs && !charging;

    // set() notifies every connected output (Signal K and NMEA 2000).
    ignition_state.set(ignition_on);
    engine_running.set(running);
    charging_state.set(charging);
    saildrive_alarm.set(saildrive);
    temperature_alarm.set(temperature);
    oil_pressure_alarm.set(oil);
    not_charging_alarm.set(not_charging);

    // Copy for the OLED "christmas tree" (see the display section).
    alarm_states[0] = not_charging;
    alarm_states[1] = saildrive;
    alarm_states[2] = temperature;
    alarm_states[3] = oil;
  });

#ifdef ENABLE_NMEA2000_OUTPUT
  // Map each gated alarm to the matching bit of PGN 127489, so chart plotters
  // show standard engine warnings.
  temperature_alarm.connect_to(engine_dynamic_sender->over_temperature_);
  oil_pressure_alarm.connect_to(engine_dynamic_sender->low_oil_pressure_);
  not_charging_alarm.connect_to(engine_dynamic_sender->charge_indicator_);
  // PGN 127489 has no saildrive seal bit; report it as warning level 1.
  saildrive_alarm.connect_to(engine_dynamic_sender->warning_level_1_);
  // The panel voltage doubles as the alternator potential field of the PGN.
  // The lambda captures engine_dynamic_sender (a pointer) explicitly, by value.
  a2_voltage->connect_to(new LambdaConsumer<float>([engine_dynamic_sender](
                                                       float v) {
    engine_dynamic_sender->alternator_potential_->set(v);
  }));
#endif  // ENABLE_NMEA2000_OUTPUT

#ifdef ENABLE_SIGNALK
  // A small local helper (a lambda stored in a variable) that avoids writing
  // the same five lines seven times. For one boolean state it creates a
  // Signal K output, makes its path editable in the web UI, and connects it.
  //   sk_path:     the Signal K path the value is published on.
  //   config_path: the key under which the web UI setting is saved in flash.
  //                Renaming it resets the setting on devices in the field.
  auto connect_sk_bool = [](ObservableValue<bool>& source, const char* sk_path,
                            const char* config_path, const char* title) {
    auto sk_output = new SKOutputBool(sk_path, config_path);
    ConfigItem(sk_output)
        ->set_title(title)
        ->set_description(title)
        ->set_sort_order(3020);
    source.connect_to(sk_output);
  };

  // Engine state first, then the gated alarms.
  connect_sk_bool(ignition_state, "propulsion.main.state.ignition",
                  "/Engine State/Ignition SK Path", "Ignition Signal K Path");
  connect_sk_bool(engine_running, "propulsion.main.state.running",
                  "/Engine State/Running SK Path",
                  "Engine Running Signal K Path");
  connect_sk_bool(charging_state, "electrical.alternators.main.charging",
                  "/Engine State/Charging SK Path", "Charging Signal K Path");
  connect_sk_bool(saildrive_alarm, "propulsion.main.alarms.saildriveSeal",
                  "/Alarm D2/SK Path", "Saildrive Seal Alarm Signal K Path");
  connect_sk_bool(temperature_alarm, "propulsion.main.alarms.overTemperature",
                  "/Alarm D3/SK Path", "Over Temperature Alarm Signal K Path");
  connect_sk_bool(oil_pressure_alarm, "propulsion.main.alarms.lowOilPressure",
                  "/Alarm D4/SK Path", "Low Oil Pressure Alarm Signal K Path");
  connect_sk_bool(not_charging_alarm, "propulsion.main.alarms.notCharging",
                  "/Engine State/Not Charging SK Path",
                  "Not Charging Alarm Signal K Path");
#endif  // ENABLE_SIGNALK

#ifdef ENABLE_NMEA2000_OUTPUT
  ///////////////////////////////////////////////////////////////////
  // Configure the NMEA 2000 watchdog
  //
  // A watchdog is a safety net: if something that should happen regularly
  // stops happening (here, receiving NMEA 2000 messages), it assumes the
  // device is stuck and restarts it. It is off by default, because on a quiet
  // bus with no other talkers it would reboot the device for no reason.

  CheckboxConfig* enable_n2k_watchdog_config = new CheckboxConfig(
      false, "Enable NMEA 2000 Watchdog", "/NMEA 2000/Enable Watchdog");

  ConfigItem(enable_n2k_watchdog_config)
      ->set_title("Enable NMEA 2000 Watchdog")
      ->set_description(
          "Enable the NMEA 2000 watchdog. If enabled, the device will reboot "
          "after two minutes if no NMEA 2000 messages are received. This "
          "setting requires a restart to take effect.")
      ->set_sort_order(100)
      ->set_requires_restart(true);

  // The checkbox is read only here, once at boot: this is why changing it
  // requires a restart.
  if (enable_n2k_watchdog_config->get_value()) {
    event_loop()->onRepeat(1000, []() {
      if (n2k_time_since_rx > 120000) {
        ESP_LOGE("NMEA2000", "No messages received in 2 minutes. Restarting.");
        // All hope is lost; it doesn't matter if we delay for a bit to ensure
        // the log message is sent.
        delay(10);
        ESP.restart();
      }
    });
  }
#endif  // ENABLE_NMEA2000_OUTPUT

  ///////////////////////////////////////////////////////////////////
  // Display setup
  //
  // Display lines: 1 = IP address, 2 = tank level, 3 = rpm, 4 = alarms,
  // 5 = temperatures, one sensor at a time, 6 = A2 voltage.

  // Connect the outputs to the display
  if (display_present) {
    // Refresh the IP address once per second (it may change after WiFi joins).
    event_loop()->onRepeat(1000, []() {
      PrintValue(display, 1, "IP", WiFi.localIP().toString());
    });

    // Create a poor man's "christmas tree" display for the alarms
    // One character per alarm, in the alarm_states[] order:
    // '*' = active, '_' = OK. For example "_*__" means saildrive seal alarm.
    event_loop()->onRepeat(1000, []() {
      // 4 characters plus the terminating '\0' that C strings need.
      char state_string[5] = {};
      for (int i = 0; i < 4; i++) {
        state_string[i] = alarm_states[i] ? '*' : '_';
      }
      PrintValue(display, 4, "Alarm", state_string);
    });

    // Line 5 shows one temperature at a time and moves to the next sensor
    // every 3 s. Sensors without a recent reading (not fitted, or no longer
    // answering) are skipped, so an old value is never shown as current.
    struct DisplayedTemperature {
      const char* title;
      float celsius = 0;
      elapsedMillis age = 0;
      bool received = false;
      bool is_current() const { return received && age < 10000; }
    };
    // EDIT: Short names, in the order of the sensors above. A line holds 21
    // characters, value included.
    static DisplayedTemperature displayed[] = {
        {"Sea inlet"}, {"Exhaust"}, {"Eng room"}, {"Alternator"}};
    const size_t displayed_count =
        std::min(temperatures.size(), std::size(displayed));
    for (size_t i = 0; i < displayed_count; i++) {
      DisplayedTemperature* item = &displayed[i];
      temperatures[i]->connect_to(
          new LambdaConsumer<float>([item](float value) {
            item->celsius = value - 273.15;
            item->age = 0;
            item->received = true;
          }));
    }
    event_loop()->onRepeat(3000, [displayed_count]() {
      static size_t last = displayed_count - 1;  // so that the first is next
      for (size_t step = 1; step <= displayed_count; step++) {
        size_t i = (last + step) % displayed_count;
        if (!displayed[i].is_current()) continue;
        PrintValue(display, 5, displayed[i].title,
                   String(displayed[i].celsius, 1) + " C");
        last = i;
        return;
      }
      // No sensor is answering: leave the line empty.
      ClearRow(display, 5);
      display->display();
    });
  }

  // Heap and main-loop-stack diagnostics on the status page. The largest free
  // block is what the TLS handshake needs as one contiguous allocation.
  // Free memory can be plentiful in total yet split into small pieces
  // ("fragmented"); a large allocation fails if no single piece is big enough.
  auto largest_block_status = std::make_shared<StatusPageItem<int>>(
      "Largest free block (bytes)", 0, "System", 250);
  event_loop()->onRepeat(2000, [largest_block_status]() {
    largest_block_status->set(static_cast<int>(ESP.getMaxAllocHeap()));
  });

  // The "high water mark" is the smallest amount of free stack ever seen for
  // this task. If it approaches 0, the task is close to a stack overflow.
  auto main_loop_stack_status = std::make_shared<StatusPageItem<int>>(
      "Main loop min free stack (bytes)", 0, "System", 260);
  event_loop()->onRepeat(2000, [main_loop_stack_status]() {
    main_loop_stack_status->set(
        static_cast<int>(uxTaskGetStackHighWaterMark(nullptr)));
  });

  // To avoid garbage collecting all shared pointers created in setup(),
  // loop from here.
  //
  // In more detail: a std::shared_ptr frees its object when the last copy of
  // the pointer goes away. Several local variables above (for example
  // largest_block_status) are shared_ptrs. If setup() returned, those locals
  // would be destroyed and the objects might be freed while callbacks still
  // use them. By never returning, setup() keeps them alive forever, and runs
  // the event loop itself.
  while (true) {
    loop();
  }
}

// One tick of the event loop: it runs every onRepeat() timer that is due and
// delivers pending values to their consumers. Called continuously by the
// while (true) loop at the end of setup().
void loop() { event_loop()->tick(); }
