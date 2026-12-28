# Data model

This document lists every value the firmware publishes and every setting it stores. Signal K paths are defaults; most can be changed in the web UI.

```mermaid
flowchart LR
  subgraph Measured
    revs[revolutions]
    res[sender resistance]
    lvl[tank level]
    vol[tank volume]
    v2[A2 voltage]
    temp[4 temperatures]
  end
  subgraph Derived
    ign[ignition]
    run[running]
    chg[charging]
    al[4 gated alarms]
  end
  Measured --> SK[(Signal K)]
  Derived --> SK
  revs --> N488[PGN 127488]
  v2 --> N489[PGN 127489]
  al --> N489
  lvl --> N505[PGN 127505]
  temp --> N130[PGN 130316]
```

## Signal K

All values are sent as deltas from the source named after the hostname (`Yanmar3GM30F`).

| Path | Type / unit | Update | Source | Config path for the SK path |
|---|---|---|---|---|
| `propulsion.main.revolutions` | number, Hz (rev/s; ×60 for rpm) | 500 ms | D1 | `/Tacho main/Revolutions SK Path` |
| `tanks.fuel.main.senderResistance` | number, ohm | 500 ms | A1 | `/Tanks/Fuel/Resistance/SK Path` |
| `tanks.fuel.main.currentLevel` | number, ratio 0–1 | 500 ms | A1 | `/Tanks/Fuel/Current Level SK Path` |
| `tanks.fuel.main.currentVolume` | number, m³ | 500 ms | A1 | `/Tanks/Fuel/Current Volume SK Path` |
| `propulsion.main.alternatorVoltage` | number, V | 500 ms | A2 | `/Engine State/Panel Voltage SK Path` |
| `propulsion.main.state.ignition` | boolean | 500 ms | A2 | `/Engine State/Ignition SK Path` |
| `propulsion.main.state.running` | boolean | 500 ms | A2, D1, D4 | `/Engine State/Running SK Path` |
| `electrical.alternators.main.charging` | boolean | 500 ms | A2 | `/Engine State/Charging SK Path` |
| `propulsion.main.alarms.saildriveSeal` | boolean | 500 ms | D2, A2 | `/Alarm D2/SK Path` |
| `propulsion.main.alarms.overTemperature` | boolean | 500 ms | D3, A2 | `/Alarm D3/SK Path` |
| `propulsion.main.alarms.lowOilPressure` | boolean | 500 ms | D4, A2, D1 | `/Alarm D4/SK Path` |
| `propulsion.main.alarms.notCharging` | boolean | 500 ms | A2, D1 | `/Engine State/Not Charging SK Path` |
| `propulsion.main.seawaterInletTemperature` | number, K | 2 s | 1-Wire | `/Temperature/Seawater Inlet/SK Path` |
| `propulsion.main.exhaustTemperature` | number, K | 2 s | 1-Wire | `/Temperature/Exhaust Outlet/SK Path` |
| `environment.inside.engineRoom.temperature` | number, K | 2 s | 1-Wire | `/Temperature/Engine Room/SK Path` |
| `electrical.alternators.main.temperature` | number, K | 2 s | 1-Wire | `/Temperature/Alternator/SK Path` |

Temperatures are in kelvin, as Signal K requires (°C = K − 273.15). `propulsion.main.seawaterInletTemperature` is not in the Signal K specification, like `propulsion.main.alternatorVoltage`; the other three temperature paths are.

Booleans are `true` when the state is on or the alarm is active. The raw `alarm.D2` to `alarm.D4` outputs of the upstream example are disabled; the gated values replace them.

Example delta:

```json
{
  "context": "vessels.self",
  "updates": [{
    "source": { "label": "Yanmar3GM30F" },
    "values": [
      { "path": "propulsion.main.revolutions", "value": 31.5 },
      { "path": "propulsion.main.state.running", "value": true },
      { "path": "propulsion.main.alarms.lowOilPressure", "value": false }
    ]
  }]
}
```

## NMEA 2000

### Device identity

| Field | Value |
|---|---|
| Model ID | `Yanmar3GM30F` |
| Model serial code | `20261212` |
| Product code | 104 |
| Software / model version | `1.0.0` / `1.0.0` |
| Unique number | Low 21 bits of the ESP32 MAC, which differ per board (`GetBoardSerialNumber()`) |
| Device function / class | 140 Engine / 50 Propulsion |
| Manufacturer code | 172 (Yanmar) |
| Default source address | 71 |
| Mode | Node only, forwarding disabled |

### Transmitted PGNs

| PGN | Name | Period | Instance | Expiry of inputs |
|---|---|---|---|---|
| 127488 | Engine Parameters, Rapid Update | 100 ms | engine 0 | 1 s |
| 127489 | Engine Parameters, Dynamic | 500 ms | engine 0 | 5 s |
| 127505 | Fluid Level | 2 500 ms | tank 0, type Fuel | 10 s |
| 130316 | Temperature, Extended Range | 2 000 ms per sensor | temperature 0 to 3 | 10 s |

A field whose input has expired is sent as "not available". This includes the alternator potential and the tank level when the ADS1115 stops answering. PGN 127488 and 127489 are sent even when every field is unavailable. PGN 130316 is not sent for a sensor until its first reading, so a sensor that is not fitted does not appear on the bus.

### PGN 127488 fields

| Field | Source |
|---|---|
| Engine speed | D1 revolutions × 60, rpm |
| Boost pressure, tilt/trim | Not available |

### PGN 127489 fields

| Field | Source |
|---|---|
| Alternator potential | A2 voltage |
| Discrete status 1, Over Temperature | `temperature_alarm` |
| Discrete status 1, Low Oil Pressure | `oil_pressure_alarm` |
| Discrete status 1, Charge Indicator | `not_charging_alarm` |
| Discrete status 2, Warning Level 1 | `saildrive_alarm` |
| Oil pressure / temperature, coolant temperature, fuel rate, engine hours, coolant/fuel pressure, load, torque | Not available |
| Other status bits | Not set |

### PGN 127505 fields

| Field | Source |
|---|---|
| Instance / type | 0 / Fuel (configurable) |
| Level | Tank level × 100, % |
| Capacity | 200 L default (configurable) |

### PGN 130316 fields

One message per sensor. Instance and source are configurable.

| Sensor | Instance | Source |
|---|---|---|
| Seawater Inlet | 0 | 0 (sea) |
| Exhaust Outlet | 1 | 14 (exhaust gas) |
| Engine Room | 2 | 3 (engine room) |
| Alternator | 3 | 129 (user defined) |

The set temperature field is not available. See [temperature-sensors.md](temperature-sensors.md#behaviour) for the limits of the sea temperature and the alternator source.

## Configuration (web UI)

Settings are stored as JSON files in the SPIFFS partition and survive reboots and OTA updates. Paths marked *restart* take effect after a reboot.

```mermaid
flowchart TB
  root((Config))
  root --> tacho["/Tacho main"]
  tacho --> t1[Pin]
  tacho --> t2[Revolution Multiplier]
  tacho --> t3[Revolutions SK Path]
  root --> tanks["/Tanks/Fuel"]
  tanks --> k1[Resistance/SK Path]
  tanks --> k2[Level Curve]
  tanks --> k3[Current Level SK Path]
  tanks --> k4[Total Volume]
  tanks --> k5[Current Volume SK Path]
  tanks --> k6[NMEA 2000]
  root --> a2["/Voltage A2"]
  root --> es["/Engine State"]
  es --> e1[Ignition / Running / Charging / Not Charging SK Path]
  es --> e2[Panel Voltage SK Path]
  root --> al["/Alarm D2, D3, D4"]
  al --> l1[SK Path]
  root --> temp["/Temperature/&lt;name&gt;"]
  temp --> m1[Sensor]
  temp --> m2[SK Path]
  root --> n2k["/NMEA 2000"]
  n2k --> n1[Engine 1 Rapid Update]
  n2k --> n2[Engine 1 Dynamic]
  n2k --> n3[Enable Watchdog]
  n2k --> n4[Temperature &lt;name&gt;]
```

| Config path | Contents | Default |
|---|---|---|
| `/Tacho main/Pin` | Tacho input pin | GPIO 23 |
| `/Tacho main/Revolution Multiplier` | Revolutions per pulse | 0.01 (100 pulses/rev) |
| `/Tanks/Fuel/Level Curve` | Piecewise linear Ω → ratio | (0 Ω, 0), (180 Ω, 1), (1000 Ω, 1) |
| `/Tanks/Fuel/Total Volume` | Linear multiplier, ratio → m³ | 0.12 (120 L) |
| `/Tanks/Fuel/NMEA 2000` | Tank instance, type, capacity | 0, Fuel, 200 L |
| `/Voltage A2` | `calibration_factor` (*restart*) | 1.0 |
| `/NMEA 2000/Engine 1 Rapid Update` | `engine_instance` | 0 |
| `/NMEA 2000/Engine 1 Dynamic` | `engine_instance` | 0 |
| `/NMEA 2000/Enable Watchdog` | Reboot after 2 min without received N2K messages (*restart*) | off |
| `/Temperature/<name>/Sensor` | 1-Wire `address` of the DS18B20 (*restart*); `found` is read-only | Next free sensor, stored at first detection |
| `/NMEA 2000/Temperature <name>` | `temperature_instance`, `temperature_source` | See [PGN 130316 fields](#pgn-130316-fields) |
| SK path items listed above | Signal K path | as in the Signal K table |

`<name>` is `Seawater Inlet`, `Exhaust Outlet`, `Engine Room` or `Alternator`.

The tank volume (120 L) and the NMEA 2000 tank capacity (200 L) are independent defaults. Set both to the real capacity of your tank.

## Status page

| Item | Group | Meaning |
|---|---|---|
| NMEA 2000 Received Messages | NMEA 2000 | Messages received from the bus |
| NMEA 2000 Transmitted Messages | NMEA 2000 | Application messages accepted by `SendMsg` (one per PGN, not per CAN frame) |
| Largest free block (bytes) | System | Largest contiguous heap block; TLS needs a large one |
| Main loop min free stack (bytes) | System | Stack high-water mark of the main task |

## OLED display

Optional. The firmware looks for a display at I2C address 0x3C at boot and skips it if nothing answers.

| Row | Content |
|---|---|
| 0 | `Host: Yanmar3GM30F` |
| 1 | `IP: <address>`, `0.0.0.0` until WiFi connects |
| 2 | `Tank A1: <percent>` |
| 3 | `RPM D1: <rpm>` |
| 4 | `Alarm: <c><s><t><o>`, `*` active, `_` inactive: not charging, saildrive, temperature, oil |
| 5 | `Sea inlet: 18.5 C`, then `Exhaust`, `Eng room`, `Alternator`: one connected DS18B20 at a time, next one every 3 s. Sensors without a reading in the last 10 s are skipped; empty if none answers |
| 6 | `A2: 12.6 V`: panel voltage, updated every 500 ms. Keeps the last value if the ADS1115 stops answering |
