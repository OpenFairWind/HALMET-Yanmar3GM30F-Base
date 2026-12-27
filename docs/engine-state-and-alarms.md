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
| `kAlternatorOnVoltage` | 13.8 V | A2 above this: alternator output, counts as running |
| `kAlternatorOffVoltage` | 13.6 V | A2 below this: no alternator output |
| `kOilPressureDelayMs` | 5 000 ms | Oil pressure alarm grace period after start |
| `kChargeDelayMs` | 30 000 ms | Alternator cut-in grace period after start |
| `kTachoLossDelayMs` | 10 000 ms | After the tacho stops, how long A2 must stay at alternator level before the oil alarm trusts the alternator alone |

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

`alternator_output` works the same way with 13.8 V / 13.6 V. It is stricter than `charging` on purpose: after the engine stops, the battery surface charge can hold A2 above 13 V for minutes, but it drops below 13.6 V within seconds. `charging` drives the charging output and the not-charging alarm; `alternator_output` is only used to detect a running engine.

### Running (from D1, A2 and ignition)

The engine counts as running when any of three independent signs is present, all of which only happen while the engine turns:

| Sign | Source | Covers |
|---|---|---|
| Tacho turning | D1 above 5 rev/s | Normal case |
| Alternator output | A2 above 13.8 V | Failed tacho: keeps the oil pressure alarm armed |
| Oil pressure present | D4 HIGH (switch open) with ignition on | Failed tacho *and* alternator: keeps the not-charging alarm armed |

```mermaid
stateDiagram-v2
  [*] --> Stopped
  Stopped --> Turning: ignition on and (tacho or alternator output or oil pressure), set running_since
  Turning --> Stopped: ignition off, or none of the three, clear running_since
  state Turning {
    [*] --> Grace
    Grace --> OilArmed: run time > 5 s
    OilArmed --> ChargeArmed: run time > 30 s
  }
```

```
tacho_turning        = revs > 5 rev/s                         (D1 consumer)
oil_pressure_present = NOT raw_D4                             (gating loop)
running              = ignition_on AND (tacho_turning OR alternator_output
                                        OR oil_pressure_present)
```

Oil pressure counts as running but cannot arm its own alarm: when the pressure drops it stops being evidence of anything. The oil pressure alarm therefore needs `turning_proven`, which is the tacho, or the alternator after `kTachoLossDelayMs` without the tacho. That delay is what tells a stop from a tacho failure: when the engine stops, A2 falls below 13.6 V within seconds; when the tacho fails, A2 stays at alternator level.

The gating loop sets `running_since` on the first tick where `running` is true and clears it when `running` goes false. Ignition is part of the condition, so an engine that spins down after the key is turned off stops counting as running as soon as A2 drops below 8 V. `running_since` is never 0, so that 0 can mean "not running". Each tick reads `millis()` once and uses that value both to set and to subtract the start times; a start time later than "now" would wrap the unsigned difference and skip the grace periods.

## Gating rules

Every 500 ms the gating loop computes:

```
running        = ignition_on AND (tacho_turning OR alternator_output OR NOT raw_D4)
run_ms         = running ? millis() − running_since : 0
no_tacho_ms    = (running AND NOT tacho_turning) ? millis() − no_tacho_since : 0
turning_proven = tacho_turning OR (alternator_output AND no_tacho_ms > 10 000)
saildrive      = ignition_on AND raw_D2
temperature    = ignition_on AND raw_D3
oil_pressure   = running AND turning_proven AND run_ms > 5 000 AND raw_D4
not_charging   = running AND run_ms > 30 000 AND NOT charging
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
  PRV[turning_proven] --> AND4
  R4 --> AND4 --> OA[Low oil pressure alarm]
  RUN --> ANDC
  CHG -. alternator output feeds .-> RUN
  R4 -. oil pressure present feeds .-> RUN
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
| Running, tacho failed, oil pressure lost | on | yes (alternator) | > 5 s, tacho lost > 10 s | HIGH/HIGH/LOW | – | – | **ALARM** | – |
| Running, tacho and alternator failed | on | yes (oil pressure) | > 30 s | HIGH/HIGH/HIGH | – | – | – | **ALARM** |
| Engine stopped, key still on, A2 decaying | on | until A2 < 13.6 V | — | HIGH/HIGH/LOW | – | – | – (A2 falls within 10 s) | – |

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

- One failed sensor no longer hides an alarm. With a failed tacho, the alternator keeps the oil pressure alarm armed; there is a gap of `kTachoLossDelayMs` (10 s) right after the tacho fails. With a failed tacho and a failed alternator, oil pressure keeps the not-charging alarm armed, which reports the alternator failure.
- Still not covered: tacho failed, alternator failed, *and* oil pressure lost. With all three gone, nothing tells a running engine from a stopped one, so the oil pressure alarm is silent. The panel oil lamp still lights. The temperature and saildrive alarms always work because they only need ignition.
- With the key on and the engine stopped, a shore charger or solar regulator holding the panel bus above 13.8 V counts as running. After 10 s the oil pressure alarm sounds (the switch is closed with the engine stopped). It is a false alarm, not a missed one, and the panel oil lamp is lit at the same time. Turn the key off after stopping the engine.
- If the D4 tap reads HIGH with the engine stopped (broken tap wire on a floating input, or a failed-open oil switch), the engine counts as running, and after 30 s a false not-charging alarm sounds with the key on. The real oil pressure alarm is also lost in that case. The key-on step of the on-engine test catches it: with the engine stopped, `running` must read false.
- The 13.8 V and 10 s values assume a regulated alternator and an A2 that falls quickly after shutdown. Check both with the on-engine test in [testing-and-validation.md](testing-and-validation.md#3-on-engine-test).
- If the ADS1115 stops answering, each read gives up after 50 ms, logs `ADS1115 channel n: no answer` and publishes nothing. The engine state keeps its last values: alarms that were armed stay armed, but turning the key off is not noticed and then raises false alarms. If the ADC does not answer from boot, ignition stays off and no alarm is raised. In both cases the alternator voltage on NMEA 2000 becomes "not available" after 5 s.
- A2 must be the *ignition-switched* panel supply. Connecting it to the battery directly makes the firmware believe the ignition is always on.
- The thresholds assume a 12 V system. Adjust them for a 24 V system.
- Signal K alarm values are plain booleans, not Signal K `notifications.*` entries. Use a Signal K plugin to raise notifications from them if needed.
