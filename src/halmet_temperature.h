#ifndef HALMET_TEMPERATURE_H_
#define HALMET_TEMPERATURE_H_

#include <Arduino.h>

#include <vector>

#include "sensesp/sensors/sensor.h"

namespace halmet {

/**
 * @brief One DS18B20 temperature sensor on the shared 1-Wire bus.
 */
struct TemperatureSensorConfig {
  const char* name;         // Web UI title and config path prefix
  const char* sk_path;      // Default Signal K path
  const char* description;  // Shown in the web UI and as Signal K metadata
  int sort_order;           // Position in the web UI
};

/**
 * @brief Connect DS18B20 sensors that share one 1-Wire data pin.
 *
 * The bus is scanned once, at boot. Every DS18B20 has a unique factory
 * address; the address each named sensor uses is a web UI setting, stored
 * under "/Temperature/<name>/Sensor". A sensor without a stored address takes
 * the next free one found on the bus, and that choice is stored immediately.
 *
 * @return The temperature producers, in kelvin, in the order of configs. A
 * sensor that was not found at boot never emits.
 */
std::vector<sensesp::FloatProducer*> ConnectTemperatureSensors(
    int pin, const std::vector<TemperatureSensorConfig>& configs,
    bool enable_signalk_output = true);

}  // namespace halmet

#endif  // HALMET_TEMPERATURE_H_
