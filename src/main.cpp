// Signal K application template file.
//
// This application demonstrates core SensESP concepts in a very
// concise manner. You can build and upload the application as is
// and observe the value changes on the serial port monitor.
//
// You can use this source file as a basis for your own projects.
// Remove the parts that are not relevant to you, and add your own code
// for external hardware libraries.

// Comment out this line to disable NMEA 2000 output.
#define ENABLE_NMEA2000_OUTPUT

// Comment out this line to disable Signal K support. At the moment, disabling
// Signal K support also disables all WiFi functionality.
#define ENABLE_SIGNALK

#include <Adafruit_ADS1X15.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#include <memory>

#include "counting_nmea2000.h"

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

#include "halmet_analog.h"
#include "halmet_const.h"
#include "halmet_digital.h"
#include "halmet_display.h"
#include "halmet_serial.h"
#include "sensesp/net/http_server.h"
#include "sensesp/net/networking.h"

using namespace sensesp;
using namespace halmet;

#ifndef ENABLE_SIGNALK
// SensESPMinimalApp creates none of these; the web UI needs them.
std::shared_ptr<SensESPMinimalApp> sensesp_app;
std::shared_ptr<Networking> networking;
std::shared_ptr<MDNSDiscovery> mdns_discovery;
std::shared_ptr<HTTPServer> http_server;
std::shared_ptr<SystemStatusLed> system_status_led;
#endif

/////////////////////////////////////////////////////////////////////
// Declare some global variables required for the firmware operation.

#ifdef ENABLE_NMEA2000_OUTPUT
CountingNMEA2000* nmea2000;
elapsedMillis n2k_time_since_rx = 0;
// Received-message counter shown on the status page.
ObservableValue<int> n2k_rx_counter{0};
#endif

TwoWire* i2c;
Adafruit_SSD1306* display;

// Store alarm states in an array for local display output:
// [0] not charging, [1] saildrive seal, [2] water temperature, [3] oil pressure
bool alarm_states[4] = {false, false, false, false};

// Raw (ungated) alarm input levels: true when the input pin reads LOW.
static bool raw_saildrive_alarm = false;
static bool raw_temperature_alarm = false;
static bool raw_oil_alarm = false;

// Engine state derived from A2 (panel 12 V) and D1 (tacho).
static bool ignition_on = false;
static bool charging = false;
// millis() when the engine was first seen running (forced non-zero), or 0.
static unsigned long running_since = 0;

// Gated outputs, re-emitted every 500 ms by the engine state section.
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

// GAIN_TWOTHIRDS: 2/3x gain +/- 6.144V  1 bit = 3mV      0.1875mV (default)
// GAIN_ONE:       1x gain   +/- 4.096V  1 bit = 2mV      0.125mV
// GAIN_TWO:       2x gain   +/- 2.048V  1 bit = 1mV      0.0625mV
// GAIN_FOUR:      4x gain   +/- 1.024V  1 bit = 0.5mV    0.03125mV
// GAIN_EIGHT:     8x gain   +/- 0.512V  1 bit = 0.25mV   0.015625mV
// GAIN_SIXTEEN:   16x gain  +/- 0.256V  1 bit = 0.125mV  0.0078125mV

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
void setup() {
  SetupLogging(ESP_LOG_DEBUG);

  // These calls can be used for fine-grained control over the logging level.
  // esp_log_level_set("*", esp_log_level_t::ESP_LOG_DEBUG);

  Serial.begin(115200);

  /////////////////////////////////////////////////////////////////////
  // Initialize the application framework

  // Construct the global SensESPApp() object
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
  i2c = new TwoWire(0);
  i2c->begin(kSDAPin, kSCLPin);

  // Initialize ADS1115
  auto ads1115 = new Adafruit_ADS1115();

  ads1115->setGain(kADS1115Gain);
  bool ads_initialized = ads1115->begin(kADS1115Address, i2c);
  debugD("ADS1115 initialized: %d", ads_initialized);

#ifdef ENABLE_TEST_OUTPUT_PIN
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

  nmea2000 = new CountingNMEA2000(kCANTxPin, kCANRxPin);

  // The send buffer was reduced from this example's earlier 250 frames to 96
  // (about 2.5 KB) to reclaim contiguous heap for the mbedTLS record
  // allocation -- raising it back can reintroduce MBEDTLS_ERR_SSL_ALLOC_FAILED;
  // re-check the largest free block on the status page before doing so. The
  // receive side is not set: NMEA2000_twai uses fixed 40-entry TWAI queues and
  // ignores SetN2kCANReceiveFrameBufSize.
  nmea2000->SetN2kCANSendFrameBufSize(96);

  // Set Product information
  // EDIT: Change the values below to match your device.
  nmea2000->SetProductInformation(
      "20231229",  // Manufacturer's Model serial code (max 32 chars)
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
      172);                   // Manufacturer code

  nmea2000->SetMode(tNMEA2000::N2km_NodeOnly,
                    71  // Default N2k node address
  );
  nmea2000->EnableForward(false);

  // Count received N2K messages and feed the watchdog.
  nmea2000->SetMsgHandler([](const tN2kMsg&) {
    n2k_rx_counter.set(n2k_rx_counter.get() + 1);
    n2k_time_since_rx = 0;
  });

  nmea2000->Open();

  // No need to parse the messages at every single loop iteration; 1 ms will do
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
  bool display_present = InitializeSSD1306(sensesp_app->get(), &display, i2c);

  ///////////////////////////////////////////////////////////////////
  // Analog inputs

#ifdef ENABLE_SIGNALK
  bool enable_signalk_output = true;
#else
  bool enable_signalk_output = false;
#endif

  // Connect the tank senders.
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

  ConfigItem(tank_a1_sender)
      ->set_title("Tank A1 NMEA 2000")
      ->set_description("NMEA 2000 tank sender for tank A1")
      ->set_sort_order(3005);

  tank_a1_volume->connect_to(&(tank_a1_sender->tank_level_));
#endif  // ENABLE_NMEA2000_OUTPUT

  if (display_present) {
    // EDIT: Duplicate the lines below to make the display show all your tanks.
    tank_a1_volume->connect_to(new LambdaConsumer<float>(
        [](float value) { PrintValue(display, 2, "Tank A1", 100 * value); }));
  }

  // Read the voltage level of analog input A2
  auto a2_voltage = new ADS1115VoltageInput(ads1115, 1, "/Voltage A2");

  ConfigItem(a2_voltage)
      ->set_title("Analog Voltage A2")
      ->set_description("Voltage level of analog input A2")
      ->set_sort_order(3000);

  a2_voltage->connect_to(new LambdaConsumer<float>(
      [](float value) { debugD("Voltage A2: %f", value); }));

  // If you want to output something else than the voltage value,
  // you can insert a suitable transform here.
  // For example, to convert the voltage to a distance with a conversion
  // factor of 0.17 m/V, you could use the following code:
  // auto a2_distance = new Linear(0.17, 0.0);
  // a2_voltage->connect_to(a2_distance);

#ifdef ENABLE_SIGNALK
  a2_voltage->connect_to(
      new SKOutputFloat("sensors.a2.voltage", "Analog Voltage A2",
                        new SKMetadata("V", "Analog Voltage A2")));
  // Example of how to output the distance value to Signal K.
  // a2_distance->connect_to(
  //     new SKOutputFloat("sensors.a2.distance", "Analog Distance A2",
  //                       new SKMetadata("m", "Analog Distance A2")));
#endif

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

  alarm_d2_input->connect_to(
      new LambdaConsumer<bool>([](bool level) { raw_saildrive_alarm = !level; }));
  alarm_d3_input->connect_to(new LambdaConsumer<bool>(
      [](bool level) { raw_temperature_alarm = !level; }));
  alarm_d4_input->connect_to(
      new LambdaConsumer<bool>([](bool level) { raw_oil_alarm = !level; }));

#ifdef ENABLE_NMEA2000_OUTPUT
  // Connected to the gated alarms in the engine state section below.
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
  // EDIT: More tacho inputs can be defined by duplicating the line below.
  auto tacho_d1_frequency =
      ConnectTachoSender(kDigitalInputPin1, "main", enable_signalk_output);

#ifdef ENABLE_NMEA2000_OUTPUT
  // Connect outputs to the N2k senders.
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
    tacho_d1_frequency->connect_to(new LambdaConsumer<float>(
        [](float value) { PrintValue(display, 3, "RPM D1", 60 * value); }));
  }

  ///////////////////////////////////////////////////////////////////
  // Engine state and alarm gating
  //
  // A2 reads the ignition-switched panel 12 V: ~0 V key off, ~12 V key on and
  // not charging, ~14 V while the alternator is charging. Together with the
  // D1 tacho it decides which raw alarm inputs are meaningful.

  // EDIT: Engine state thresholds.
  const float kIgnitionOnVoltage = 10.0;   // A2 above this: key on
  const float kIgnitionOffVoltage = 8.0;   // A2 below this: key off
  const float kChargingOnVoltage = 13.3;   // A2 above this: charging
  const float kChargingOffVoltage = 13.0;  // A2 below this: not charging
  const float kRunningRevs = 5.0;          // rev/s (300 rpm): engine running
  const unsigned long kOilPressureDelayMs = 5000;  // Oil alarm grace period
  const unsigned long kChargeDelayMs = 30000;      // Alternator cut-in grace

  a2_voltage->connect_to(new LambdaConsumer<float>([=](float v) {
    if (v > kIgnitionOnVoltage) {
      ignition_on = true;
    } else if (v < kIgnitionOffVoltage) {
      ignition_on = false;
    }
    if (v > kChargingOnVoltage) {
      charging = true;
    } else if (v < kChargingOffVoltage) {
      charging = false;
    }
  }));

  tacho_d1_frequency->connect_to(new LambdaConsumer<float>([=](float revs) {
    if (revs > kRunningRevs) {
      // "| 1" keeps the timestamp non-zero even if millis() is 0.
      if (running_since == 0) running_since = millis() | 1;
    } else {
      running_since = 0;
    }
  }));

  // Emit every output on every tick, not only on change: the RepeatExpiring
  // fields of the N2K dynamic sender expire after 5 s without input.
  event_loop()->onRepeat(500, [=]() {
    bool running = ignition_on && running_since != 0;
    unsigned long run_ms = running ? millis() - running_since : 0;

    bool saildrive = ignition_on && raw_saildrive_alarm;
    bool temperature = ignition_on && raw_temperature_alarm;
    bool oil = running && run_ms > kOilPressureDelayMs && raw_oil_alarm;
    bool not_charging = running && run_ms > kChargeDelayMs && !charging;

    ignition_state.set(ignition_on);
    engine_running.set(running);
    charging_state.set(charging);
    saildrive_alarm.set(saildrive);
    temperature_alarm.set(temperature);
    oil_pressure_alarm.set(oil);
    not_charging_alarm.set(not_charging);

    alarm_states[0] = not_charging;
    alarm_states[1] = saildrive;
    alarm_states[2] = temperature;
    alarm_states[3] = oil;
  });

#ifdef ENABLE_NMEA2000_OUTPUT
  temperature_alarm.connect_to(engine_dynamic_sender->over_temperature_);
  oil_pressure_alarm.connect_to(engine_dynamic_sender->low_oil_pressure_);
  not_charging_alarm.connect_to(engine_dynamic_sender->charge_indicator_);
  // PGN 127489 has no saildrive seal bit; report it as warning level 1.
  saildrive_alarm.connect_to(engine_dynamic_sender->warning_level_1_);
  a2_voltage->connect_to(new LambdaConsumer<float>([engine_dynamic_sender](
                                                       float v) {
    engine_dynamic_sender->alternator_potential_->set(v);
  }));
#endif  // ENABLE_NMEA2000_OUTPUT

#ifdef ENABLE_SIGNALK
  auto connect_sk_bool = [](ObservableValue<bool>& source, const char* sk_path,
                            const char* config_path, const char* title) {
    auto sk_output = new SKOutputBool(sk_path, config_path);
    ConfigItem(sk_output)
        ->set_title(title)
        ->set_description(title)
        ->set_sort_order(3020);
    source.connect_to(sk_output);
  };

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

  // Connect the outputs to the display
  if (display_present) {
    event_loop()->onRepeat(1000, []() {
      PrintValue(display, 1, "IP:", WiFi.localIP().toString());
    });

    // Create a poor man's "christmas tree" display for the alarms
    event_loop()->onRepeat(1000, []() {
      char state_string[5] = {};
      for (int i = 0; i < 4; i++) {
        state_string[i] = alarm_states[i] ? '*' : '_';
      }
      PrintValue(display, 4, "Alarm", state_string);
    });
  }

  // Heap and main-loop-stack diagnostics on the status page. The largest free
  // block is what the TLS handshake needs as one contiguous allocation.
  auto largest_block_status = std::make_shared<StatusPageItem<int>>(
      "Largest free block (bytes)", 0, "System", 250);
  event_loop()->onRepeat(2000, [largest_block_status]() {
    largest_block_status->set(static_cast<int>(ESP.getMaxAllocHeap()));
  });

  auto main_loop_stack_status = std::make_shared<StatusPageItem<int>>(
      "Main loop min free stack (bytes)", 0, "System", 260);
  event_loop()->onRepeat(2000, [main_loop_stack_status]() {
    main_loop_stack_status->set(
        static_cast<int>(uxTaskGetStackHighWaterMark(nullptr)));
  });

  // To avoid garbage collecting all shared pointers created in setup(),
  // loop from here.
  while (true) {
    loop();
  }
}

void loop() { event_loop()->tick(); }
