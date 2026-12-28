# HALMET firmware for the Yanmar 3GM30F

[![CI](https://github.com/OpenFairWind/HALMET-Yanmar3GM30F-Base/actions/workflows/ci.yml/badge.svg)](https://github.com/OpenFairWind/HALMET-Yanmar3GM30F-Base/actions/workflows/ci.yml)

**Install from the browser:** [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) (Chrome or Edge, USB cable, no toolchain needed).

Firmware for the [HALMET Marine Engine & Tank interface](https://shop.hatlabs.fi/products/halmet) (Hat Labs), configured for a **Yanmar 3GM30F** marine diesel with a saildrive. HALMET is wired in parallel with the existing cockpit instrument panel and publishes engine data to **Signal K** (over WiFi) and **NMEA 2000** (over CAN).

The firmware is built on [SensESP](https://signalk.org/SensESP/) and derives from the Hat Labs HALMET example firmware. Changes for this engine:

- Engine revolutions from the tacho line on D1, using the ESP32 hardware pulse counter.
- Fuel tank level from a resistive sender on A1.
- Panel (ignition-switched) 12 V voltage on A2, used to detect ignition and alternator charging.
- Saildrive seal, coolant over-temperature and low oil pressure alarms on D2, D3 and D4 (active-low).
- Alarm gating on engine state, so a switched-off engine or a cranking engine does not raise false alarms; plus a derived not-charging alarm.
- Seawater inlet, exhaust outlet, engine room and alternator temperatures from DS18B20 sensors on the 1-Wire header.

```mermaid
flowchart LR
  subgraph Engine["Yanmar 3GM30F + cockpit panel"]
    T[Tacho signal]
    P[Panel 12 V<br/>ignition-switched]
    S1[Saildrive seal switch]
    S2[Water temp switch]
    S3[Oil pressure switch]
    F[Fuel tank sender]
    TS[4 DS18B20<br/>temperature sensors]
  end
  subgraph HALMET["HALMET (ESP32)"]
    D1[D1 tacho]
    A2[A2 voltage]
    D2[D2 alarm]
    D3[D3 alarm]
    D4[D4 alarm]
    A1[A1 sender]
    OW[1-Wire header]
    FW[SensESP firmware<br/>engine state and alarm gating]
  end
  T --> D1
  P --> A2
  S1 --> D2
  S2 --> D3
  S3 --> D4
  F --> A1
  TS --> OW
  D1 & A2 & D2 & D3 & D4 & A1 & OW --> FW
  FW -- WiFi / WebSocket --> SK[(Signal K server)]
  FW -- CAN --> N2K[[NMEA 2000 backbone]]
  FW --> OLED[OLED display]
```

## Inputs and outputs at a glance

| HALMET input | Signal | Signal K output | NMEA 2000 output |
|---|---|---|---|
| D1 | Tacho pulses | `propulsion.main.revolutions` (Hz) | PGN 127488 engine speed |
| A1 | Fuel sender resistance | `tanks.fuel.main.currentLevel`, `tanks.fuel.main.senderResistance` | PGN 127505 fluid level |
| A2 | Panel voltage | `propulsion.main.alternatorVoltage`, `propulsion.main.state.ignition`, `electrical.alternators.main.charging` | PGN 127489 alternator potential |
| D2 | Saildrive seal alarm | `propulsion.main.alarms.saildriveSeal` | PGN 127489 warning level 1 |
| D3 | Water temperature alarm | `propulsion.main.alarms.overTemperature` | PGN 127489 over temperature |
| D4 | Oil pressure alarm | `propulsion.main.alarms.lowOilPressure` | PGN 127489 low oil pressure |
| D1 + A2 + D4 | Derived | `propulsion.main.state.running`, `propulsion.main.alarms.notCharging` | PGN 127489 charge indicator |
| 1-Wire | Seawater inlet temperature | `propulsion.main.seawaterInletTemperature` | PGN 130316 sea temperature |
| 1-Wire | Exhaust outlet temperature | `propulsion.main.exhaustTemperature` | PGN 130316 exhaust gas temperature |
| 1-Wire | Engine room temperature | `environment.inside.engineRoom.temperature` | PGN 130316 engine room temperature |
| 1-Wire | Alternator temperature | `electrical.alternators.main.temperature` | PGN 130316 user-defined source 129 |

Full details are in [docs/data-model.md](docs/data-model.md).

## Quick start

### Option A: install from the browser

1. Connect HALMET to a computer with a USB data cable, directly rather than through a hub.
2. Open the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) in Chrome or Edge and click **Connect and install**.
3. When asked, erase for a new board; do not erase to update and keep the stored settings.

The web flasher installs the latest [release](https://github.com/OpenFairWind/HALMET-Yanmar3GM30F-Base/releases). Then continue with [after flashing](#after-flashing).

### Option B: build from source

Requirements: [PlatformIO](https://platformio.org/) (CLI or the VS Code extension), Python 3, a USB cable, and a HALMET board.

```bash
git clone https://github.com/OpenFairWind/HALMET-Yanmar3GM30F-Base.git
```

```bash
cd HALMET-Yanmar3GM30F-Base && pio run -t upload
```

```bash
pio device monitor
```

The first build downloads and compiles ESP-IDF; it takes several minutes.

### After flashing

1. On first boot the device opens a WiFi access point named `Yanmar3GM30F`. Join it and configure your WiFi network in the web UI.
2. Approve the device's access request in the Signal K server admin UI.
3. Calibrate the tacho multiplier and the fuel tank curve in the web UI (see [docs/configuration-and-calibration.md](docs/configuration-and-calibration.md)).
4. If you fit temperature sensors, connect them one at a time so each gets the right name (see [docs/temperature-sensors.md](docs/temperature-sensors.md)).

## Building and flashing

`pio run` builds the `halmet_espidf` environment, which compiles ESP-IDF from source so that `sdkconfig.defaults` takes effect. This is the build to flash: it enables the dynamic mbedTLS buffers that let the device hold a TLS connection to a Signal K server.

The `halmet` environment (`pio run -e halmet`) uses the precompiled Arduino libraries and builds much faster. Use it for compile checks only: a device flashed with it joins WiFi, but cannot open a TLS connection to Signal K because `mbedtls_ssl_setup` runs out of memory.

On Windows, keep the project on a short path without spaces; the ESP-IDF build fails on long paths.

After editing `sdkconfig.defaults`, delete the generated `sdkconfig.halmet_espidf` in the project root. It overrides the defaults, survives `pio run -t fullclean`, and is regenerated on the next build.

The tacho input uses the ESP32 pulse counter (PCNT) peripheral, so the firmware targets the original ESP32 that HALMET carries.

See [docs/build-and-flash.md](docs/build-and-flash.md) for pinned versions, OTA updates, memory tuning, upgrading from an Arduino build, and the CI and release workflow. Prebuilt `halmet_espidf` binaries are attached to each [GitHub release](https://github.com/OpenFairWind/HALMET-Yanmar3GM30F-Base/releases), and the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) installs the latest one from Chrome or Edge over USB.

## Customizing

Edit [src/main.cpp](src/main.cpp). Parts intended to be changed are marked with `EDIT:` comments: hostname, NMEA 2000 product and device information, tank inputs, temperature sensors, alarm inputs, and the engine-state thresholds. Most runtime settings (Signal K paths, tacho multiplier, tank curve, NMEA 2000 instances) can be changed in the web UI without rebuilding.

## Documentation

| Document | Contents |
|---|---|
| [docs/README.md](docs/README.md) | Documentation index |
| [docs/architecture.md](docs/architecture.md) | System and software architecture, data flow, scheduling |
| [docs/hardware-and-wiring.md](docs/hardware-and-wiring.md) | HALMET pinout, Yanmar harness wiring, electrical levels |
| [docs/temperature-sensors.md](docs/temperature-sensors.md) | Installing the DS18B20 sensors: connection, placement, cable routing, assignment |
| [docs/engine-state-and-alarms.md](docs/engine-state-and-alarms.md) | Ignition, charging and running detection; alarm gating |
| [docs/data-model.md](docs/data-model.md) | Signal K paths, NMEA 2000 PGNs, configuration paths |
| [docs/build-and-flash.md](docs/build-and-flash.md) | Reproducible build, pinned toolchain, flashing, OTA |
| [docs/configuration-and-calibration.md](docs/configuration-and-calibration.md) | First-boot setup, tacho and tank calibration |
| [docs/testing-and-validation.md](docs/testing-and-validation.md) | Bench and on-engine test procedures, troubleshooting |
| [AGENTS.md](AGENTS.md) | Guide for coding agents and contributors |

## License

Apache License 2.0; see [LICENSE](LICENSE). Based on the HALMET example firmware by Hat Labs.
