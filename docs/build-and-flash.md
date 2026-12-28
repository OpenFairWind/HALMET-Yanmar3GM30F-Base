# Build and flash

> **Only want to install a release?** Use the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) in Chrome or Edge over USB; no toolchain is needed. See [Web flasher](#web-flasher). The rest of this guide is for building from source.

## Toolchain and pinned versions

The build is reproducible from the repository alone: the platform is pinned by URL, ESP-IDF managed components are locked in `dependencies.lock`, and library versions are constrained in `platformio.ini`.

| Component | Version | Pinned by |
|---|---|---|
| PlatformIO Core | 6.1.x (verified with 6.1.19) | Your installation |
| Platform | pioarduino `platform-espressif32` 53.03.13 | URL in `platformio.ini` |
| Arduino-ESP32 core | 3.1.3 | Platform |
| ESP-IDF | 5.3.2 (`v5.3.2.250210`) | Platform; recorded in `dependencies.lock` |
| Xtensa GCC toolchain | 13.2.0+20240530 | Platform |
| SensESP | ^3.5.0 (resolved 3.6.0) | `platformio.ini` |
| NMEA2000-library | ^4.17.2 (resolved 4.25.1) | `platformio.ini` |
| NMEA2000_twai | Git default branch | `platformio.ini` URL |
| Adafruit ADS1X15 | ^2.3.0 | `platformio.ini` |
| Adafruit SSD1306 | ^2.5.1 | `platformio.ini` |
| SensESP OneWire | ^3.0.2 (resolved 3.0.2) | `platformio.ini` |
| OneWireNg | 0.13.3 (via SensESP OneWire) | SensESP OneWire |
| ReactESP | 3.3.1 (via SensESP) | SensESP |
| ArduinoJson | 7.4.3 (via SensESP) | SensESP |
| `espressif/esp_websocket_client` | ==1.7.0 | `src/idf_component.yml`, `dependencies.lock` |
| Other IDF components (mdns, littlefs, …) | see `dependencies.lock` | `dependencies.lock` |

Library ranges such as `^3.5.0` resolve to the newest compatible release at install time. For a bit-identical rebuild, record the resolved versions after a build and pin them exactly:

```bash
pio pkg list -e halmet_espidf
```

`NMEA2000_twai` is fetched from its Git default branch. To freeze it, append a commit hash to its URL in `platformio.ini` (`...NMEA2000_twai#<commit>`).

## Build environments

```mermaid
flowchart TB
  subgraph pio["platformio.ini"]
    env["[env]<br/>lib_deps, build_flags, partitions"]
    pa["[pioarduino]<br/>platform 53.03.13, arduino, SSL"]
    e32["[esp32]<br/>board esp32dev, LED 2, BUTTON 0"]
    h["[env:halmet]<br/>precompiled Arduino libs<br/>+ esp_websocket_client zip"]
    hi["[env:halmet_espidf] (default)<br/>framework = espidf, arduino<br/>ESP-IDF built from source"]
  end
  env --> h
  pa --> h
  e32 --> h
  h -- extends --> hi
  sd[sdkconfig.defaults] -- authoritative --> hi
  sd -. ignored .-> h
  idf[src/idf_component.yml<br/>dependencies.lock] --> hi
  hi --> flash[[Flash this]]
  h --> check[[Compile check only]]
```

| Environment | Command | Build time | Use |
|---|---|---|---|
| `halmet_espidf` | `pio run` | Several minutes the first time, incremental after | Flash to the device |
| `halmet` | `pio run -e halmet` | Fast | Compile checks; TLS to Signal K fails at runtime |

Only `halmet_espidf` applies `sdkconfig.defaults`. The key setting is `CONFIG_MBEDTLS_DYNAMIC_BUFFER=y`; without it `mbedtls_ssl_setup` fails with `MBEDTLS_ERR_SSL_ALLOC_FAILED` and the Signal K connection never opens.

### `sdkconfig.defaults` summary

| Setting | Value | Why |
|---|---|---|
| `CONFIG_AUTOSTART_ARDUINO` | y | Required by the Arduino core |
| `CONFIG_FREERTOS_HZ` | 1000 | Required by the Arduino core |
| `CONFIG_ESPTOOLPY_FLASHSIZE` | 8MB | Matches HALMET and `default_8MB.csv` |
| `CONFIG_ESPTOOLPY_FLASHMODE_QIO`, `FLASHFREQ_80M` | y | Flash performance |
| `CONFIG_ESP_MAIN_TASK_STACK_SIZE` | 4096 | Mirrors SensESP |
| `CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1` | n | Mirrors SensESP |
| `CONFIG_HTTPD_MAX_REQ_HDR_LEN` | 1024 | Web UI request headers |
| `CONFIG_MBEDTLS_PSK_MODES`, `KEY_EXCHANGE_PSK` | y | Mirrors SensESP |
| `CONFIG_MBEDTLS_DYNAMIC_BUFFER` | y | TLS memory, see above |
| `CONFIG_FREERTOS_USE_TRACE_FACILITY` | y | Per-task stack report in `/api/info` |

After editing `sdkconfig.defaults`, delete `sdkconfig.halmet_espidf` in the project root. It overrides the defaults, survives `pio run -t fullclean`, and is regenerated on the next build.

Memory-tight builds can add `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=8192` to free about 8 KB per TLS connection. Any inbound TLS record larger than 8 KB is then rejected, which breaks the handshake with servers that send long certificate chains. This project keeps the 16 KB default.

## Build steps

```mermaid
flowchart LR
  A[Install PlatformIO] --> B[Clone repo] --> C{sdkconfig.defaults<br/>changed?}
  C -- yes --> D[Delete sdkconfig.halmet_espidf] --> E
  C -- no --> E[pio run] --> F[.pio/build/halmet_espidf/firmware.bin]
  F --> G{First flash or<br/>coming from Arduino build?}
  G -- yes --> H[USB: pio run -t upload]
  G -- no --> I[OTA: espota or web UI]
```

1. Install PlatformIO Core 6.1 or the PlatformIO IDE extension for VS Code.
2. Clone the repository. On Windows use a short path without spaces.
3. Build:

   ```bash
   pio run
   ```

4. The output is `.pio/build/halmet_espidf/firmware.bin`. Record its SHA-256 with the commit hash if you need to prove which binary was flashed:

   ```bash
   shasum -a 256 .pio/build/halmet_espidf/firmware.bin
   ```

## Flashing over USB

To install a released build instead of your own, use the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/).

To flash your build, connect HALMET over USB and run:

```bash
pio run -t upload
```

The upload speed is 2 000 000 baud. If uploads fail (for example with `Unable to verify flash chip connection`), lower `upload_speed` in `platformio.ini` to 921600, or to 460800 if that fails too; some cables, ports and hubs only work at the lower speed. Watch the boot log with:

```bash
pio device monitor
```

The monitor runs at 115200 baud with the ESP32 exception decoder. Opening the serial port can restart the board.

Connect the board directly to the computer. On a weak USB supply it can flash correctly and then restart in a loop when WiFi starts; see [troubleshooting](testing-and-validation.md#troubleshooting).

## Flashing over the air (OTA)

1. In `src/main.cpp`, uncomment `->enable_ota("my_ota_password")` and choose a password. Flash once over USB.
2. In `platformio.ini`, uncomment the `upload_protocol = espota` block and set `upload_port` to the device IP and `--auth` to the password.
3. Run `pio run -t upload` again.

A device running an earlier Arduino-only build needs one USB flash before it can take the `halmet_espidf` image over the air.

## Flash layout

![Partition map](figures/partition-map.svg)

| Name | Type | Offset | Size | Contents |
|---|---|---|---|---|
| nvs | data/nvs | 0x9000 | 20 KB | WiFi driver data, PHY calibration |
| otadata | data/ota | 0xE000 | 8 KB | Which app slot boots |
| app0 | app/ota_0 | 0x10000 | 3.2 MB | Firmware slot A |
| app1 | app/ota_1 | 0x340000 | 3.2 MB | Firmware slot B |
| spiffs | data/spiffs | 0x670000 | 1.5 MB | SensESP configuration (JSON) |
| coredump | data/coredump | 0x7F0000 | 64 KB | Crash dump |

The partition table is unchanged from earlier versions, so a USB flash keeps the WiFi and Signal K settings stored on the device. To wipe them, erase the flash first:

```bash
pio run -t erase
```

## Upgrading from an earlier version

The environment names changed meaning. `halmet` used to be the build to flash; it is now the Arduino compile-check build, and `halmet_espidf` is what you flash. Plain `pio run` and `pio run -t upload` pick `halmet_espidf` automatically.

A previously generated `sdkconfig.halmet_espidf` overrides `sdkconfig.defaults` and survives `pio run -t fullclean`. After pulling a change to `sdkconfig.defaults`, delete it.

This version replaces the raw `alarm.D2` to `alarm.D4` Signal K outputs with gated values under `propulsion.main.alarms.*` (see [data-model.md](data-model.md)). Update any Signal K dashboards or plugins that read the old paths.

Versions up to v1.0.x derived the NMEA 2000 unique number from the vendor prefix of the MAC address, which many boards share. It now comes from the board-specific part, so after the update chart plotters see HALMET as a new device. Select it again as the engine and fuel data source if your plotter asks for one.

## Continuous integration and releases

[`.github/workflows/ci.yml`](../.github/workflows/ci.yml) runs on every push to `main`, every pull request, and on demand (**Actions → CI → Run workflow**).

| Job | What it does |
|---|---|
| Invariants and format | Fails if an [AGENTS.md](../AGENTS.md) invariant that a compile cannot catch is missing (96-frame N2K buffer, PCNT tacho, 500 ms re-emit loop, `WiFi.setSleep(false)`, `halmet_espidf` as default env, no generated files tracked). Checks that the C++ lines *changed* by the push or pull request are formatted with clang-format 23.1.5; existing code is not reformatted. |
| Build halmet_espidf | The build to flash. Uploads `firmware.bin`, `bootloader.bin`, `partitions.bin`, `firmware.elf`, `firmware-merged.bin` and `SHA256SUMS` as a workflow artifact. |
| Build halmet | Compile check of the Arduino-only environment. Its output is not kept. |
| Release | Only for a tag `v*`: publishes the `halmet_espidf` files as a GitHub release. The notes start with the install section in [`.github/release-notes-header.md`](../.github/release-notes-header.md) (web flasher link, esptool, OTA), followed by notes generated from the commits; then starts the web flasher deploy. |

PlatformIO packages (platform, toolchain, ESP-IDF) are cached, keyed on `platformio.ini`, `dependencies.lock` and `src/idf_component.yml`. The first run, and the first after changing one of those files, takes several minutes longer.

To check formatting locally the same way, install the same clang-format and run it against the commit you started from:

```bash
pip install "clang-format==23.1.5"
```

```bash
git clang-format --diff origin/main
```

To publish a release, tag a commit on `main` and push the tag:

```bash
git tag -a v1.0.0 -m "v1.0.0"
```

```bash
git push origin v1.0.0
```

`firmware-merged.bin` holds the bootloader, the partition table and the app in one image, to flash at offset 0x0 without PlatformIO. It ends with the first app slot, so it leaves the stored configuration (spiffs) untouched:

```bash
esptool.py --chip esp32 write_flash 0x0 firmware-merged.bin
```

`firmware.bin` alone is the app image for an OTA update.

## Web flasher

The [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) installs the latest release from Chrome or Edge over USB, with no toolchain. It uses [ESP Web Tools](https://esphome.github.io/esp-web-tools/) and writes `firmware-merged.bin` at 0x0. Before writing it asks whether to erase: keep the settings for an update, erase for a new board.

The page source is [`web-flasher/index.html`](../web-flasher/index.html). [`.github/workflows/pages.yml`](../.github/workflows/pages.yml) deploys it to GitHub Pages: it copies `firmware-merged.bin` from a release into the site (the browser cannot fetch release downloads from another origin), checks it against the release's `SHA256SUMS`, and writes the ESP Web Tools `manifest.json`. The release job starts it after each `v*` release. To publish another release by hand, use **Actions → Web flasher → Run workflow** and give its tag.

To preview the page locally, put a `manifest.json` and a `firmware-merged.bin` next to `index.html` and serve the folder over `http://localhost` (Web Serial needs a secure origin, which localhost counts as).

## Hardware constraint

The tacho uses the ESP32 PCNT peripheral through `DigitalInputPcntCounter`. The firmware targets the original ESP32 that HALMET carries and does not build for other ESP32 variants without changes.
