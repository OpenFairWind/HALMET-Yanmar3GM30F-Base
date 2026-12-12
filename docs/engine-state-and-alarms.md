# Engine state and alarm gating

The raw alarm inputs are only meaningful in some engine states (see [hardware-and-wiring.md](hardware-and-wiring.md#why-the-alarm-lines-read-low-with-the-key-off)). The firmware derives three state variables and uses them to gate four alarms. The code is the "Engine state and alarm gating" section of [`src/main.cpp`](../src/main.cpp).

## Parameters

All thresholds are `EDIT:` constants in `main.cpp`. Changing them needs a rebuild.

| Constant | Default | Meaning |
|---|---|---|
| `kIgnitionOnVoltage` | 10.0 V | A2 above this: ignition on |
| `kIgnitionOffVoltage` | 8.0 V | A2 below this: ignition off |
| `kChargingOnVoltage` | 13.3 V | A2 above this: alternator charging |
| `kChargingOffVoltage` | 13.0 V | A2 below this: not charging |
| `kRunningRevs` | 5.0 rev/s (300 rpm) | Tacho above this: engine turning under its own power |
| `kOilPressureDelayMs` | 5 000 ms | Oil pressure alarm grace period after start |
| `kChargeDelayMs` | 30 000 ms | Alternator cut-in grace period after start |

## State derivation

### Ignition and charging (from A2)

Both use hysteresis so that noise around a threshold does not make the state flicker.

![A2 voltage bands](figures/a2-voltage-bands.svg)

```mermaid
stateDiagram-v2
  direction LR
  [*] --> IgnitionOff
  IgnitionOff --> IgnitionOn: A2 > 10.0 V
  IgnitionOn --> IgnitionOff: A2 < 8.0 V
  note right of IgnitionOn: 8.0 V ≤ A2 ≤ 10.0 V keeps the previous state
```

```mermaid
stateDiagram-v2
  direction LR
  [*] --> NotCharging
  NotCharging --> Charging: A2 > 13.3 V
  Charging --> NotCharging: A2 < 13.0 V
```

### Running (from D1 and ignition)

```mermaid
stateDiagram-v2
  [*] --> Stopped
  Stopped --> Turning: revs above 5 rev/s, set running_since
  Turning --> Stopped: revs at or below 5 rev/s, clear running_since
  state Turning {
    [*] --> Grace
    Grace --> OilArmed: run time > 5 s
    OilArmed --> ChargeArmed: run time > 30 s
  }
```

`running = ignition_on AND running_since ≠ 0`. Ignition is part of the condition, so an engine that spins down after the key is turned off stops counting as running as soon as A2 drops below 8 V. `running_since` is forced non-zero (`millis() | 1`) so that 0 can mean "not running".

## Gating rules

Every 500 ms the gating loop computes:

```
run_ms        = running ? millis() − running_since : 0
saildrive     = ignition_on AND raw_D2
temperature   = ignition_on AND raw_D3
oil_pressure  = running AND run_ms > 5 000 AND raw_D4
not_charging  = running AND run_ms > 30 000 AND NOT charging
```

where `raw_Dx = (pin Dx reads LOW)`.

```mermaid
flowchart TB
  subgraph inputs[Inputs]
    IGN[ignition_on]
    RUN[running, run_ms]
    CHG[charging]
    R2[raw D2]
    R3[raw D3]
    R4[raw D4]
  end
  AND2{{AND}}
  AND3{{AND}}
  AND4{{"AND, run_ms > 5 s"}}
  ANDC{{"AND NOT, run_ms > 30 s"}}
  IGN --> AND2
  R2 --> AND2 --> SA[Saildrive seal alarm]
  IGN --> AND3
  R3 --> AND3 --> TA[Over temperature alarm]
  RUN --> AND4
  R4 --> AND4 --> OA[Low oil pressure alarm]
  RUN --> ANDC
  CHG --> ANDC --> NC[Not charging alarm]
```

### Truth table

| Situation | Ignition | Running | run_ms | D2/D3/D4 pins | Saildrive | Temp | Oil | Not charging |
|---|---|---|---|---|---|---|---|---|
| Key off | off | no | 0 | LOW/LOW/LOW | – | – | – | – |
| Key on, engine stopped | on | no | 0 | HIGH/HIGH/LOW | – | – | – | – |
| Cranking | on | no | 0 | HIGH/HIGH/LOW | – | – | – | – |
| Just started | on | yes | < 5 s | HIGH/HIGH/LOW | – | – | – | – |
| Running, oil pressure built | on | yes | 5–30 s | HIGH/HIGH/HIGH | – | – | – | – |
| Running, alternator not charging | on | yes | > 30 s | HIGH/HIGH/HIGH | – | – | – | **ALARM** |
| Running, overheating | on | yes | any | HIGH/LOW/HIGH | – | **ALARM** | – | – |
| Running, oil pressure lost | on | yes | > 5 s | HIGH/HIGH/LOW | – | – | **ALARM** | – |
| Key on, seal leak | on | any | any | LOW/HIGH/any | **ALARM** | – | – | – |

### Timeline

![Alarm gating timeline](figures/alarm-timeline.svg)

```mermaid
gantt
  title Start, run and stop cycle (illustrative)
  dateFormat ss
  axisFormat %S s
  section Inputs
  Key on (A2 > 10 V)          :a1, 00, 50s
  Cranking                     :a2, 03, 2s
  Running (revs > 5 rev/s)     :a3, 05, 40s
  Charging (A2 > 13.3 V)       :a4, 08, 37s
  D4 raw LOW (no oil pressure) :crit, a5, 00, 7s
  section Gated outputs
  Oil alarm suppressed (grace) :done, b1, 05, 5s
  Oil alarm armed              :b2, 10, 35s
  Not-charging check armed     :b3, 35, 10s
```

## Outputs

The gated values are `ObservableValue<bool>` objects, re-emitted every 500 ms even when they do not change. This is required because the NMEA 2000 dynamic sender stores each field in a `RepeatExpiring` value that becomes "not available" after 5 s without input.

| Gated value | Signal K path | PGN 127489 field | OLED alarm row position |
|---|---|---|---|
| `ignition_state` | `propulsion.main.state.ignition` | — | — |
| `engine_running` | `propulsion.main.state.running` | — | — |
| `charging_state` | `electrical.alternators.main.charging` | — | — |
| `not_charging_alarm` | `propulsion.main.alarms.notCharging` | Status 1: Charge Indicator | 1 |
| `saildrive_alarm` | `propulsion.main.alarms.saildriveSeal` | Status 2: Warning Level 1 | 2 |
| `temperature_alarm` | `propulsion.main.alarms.overTemperature` | Status 1: Over Temperature | 3 |
| `oil_pressure_alarm` | `propulsion.main.alarms.lowOilPressure` | Status 1: Low Oil Pressure | 4 |

PGN 127489 has no saildrive seal bit, so that alarm is reported as Warning Level 1.

The OLED alarm row shows four characters, `*` for an active alarm and `_` otherwise, in the order above: for example `Alarm: __*_` means over temperature.

## Limitations

- A tacho failure while the engine runs makes the engine look stopped, which disables the oil pressure and not-charging alarms. The temperature and saildrive alarms still work because they only need ignition.
- A2 must be the *ignition-switched* panel supply. Connecting it to the battery directly makes the firmware believe the ignition is always on.
- The thresholds assume a 12 V system. Adjust them for a 24 V system.
- Signal K alarm values are plain booleans, not Signal K `notifications.*` entries. Use a Signal K plugin to raise notifications from them if needed.
