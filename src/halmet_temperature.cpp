#include "halmet_temperature.h"

#include "sensesp/signalk/signalk_output.h"
#include "sensesp/system/lambda_consumer.h"
#include "sensesp/system/saveable.h"
#include "sensesp/ui/config_item.h"
#include "sensesp_onewire/onewire_temperature.h"

namespace halmet {

// Temperatures change slowly. A 12-bit conversion takes 750 ms, during which
// the event loop keeps running.
const unsigned int kTemperatureReadIntervalMs = 2000;

// What OneWireTemperature stores when it has no sensor.
const char kNoAddress[] = "00:00:00:00:00:00:00:00";

// Reads the address stored for a sensor without creating the sensor, because
// creating it already claims an address on the bus.
class StoredAddress : public sensesp::FileSystemSaveable {
 public:
  StoredAddress(const String& config_path)
      : sensesp::FileSystemSaveable(config_path) {
    load();
  }

  bool from_json(const JsonObject& config) override {
    if (!config["address"].is<String>()) return false;
    address_ = config["address"].as<String>();
    return true;
  }

  bool to_json(JsonObject& config) override {
    config["address"] = address_;
    return true;
  }

  bool is_set() const { return address_ != kNoAddress; }

 private:
  String address_ = kNoAddress;
};

std::vector<sensesp::FloatProducer*> ConnectTemperatureSensors(
    int pin, const std::vector<TemperatureSensorConfig>& configs,
    bool enable_signalk_output) {
  // Scans the bus. It lives as long as the sensors, that is, forever.
  auto bus = new sensesp::onewire::DallasTemperatureSensors(pin);

  std::vector<sensesp::FloatProducer*> producers(configs.size(), nullptr);

  // Sensors with a stored address go first. Otherwise a new sensor, which
  // takes the first free address, could take one that belongs to another.
  for (bool stored_pass : {true, false}) {
    for (size_t i = 0; i < configs.size(); i++) {
      const TemperatureSensorConfig& config = configs[i];
      String prefix = String("/Temperature/") + config.name;
      String sensor_path = prefix + "/Sensor";
      if (StoredAddress(sensor_path).is_set() != stored_pass) continue;

      auto sensor = new sensesp::onewire::OneWireTemperature(
          bus, kTemperatureReadIntervalMs, sensor_path);
      producers[i] = sensor;

      if (!stored_pass) {
        // Store the address just taken. The library does not: at the next
        // boot it would hand out the addresses again, and with one sensor
        // broken the others would silently swap names.
        JsonDocument doc;
        JsonObject state = doc.to<JsonObject>();
        sensor->to_json(state);
        if (state["found"].as<bool>()) sensor->save();
      }

      ConfigItem(sensor)
          ->set_title(String(config.name) + " Temperature Sensor")
          ->set_description(String(config.description) +
                            ". 1-Wire address of the DS18B20 to use.")
          ->set_sort_order(config.sort_order);

      const char* name = config.name;
      sensor->connect_to(
          new sensesp::LambdaConsumer<float>([name](float value) {
            debugD("Temperature %s: %.1f C", name, value - 273.15);
          }));

      if (enable_signalk_output) {
        auto sk_output = new sensesp::SKOutputFloat(
            config.sk_path, prefix + "/SK Path",
            new sensesp::SKMetadata("K", String(config.name) + " temperature",
                                    config.description));
        ConfigItem(sk_output)
            ->set_title(String(config.name) + " Temperature Signal K Path")
            ->set_description(config.description)
            ->set_sort_order(config.sort_order + 1);
        sensor->connect_to(sk_output);
      }
    }
  }

  return producers;
}

}  // namespace halmet
