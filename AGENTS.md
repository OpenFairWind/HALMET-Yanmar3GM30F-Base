# AGENTS.md

Guidance for AI coding agents and human contributors working on this repository.

## What this project is

ESP32 firmware for the Hat Labs HALMET board, configured for a Yanmar 3GM30F engine. It is a PlatformIO project built on SensESP 3.x (Arduino on ESP-IDF). It reads a tacho, a fuel sender, the panel voltage, three alarm switches and four DS18B20 temperature sensors, then publishes the results to Signal K (WiFi) and NMEA 2000 (CAN). See [README.md](README.md) and [docs/](docs/README.md). Users install released binaries from the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/).

## Repository layout

| Path | Purpose |
|---|---|
| `src/main.cpp` | Application wiring: inputs, engine-state logic, alarm gating, outputs. Most changes go here. |
| `src/halmet_analog.*` | ADS1115 reads with timeout (`ReadADS1115Volts`), tank sender (`ConnectTankSender`) and voltage input (`ADS1115VoltageInput`). |
| `src/halmet_digital.*` | Tacho (`ConnectTachoSender`, PCNT based) and alarm (`ConnectAlarmSender`) inputs. |
| `src/halmet_temperature.*` | DS18B20 sensors on the 1-Wire bus (`ConnectTemperatureSensors`). |
| `src/n2k_senders.h` | NMEA 2000 senders for PGN 127488, 127489, 127505 and 130316. |
| `src/counting_nmea2000.h` | `tNMEA2000_esp32` subclass that counts transmitted messages. |
| `src/halmet_display.*` | SSD1306 OLED helpers. |
| `src/halmet_const.h` | HALMET pin and I2C address constants. |
| `src/idf_component.yml`, `dependencies.lock` | ESP-IDF managed components, pinned. |
| `platformio.ini` | Build environments `halmet_espidf` (default, flash this) and `halmet` (compile check). |
| `sdkconfig.defaults` | ESP-IDF configuration; authoritative only for `halmet_espidf`. |
| `default_8MB.csv` | Partition table (two OTA slots, SPIFFS, coredump). |
| `docs/` | Project documentation, Mermaid diagrams and SVG figures in `docs/figures/`. |
| `.github/workflows/ci.yml` | CI: invariant and format checks, both builds; releases on `v*` tags. |
| `web-flasher/`, `.github/workflows/pages.yml` | Browser installer (ESP Web Tools) deployed to GitHub Pages for each release: [https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/). |
| `.github/release-notes-header.md` | Install section (web flasher link, esptool, OTA) prepended to every release's notes. |

## Commands

```bash
pio run
```

```bash
pio run -e halmet
```

```bash
pio run -t upload
```

```bash
pio device monitor
```

- `pio run` builds `halmet_espidf`. The first build downloads ESP-IDF and takes several minutes.
- `pio run -e halmet` is a fast compile check. Never present its output as the build to flash.
- There are no unit tests (`test/` is a placeholder). A change is verified by a successful `halmet_espidf` build (CI runs it on every push and pull request, plus the invariant and changed-line format checks), and for behaviour changes by the bench procedure in [docs/testing-and-validation.md](docs/testing-and-validation.md).
- Releases: pushing a `v*` tag makes CI publish a GitHub release and redeploy the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) with it. To redeploy the flasher for an existing release, run `gh workflow run pages.yml --ref main -f tag=vX.Y.Z`.

## Invariants: do not break these

1. **Flash `halmet_espidf`, not `halmet`.** Only the from-source build applies `CONFIG_MBEDTLS_DYNAMIC_BUFFER`, which the TLS Signal K connection needs.
2. **Keep the NMEA 2000 send buffer at 96 frames** (`SetN2kCANSendFrameBufSize(96)`). Larger buffers cost contiguous heap and bring back `MBEDTLS_ERR_SSL_ALLOC_FAILED`. Check "Largest free block" on the status page before changing it.
3. **Keep the tacho on PCNT** (`DigitalInputPcntCounter`). The interrupt counter drops edges under WiFi and flash load.
4. **Keep the 500 ms re-emit loop** in the engine-state section. The N2K `RepeatExpiring` fields expire after 5 s without input; emitting only on change would drop an alarm that lasts.
5. **Alarms are active-low and gated.** A raw input is an alarm when the pin reads LOW. Saildrive and temperature alarms need ignition on; the oil pressure alarm needs 5 s of running; the not-charging alarm needs 30 s of running. Do not publish raw alarm levels as alarms.
6. **Keep `WiFi.setSleep(false)`.** Modem sleep makes the web UI very slow in station mode.
7. **Do not edit generated files**: `sdkconfig.halmet_espidf`, `managed_components/`, `.pio/`. Change `sdkconfig.defaults` and delete `sdkconfig.halmet_espidf` instead.
8. **Configuration paths are persisted on the device.** Renaming a config path (for example `/Alarm D2/SK Path`) silently resets that setting on devices already in the field. Note such changes in the commit message.
9. **D1 to D4 can be either a tacho or an alarm, not both.**
10. **Read the ADS1115 only through `ReadADS1115Volts()`.** Adafruit's `readADC_SingleEnded()` waits forever if the ADC stops answering, which freezes the event loop and every alarm.

## Conventions

- C++ style: Google style through `.clang-format` (2-space indent); `.editorconfig` for whitespace. Run `clang-format -i` on the C++ files you touch.
- Mark lines meant for end-user customization with `EDIT:` comments.
- Explain *why* in comments when a value is non-obvious (buffer sizes, thresholds, timing).
- Commits follow Conventional Commits (`feat:`, `fix:`, `docs:`, `chore:`), with a body that states the reason for the change.
- Do not add new runtime dependencies without pinning them (`platformio.ini` version range, or `src/idf_component.yml` plus `dependencies.lock`).

## Keeping documentation in sync

When you change behaviour, update the matching document in the same commit:

| Change | Update |
|---|---|
| Pin, wiring, input type | `docs/hardware-and-wiring.md`, `docs/figures/wiring.svg`, README table |
| Temperature sensor, 1-Wire wiring | `docs/temperature-sensors.md`, `docs/figures/temperature-wiring.svg`, `docs/figures/temperature-placement.svg` |
| Threshold, delay, gating rule | `docs/engine-state-and-alarms.md`, `docs/figures/a2-voltage-bands.svg` |
| Signal K path, PGN, config path | `docs/data-model.md`, README table |
| Build environment, dependency, sdkconfig, partitions | `docs/build-and-flash.md`, `docs/figures/partition-map.svg`, `.github/workflows/ci.yml` (cache key, invariant checks) |
| Web UI settings, calibration defaults | `docs/configuration-and-calibration.md` |
| Test procedure or expected readings | `docs/testing-and-validation.md` |
| Partitions or flash offsets, first-boot steps, release files | `web-flasher/index.html`, `.github/release-notes-header.md`, merged-image step in `.github/workflows/ci.yml` |

Diagrams are Mermaid blocks (rendered by GitHub) or hand-written SVG in `docs/figures/`. Keep SVGs plain (no scripts, no external fonts) so they render on GitHub.

## Safety

This firmware reports engine alarms on a boat. Do not remove or weaken an alarm path, or change gating delays, without stating the safety impact in the commit message. HALMET runs in parallel with the original panel, which stays the primary alarm indicator.

A `v*` tag puts the firmware on the public web flasher, where anyone can install it in one click. Tag only after a successful `halmet_espidf` build and, for changes to inputs, engine state or alarms, the bench procedure in [docs/testing-and-validation.md](docs/testing-and-validation.md).
