# Configuration and calibration

## First boot

Install the firmware first: with the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) in Chrome or Edge, or by building it (see [build-and-flash.md](build-and-flash.md)). An update installed without erasing keeps the stored settings, so the device skips these steps and reconnects on its own.

```mermaid
sequenceDiagram
  autonumber
  actor U as You
  participant H as HALMET
  participant R as WiFi router
  participant S as Signal K server
  H->>H: Boot, no WiFi configured
  H-->>U: Access point "Yanmar3GM30F"
  U->>H: Join AP, open http://192.168.4.1
  U->>H: Enter WiFi SSID and password, save, restart
  H->>R: Join network as "Yanmar3GM30F"
  H->>S: Discover server (mDNS) and request access
  U->>S: Approve the access request (Security → Access Requests)
  S-->>H: Token
  H->>S: Stream deltas over WebSocket
```

1. Power HALMET (NMEA 2000 or USB). On first boot it opens a WiFi access point named after the hostname, `Yanmar3GM30F`. The SensESP default AP password is `thisisfine`.
2. Join the access point and open `http://192.168.4.1`.
3. Under **Network**, enter your boat WiFi credentials and restart.
4. The device joins your network and is reachable at `http://yanmar3gm30f.local` or at its IP address, shown on the OLED if one is fitted and in your router's device list.
5. The device finds the Signal K server by mDNS and sends an access request. Approve it in the Signal K admin UI under **Security → Access Requests**, with read/write permission. If mDNS discovery fails, set the server address and port in the device's Signal K settings page.

Change the access point password and set a web UI password in the device settings before you leave the boat.

## Tacho multiplier

The tacho input counts pulses and divides by the multiplier setting to get revolutions per second:

```
revolutions [Hz] = pulse frequency [Hz] × multiplier
rpm               = revolutions × 60
```

The default multiplier, 0.01, assumes 100 pulses per revolution, which is unlikely to match your engine. Calibrate it once:

```mermaid
flowchart LR
  A[Run engine at steady speed] --> B[Read reference rpm<br/>panel tacho or optical tachometer]
  B --> C[Read HALMET pulse frequency<br/>f = revolutions ÷ current multiplier]
  C --> D["multiplier = reference rpm ÷ (60 × f)"]
  D --> E[Enter in web UI:<br/>Tacho main Multiplier]
  E --> F[Check at a second speed]
```

1. Run the engine at a steady speed, for example 2000 rpm by a reference tachometer.
2. Read `propulsion.main.revolutions` in Signal K (or `RPM D1 ÷ 60` on the OLED). With the default multiplier, the pulse frequency is `f = revolutions / 0.01`.
3. Compute `multiplier = reference_rpm / (60 × f)`.
4. Enter it in the web UI under **Tacho main Multiplier** and save.
5. Check the reading at a second speed. If it is off by a constant ratio, the multiplier is wrong; if it is off by an offset or noisy, check the wiring.

Example: the reference shows 2000 rpm and HALMET shows 18.0 rev/s with the default multiplier. Then `f = 1800 Hz` and `multiplier = 2000 / (60 × 1800) = 0.01852`, which is 54 pulses per revolution.

The running threshold (`kRunningRevs = 5 rev/s`, 300 rpm) is applied to the *calibrated* value, so calibrate the tacho before relying on the oil pressure and not-charging alarms.

## Fuel tank

The level is computed in three steps, each configurable in the web UI:

```mermaid
flowchart LR
  R["Sender resistance (Ω)"] -- "Level Curve<br/>(piecewise linear)" --> L["Level (ratio 0–1)"]
  L -- "Total Volume<br/>(× capacity m³)" --> V["Volume (m³)"]
  L -- "× 100" --> P["PGN 127505 level (%)"]
```

### Level curve

Default curve: 0 Ω → 0 (empty), 180 Ω → 1 (full), 1000 Ω → 1. Replace it with points measured on your tank:

1. Start with the tank nearly empty. Note `tanks.fuel.main.senderResistance`.
2. Add fuel in known amounts (for example 10 L at a time). After each step, wait for the reading to settle and note the resistance.
3. Enter the (resistance, level ratio) pairs in **Fuel Tank Level Curve**. Use as many points as needed for an irregular tank shape.

If your sender reads high when empty (a European 240–33 Ω sender, for example), the curve simply runs the other way: put the high resistance at 0 and the low at 1.

### Capacity

- **Fuel Tank Total Volume**: multiplier in m³. For a 60 L tank enter 0.060.
- **Tank A1 NMEA 2000**: capacity in litres, plus tank instance and type.

The two are separate settings with different defaults (120 L and 200 L). Set both.

## A2 voltage calibration

1. With the key on and the engine stopped, measure the panel voltage at the A2 terminal with a multimeter.
2. Compare it with `propulsion.main.alternatorVoltage`.
3. Set **Analog Voltage A2 → Calibration factor** to `multimeter_reading / displayed_reading × current_factor`. The device restarts to apply it.

A wrong calibration shifts the ignition and charging thresholds. A 5 % error moves the 13.3 V charging threshold by about 0.7 V.

## Temperature sensors

The DS18B20 sensors are factory calibrated and need no calibration. What needs setting up is which sensor belongs to which name: follow [Assign each sensor to its name](temperature-sensors.md#assign-each-sensor-to-its-name).

| Setting | Default | When to change |
|---|---|---|
| … Temperature Sensor → OneWire address | Next free sensor, stored at first detection | Names are swapped, or a sensor was replaced (restart to apply) |
| … Temperature Signal K Path | See [data-model.md](data-model.md#signal-k) | Your dashboard expects another path |

## NMEA 2000 settings

| Setting | Default | When to change |
|---|---|---|
| Engine 1 Rapid Update → engine instance | 0 | Twin engines, or another device already uses instance 0 |
| Engine 1 Dynamic → engine instance | 0 | Keep equal to the rapid update instance |
| Tank A1 NMEA 2000 → instance | 0 | Another fuel tank already uses instance 0 |
| … Temperature NMEA 2000 → instance | 0 to 3 | Another device already uses the instance |
| … Temperature NMEA 2000 → source | 0, 14, 3, 129 | Another sensor already provides sea temperature, or your plotter shows another source type |
| Enable NMEA 2000 Watchdog | off | Turn on to reboot the device after 2 minutes without any received N2K message |

If a chart plotter stops showing engine or fuel data after a firmware update, select HALMET again as the data source: its NMEA 2000 identity can change (see [build-and-flash.md](build-and-flash.md#upgrading-from-an-earlier-version)).

## Backing up the configuration

The configuration lives in the SPIFFS partition. Back it up before you erase the flash, either with the erase option of the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/) or with `pio run -t erase`: both delete it. Installing without erasing keeps it.

Two ways to save it:

- **Per item, over HTTP.** `GET http://<device>/api/config` lists the configuration items; `GET http://<device>/api/config/<path>` returns one as JSON (URL-encode the path, for example `/api/config/%2FTacho%20main%2FRevolution%20Multiplier`). Store the JSON files with the test record.
- **Whole partition, over USB.** Read the SPIFFS partition with esptool:

  ```bash
  pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32 read_flash 0x670000 0x180000 spiffs-backup.bin
  ```

  Restore it with the same command and `write_flash 0x670000 spiffs-backup.bin`. This copies every setting, including WiFi and the Signal K token, so treat the file as a secret.
