# Documentation

This folder documents the HALMET firmware for the Yanmar 3GM30F well enough to rebuild the same binary, install it on the same hardware, and reproduce the same readings and alarms.

To install the latest release without building it, use the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) in Chrome or Edge over USB (see [build-and-flash.md](build-and-flash.md#web-flasher)).

| # | Document | Read it to |
|---|---|---|
| 1 | [architecture.md](architecture.md) | Understand the system, the software data flow and the timing. |
| 2 | [hardware-and-wiring.md](hardware-and-wiring.md) | Connect HALMET to the engine harness and know the expected signal levels. |
| 3 | [temperature-sensors.md](temperature-sensors.md) | Install the DS18B20 temperature sensors: connect them, place them, route the cables and name them. |
| 4 | [engine-state-and-alarms.md](engine-state-and-alarms.md) | Understand how ignition, charging and running are detected and how alarms are gated. |
| 5 | [data-model.md](data-model.md) | Find every Signal K path, NMEA 2000 PGN field and web UI configuration path. |
| 6 | [build-and-flash.md](build-and-flash.md) | Reproduce the build with pinned versions and flash it over USB, OTA or the [web flasher](build-and-flash.md#web-flasher). |
| 7 | [configuration-and-calibration.md](configuration-and-calibration.md) | Set up WiFi and Signal K, and calibrate the tacho and the fuel tank. |
| 8 | [testing-and-validation.md](testing-and-validation.md) | Verify a build on the bench and on the engine; troubleshoot. |

## Figures

| Figure | Shows |
|---|---|
| [figures/system-overview.svg](figures/system-overview.svg) | HALMET between the engine, Signal K and NMEA 2000 |
| [figures/wiring.svg](figures/wiring.svg) | Harness connections to the HALMET terminals |
| [figures/temperature-wiring.svg](figures/temperature-wiring.svg) | DS18B20 sensors on the 1-Wire header |
| [figures/temperature-placement.svg](figures/temperature-placement.svg) | Sensor positions and cable routes |
| [figures/a2-voltage-bands.svg](figures/a2-voltage-bands.svg) | A2 voltage thresholds and hysteresis |
| [figures/alarm-timeline.svg](figures/alarm-timeline.svg) | Alarm gating over a start, run and stop cycle |
| [figures/partition-map.svg](figures/partition-map.svg) | 8 MB flash partition layout |

Mermaid diagrams are embedded in the Markdown files and render on GitHub.

## Reproducibility checklist

To reproduce a result from this firmware, record:

- [ ] Git commit hash of this repository (`git rev-parse HEAD`), or, for a device flashed from a release or the web flasher, the release tag and the SHA-256 of `firmware-merged.bin`.
- [ ] PlatformIO Core version (`pio --version`) and the platform URL in `platformio.ini`.
- [ ] Resolved library versions (`pio pkg list -e halmet_espidf`).
- [ ] `dependencies.lock` unchanged (`git status`), and no stale `sdkconfig.halmet_espidf`.
- [ ] HALMET hardware revision, and any jumper settings on A1 to A4.
- [ ] Web UI configuration exported from the device (see [configuration-and-calibration.md](configuration-and-calibration.md#backing-up-the-configuration)).
- [ ] Calibration data: tacho multiplier and tank curve samples, with how they were measured.
- [ ] 1-Wire address of each temperature sensor.

The [testing-and-validation.md](testing-and-validation.md#test-record-template) document has a template for the test record.
