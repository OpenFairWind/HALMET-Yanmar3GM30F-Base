# Testing and validation

There are no automated tests in this repository (`test/` is the PlatformIO placeholder). A build is validated in three stages:

```mermaid
flowchart LR
  B["1. Build<br/>pio run succeeds"] --> T["2. Bench test<br/>bench supply, test signal"] --> E["3. On-engine test<br/>start, run, stop cycle"]
  T -- fail --> FIX[Fix and rebuild]
  E -- fail --> FIX
  FIX --> B
```

To validate a published release instead of your own build, install it with the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/), skip the build check, and start at the bench test. Release builds keep the GPIO 33 test output on, so the bench cases run unchanged.

## 1. Build check

```bash
pio run
```

The build must finish without errors. Record the commit hash, `pio --version`, and the firmware SHA-256 (see [build-and-flash.md](build-and-flash.md#build-steps)).

For a release installed from the [web flasher](https://openfairwind.github.io/HALMET-Yanmar3GM30F-Base/), record instead the release tag and the SHA-256 of `firmware-merged.bin`; the flasher page shows both.

### Boot check

With only USB connected, flash the build and watch the serial log for at least a minute:

- `rst:0x1 (POWERON_RESET)` appears once, not repeatedly.
- `TWAI driver started successfully` and `HTTP server started` appear.
- `Voltage A2: …` appears every 500 ms, near 0 V, with no `ADS1115 … no answer` lines.
- Without a display, `No SSD1306 display found, skipping it` appears. With one, that line is absent and the screen shows the rows listed in [data-model.md](data-model.md#oled-display).

`NO_AP_FOUND` warnings are normal while the configured WiFi network is out of range. This check does not cover the alarms.

## 2. Bench test

### Equipment

| Item | Use |
|---|---|
| Adjustable bench power supply, 0–15 V | Simulates the panel 12 V on A2 |
| Three 1 kΩ resistors | Pull-ups on D2–D4, standing in for the panel lamps |
| Jumper wires | Short D2–D4 to GND to simulate alarms |
| 0–220 Ω potentiometer or resistor set | Simulates the fuel sender on A1 |
| Laptop with a browser and a Signal K server (or Signal K Data Browser) | Read outputs |
| Optional: NMEA 2000 bench network or USB gateway | Check PGNs |

### Bench setup

```mermaid
flowchart LR
  PSU["Bench PSU +"] --> A2[A2]
  PSU --> R2[1 kΩ] --> D2[D2]
  PSU --> R3[1 kΩ] --> D3[D3]
  PSU --> R4[1 kΩ] --> D4[D4]
  GPIO33["GPIO 33<br/>380 Hz test output"] --> D1[D1]
  POT["Potentiometer<br/>0–220 Ω"] --> A1[A1]
  GNDPSU["Bench PSU −"] --> GND[HALMET GND]
```

The test output on GPIO 33 (`ENABLE_TEST_OUTPUT_PIN`) produces 380 Hz. With the default multiplier (0.01) that is 3.8 rev/s (228 rpm), which is *below* the 5 rev/s running threshold. To test the running state on the bench, set the tacho multiplier in the web UI to 0.02, which gives 7.6 rev/s (456 rpm). Restore the calibrated value afterwards.

### Test cases

Wait at least 1 s after each change (two gating cycles). "–" means `false`.

D4 is the oil pressure switch: D4 pulled up (HIGH) with the key on means "oil pressure present", which the firmware takes as a sign of a running engine. Cases that simulate a stopped engine therefore ground D4, as the closed oil switch does on the boat.

| # | A2 | Tacho | D2 / D3 / D4 | Expected ignition / running / charging | Expected alarms (saildrive, temp, oil, not charging) |
|---|---|---|---|---|---|
| B1 | 0 V | off | open (no supply) | – / – / – | – – – – |
| B2 | 12.0 V | off | D2, D3 pulled up, D4 to GND | true / – / – | – – – – (key on, engine stopped) |
| B3 | 12.0 V | off | D4 to GND | true / – / – | – – – – (oil not armed) |
| B4 | 12.0 V | on (7.6 rev/s) | D4 to GND, first 5 s | true / true / – | – – – – |
| B4a | 12.0 V | off → on, 10 times | D4 to GND | true / true / – after each start | – – – – for the first 5 s of *every* start (grace period never skipped) |
| B5 | 12.0 V | on | D4 to GND, after 5 s | true / true / – | – – **true** – |
| B6 | 12.0 V | on | pulled up, after 30 s | true / true / – | – – – **true** |
| B7 | 14.0 V | on | pulled up | true / true / true | – – – – |
| B8 | 14.0 V | on | D3 to GND | true / true / true | – **true** – – |
| B9 | 12.0 V | off | D2 to GND, D4 to GND | true / – / – | **true** – – – |
| B10 | 9.0 V, from 12 V | off | D4 to GND | true / – / – (hysteresis holds) | – – – – |
| B11 | 7.5 V | off | pulled up | – / – / – | – – – – |
| B12 | 13.2 V, from 14 V | on | pulled up | true / true / true (hysteresis holds) | – – – – |
| B13 | 12.9 V | on | pulled up | true / true / – | after 30 s of running: not charging **true** |
| B13a | 14.0 V | off | D4 to GND, first 10 s | true / true / true (alternator fallback) | – – – – (tacho loss not yet confirmed) |
| B13b | 14.0 V | off | D4 to GND, after 10 s | true / true / true | – – **true** – (tacho failure does not hide low oil pressure) |
| B13c | 14.0 V → 13.0 V within 5 s | on → off | D4 to GND when tacho stops | true / true → – / true → – | – – – – (normal stop, key on: no false oil alarm) |
| B13d | 12.0 V | off | pulled up, after 30 s | true / true (oil pressure) / – | – – – **true** (tacho and alternator failed) |
| B13e | 13.7 V, from 14 V | off | pulled up | true / true / true | – – – – (13.6–13.8 V hysteresis holds alternator output) |
| B14 | any | — | — | Pot at 0 Ω, 90 Ω, 180 Ω | Level ≈ 0, 0.5, 1 with the default curve |

### Temperature sensors

Skip these cases if no DS18B20 is fitted. Connect the sensors as in [temperature-sensors.md](temperature-sensors.md).

| # | Action | Expected |
|---|---|---|
| T1 | Boot with no sensor | No temperature paths and no PGN 130316; everything else works |
| T2 | Connect one sensor at a time, restarting each time | Log shows `Found OneWire sensor …`; the names fill in the order Seawater Inlet, Exhaust Outlet, Engine Room, Alternator |
| T3 | All four at room temperature | Readings within 1 °C of each other and of a reference thermometer |
| T4 | Warm one probe in your hand | Only the matching Signal K path and PGN 130316 instance rise |
| T5 | Boot with the Seawater Inlet sensor unplugged | It publishes nothing; the other three keep their names |
| T6 | Unplug one sensor while running | PGN 130316 for it becomes "not available" after 10 s; the others go on, and the OLED skips it |
| T7 | Repeat B5 and B8 with all sensors connected | Same alarms as before |

### Where to look

| Output | Where |
|---|---|
| Signal K paths | Signal K Data Browser, filter on `propulsion.main`, `electrical.alternators`, `tanks.fuel`, `environment.inside.engineRoom` |
| NMEA 2000 | A gateway or analyzer: PGN 127488 every 100 ms, 127489 every 500 ms, 127505 every 2.5 s, 130316 every 2 s per temperature sensor, from the device named `Yanmar3GM30F` |
| OLED | Row 4 `Alarm:` string, `*` per active alarm; row 5 the connected temperature sensors in turn; row 6 the A2 voltage |
| Status page | `http://<device>/` → status: N2K TX count increasing; largest free block stable |
| Serial log | `pio device monitor`: `Voltage A2: …` and `Temperature …` debug lines |

## 3. On-engine test

Do this with the boat secured in the marina and the cooling water supply open.

```mermaid
sequenceDiagram
  autonumber
  actor T as Tester
  participant E as Engine
  participant H as HALMET outputs
  T->>E: Key off
  H-->>T: ignition false, all alarms false
  T->>E: Key on (panel lamps lit)
  H-->>T: ignition true, running false, no alarms
  T->>E: Crank and start
  H-->>T: running true, oil alarm stays false through start
  Note over H: after ~5 s oil alarm armed, still false (pressure OK)
  Note over H: within 30 s charging true
  T->>E: Run 2 min at idle and at 2000 rpm
  H-->>T: rpm matches reference tacho within 2 %
  T->>E: Stop the engine, leave the key on for 30 s
  H-->>T: A2 below 13.6 V within 10 s, running false, no oil pressure alarm
  T->>E: Key off
  H-->>T: ignition false, running false, no alarms
```

Pass criteria:

- No false alarm in a complete key-on, start, run, stop, key-off cycle.
- The rpm reading matches the reference tachometer within 2 % at idle and at cruise.
- `charging` becomes true within 30 s of starting, and A2 (`propulsion.main.alternatorVoltage`, or the `Voltage A2` serial log) reads above 13.8 V at idle. If it does not, lower `kAlternatorOnVoltage`/`kAlternatorOffVoltage`.
- After stopping the engine with the key on, A2 falls below 13.6 V within 10 s and no oil pressure alarm appears. If A2 falls more slowly, raise `kTachoLossDelayMs` and repeat.
- With the tacho lead disconnected and the engine running, `running` stays true (alternator and oil pressure signs). Grounding the oil sender lead then raises **low oil pressure**, at the latest 10 s after the tacho was disconnected.
- Pulling the alternator excitation lead (or otherwise stopping charging) raises **not charging** 30 s after start, or immediately if already past 30 s.
- With the engine warm, the exhaust outlet, engine room and alternator temperatures have risen from their cold values, and the seawater inlet stays close to the sea temperature.
- If you can safely simulate a temperature or oil-pressure alarm by grounding the sender lead with the engine running, the matching alarm appears within 1 s, and the panel lamp lights at the same time.

## Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| Signal K stays disconnected, log shows `MBEDTLS_ERR_SSL_ALLOC_FAILED` | Flashed the `halmet` env, or a stale `sdkconfig.halmet_espidf` | Delete `sdkconfig.halmet_espidf`, `pio run -t upload` (default env) |
| Web UI very slow on the boat network, fast on the AP | WiFi modem sleep | Make sure `WiFi.setSleep(false)` is present in `main.cpp` |
| All alarms active with the key off | Raw outputs used instead of gated ones | Read `propulsion.main.alarms.*`, not the old `alarm.Dx` paths |
| Oil alarm never arms | No proof the engine turns: tacho not calibrated and A2 below 13.8 V while running, or A2 not on the ignition supply | Calibrate the multiplier; check A2 reads ≈12 V with key on and > 13.8 V while running |
| Oil alarm about 10 s after stopping, key still on | A2 held above 13.8 V by a charger, or falling slower than `kTachoLossDelayMs` | Turn the key off after stopping; otherwise raise `kTachoLossDelayMs`. See [engine-state-and-alarms.md](engine-state-and-alarms.md#limitations) |
| Not-charging alarm with key on, engine stopped | D4 reads HIGH with the engine stopped: broken D4 tap | Check the D4 tap; with the key on and the engine stopped, D4 must read LOW |
| Tank always empty | CCS jumper missing on A1 | Fit the CCS jumper on A1, see [hardware-and-wiring.md](hardware-and-wiring.md#analog-inputs-ads1115) |
| A2 voltage wrong or offset | CCS jumper fitted on A2 | Remove the CCS jumper from A2 |
| Ignition always true | A2 wired to the battery instead of the switched panel supply | Move A2 to the ignition-switched line |
| rpm low and jittery at high speed | Interrupt counter instead of PCNT | Keep `DigitalInputPcntCounter` in `halmet_digital.cpp` |
| rpm wrong by a constant factor | Multiplier not calibrated | See [configuration-and-calibration.md](configuration-and-calibration.md#tacho-multiplier) |
| N2K fields show "not available" intermittently | Gated outputs not re-emitted | Keep the 500 ms gating loop; check the event loop is not blocked |
| Board restarts every few seconds, log shows repeated `rst:0x1 (POWERON_RESET)` and USB disconnects | Supply drops when WiFi starts: weak USB port, hub or cable | Connect directly to the computer with a short cable, try another port, or power from 12 V through NMEA 2000. If it continues with nothing else connected, suspect the board |
| Upload fails with `Unable to verify flash chip connection` | Upload speed too high for the cable, port or hub | Lower `upload_speed`, see [build-and-flash.md](build-and-flash.md#flashing-over-usb) |
| Log shows `High error counters detected` from `NMEA2000_esp32` | No powered NMEA 2000 bus connected, or a bus fault | Ignore on the bench without a bus. On the boat, check the drop cable, bus power and termination |
| Log shows `Failed adding service http.tcp` or `signalk-sensesp.tcp` at boot | The mDNS service could not be announced at startup | If `yanmar3gm30f.local` does not work, use the IP address |
| Device reboots every 2 minutes | NMEA 2000 watchdog on, no traffic on the bus | Check the drop cable and bus power, or turn off the watchdog |
| Windows build fails with path errors | Long path or spaces | Move the project to a short path such as `C:\src\halmet` |
| Log shows `ADS1115 channel n: no answer`, ignition state frozen or always false | ADC not answering on I2C (0x4B) | Check the I2C wiring and add-ons on the bus, then restart. Alarms are not reliable until it is fixed |
| No temperature sensor found at boot | Header not soldered, wires swapped, or no contact | Check DQ, 3V3 and GND at the junction box, then restart. The bus is scanned only at boot |
| Log shows `OneWire sensor … is missing` | The stored sensor is disconnected or was replaced | Check its cable and restart, or see [Replace a sensor](temperature-sensors.md#replace-a-sensor) |
| Log shows `Unable to allocate a OneWire sensor` | Fewer than four sensors connected | Normal if you fitted fewer; otherwise check the wiring |
| Log shows `Failed to read 1-Wire device` now and then | Interference or long cables | Shorten the sensor cables, move them away from power cables, use twisted pair for the bus |
| Two temperatures swapped | Sensors were all connected at the first boot | Exchange the addresses, see [Assign each sensor to its name](temperature-sensors.md#assign-each-sensor-to-its-name) |
| A temperature jumps to exactly 85 °C | The sensor lost power for a moment: 85 °C is its power-on value | Check the 3V3 and GND connections |
| No OLED output | Display absent or not at 0x3C | The firmware skips the display and logs `No SSD1306 display found`; check the wiring and I2C address, then restart |

## Test record template

Copy this into your notes for each validated build.

```text
Date:
Tester:
Installed from:                      own build / release via web flasher / release via esptool
Release tag:                         (releases only)
Repository commit:                   (git rev-parse HEAD; own builds only)
Working tree clean:                  yes / no
PlatformIO Core version:
Resolved libraries:                  (pio pkg list -e halmet_espidf)
firmware SHA-256:                    (firmware.bin for own builds, firmware-merged.bin for releases)
HALMET hardware revision:
Engine / harness:                    Yanmar 3GM30F, panel type:
Configuration backup file(s):
Calibration:
  Tacho multiplier:                  value, reference instrument, rpm points
  Tank curve:                        (Ω, ratio) pairs, method
  A2 calibration factor:             multimeter model, reading
  Temperature sensors:               1-Wire address of each name
Bench tests B1–B14:                  pass / fail (notes)
Temperature tests T1–T7:             pass / fail / not fitted (notes)
On-engine cycle:                     pass / fail (notes)
Deviations from this documentation:
```
