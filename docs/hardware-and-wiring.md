# Hardware and wiring

> **Safety.** Work on the engine harness with the battery isolator off. HALMET is wired in *parallel* with the cockpit panel: do not cut or reroute the panel wires, and keep the original panel as the primary alarm indicator.

## Bill of materials

| Item | Notes |
|---|---|
| Hat Labs HALMET | ESP32 board with ADS1115 ADC, 4 analog and 4 digital inputs, NMEA 2000 interface |
| SSD1306 128×64 OLED (optional) | I2C address 0x3C; detected at boot, skipped if absent; restart after fitting one |
| DS18B20 temperature sensors (optional, up to 4) | See [temperature-sensors.md](temperature-sensors.md#what-you-need) |
| NMEA 2000 drop cable | Micro-C, to a T-piece on the backbone |
| Hook-up wire, ferrules, splice connectors | Marine grade, tinned copper; one splice per tapped line |
| Inline fuse holder | On any lead that taps a 12 V line (A2) |
| USB data cable | For the first flash and the serial monitor. Connect directly, not through a hub |

## HALMET pin assignment

Defined in [`src/halmet_const.h`](../src/halmet_const.h).

| Terminal | ESP32 GPIO / bus | Used as | Firmware object |
|---|---|---|---|
| D1 | GPIO 23 | Tacho (pulse counter, rising edge) | `ConnectTachoSender(kDigitalInputPin1, "main")` |
| D2 | GPIO 25 | Saildrive seal alarm (active-low) | `ConnectAlarmSender(kDigitalInputPin2, "D2")` |
| D3 | GPIO 27 | Water temperature alarm (active-low) | `ConnectAlarmSender(kDigitalInputPin3, "D3")` |
| D4 | GPIO 26 | Oil pressure alarm (active-low) | `ConnectAlarmSender(kDigitalInputPin4, "D4")` |
| A1 | ADS1115 channel 0 | Fuel sender resistance | `ConnectTankSender(ads1115, 0, "Fuel", "fuel.main")` |
| A2 | ADS1115 channel 1 | Panel 12 V voltage | `ADS1115VoltageInput(ads1115, 1)` |
| A3, A4 | ADS1115 channels 2, 3 | Unused | — |
| I2C | SDA GPIO 21, SCL GPIO 22 | ADS1115 (0x4B), OLED (0x3C) | — |
| 1-Wire | DQ GPIO 4 | Four DS18B20 temperature sensors | `ConnectTemperatureSensors(kOneWirePin, …)` |
| CAN | TX GPIO 19, RX GPIO 18 | NMEA 2000 | `CountingNMEA2000` |
| Test output | GPIO 33 | 380 Hz square wave for bench tests | `ENABLE_TEST_OUTPUT_PIN` |
| LED | GPIO 2 | System status | SensESP |

## Harness connections

![Wiring diagram](figures/wiring.svg)

| Yanmar panel line | Wire colour | HALMET terminal | Active state |
|---|---|---|---|
| Tacho signal | — (check your harness) | D1 | Pulses, frequency ∝ rpm |
| Saildrive seal alarm | green-yellow | D2 | Switch closes to engine GND on alarm: pin LOW |
| Water temperature alarm | blue-white | D3 | Switch closes to engine GND on alarm: pin LOW |
| Oil pressure alarm | yellow-white | D4 | Switch closes to engine GND when pressure is low: pin LOW |
| Panel 12 V (ignition-switched) | — (check your harness) | A2 | ~0 V off, ~12 V on, ~14 V charging |
| Fuel tank sender | — | A1 | Resistance, 0–180 Ω by default |
| Engine / battery negative | — | GND | Common reference, required |

Wire colours are those of the harness this firmware was configured on. Check them against the wiring diagram of your engine before connecting anything.

```mermaid
flowchart LR
  subgraph Panel["Cockpit panel (unchanged)"]
    KEY[Key switch] --> P12[Panel 12 V bus]
    P12 --> L2[Saildrive lamp] --> W2((green-yellow))
    P12 --> L3[Temp lamp] --> W3((blue-white))
    P12 --> L4[Oil lamp] --> W4((yellow-white))
    TACHO[Tachometer]
  end
  subgraph Engine["Engine"]
    SW2[Saildrive seal switch] --> GND1[Engine GND]
    SW3[Water temp switch] --> GND1
    SW4[Oil pressure switch] --> GND1
    TSRC[Tacho source]
  end
  W2 --- SW2
  W3 --- SW3
  W4 --- SW4
  TSRC --- TACHO
  W2 -. tap .-> D2[HALMET D2]
  W3 -. tap .-> D3[HALMET D3]
  W4 -. tap .-> D4[HALMET D4]
  TSRC -. tap .-> D1[HALMET D1]
  P12 -. tap, fused .-> A2[HALMET A2]
  GND1 -. common ground .-> HG[HALMET GND]
```

### Why the alarm lines read LOW with the key off

Each alarm line is pulled up to the panel 12 V only *through its lamp*. With the key off, the panel bus is unpowered, nothing pulls the line up, and HALMET reads LOW on D2, D3 and D4. That looks exactly like three active alarms. The oil pressure switch is also closed (low pressure) at key-on and while cranking. The firmware therefore gates the alarms on ignition and running state; see [engine-state-and-alarms.md](engine-state-and-alarms.md).

```mermaid
flowchart LR
  subgraph off["Key OFF"]
    a1[Panel bus 0 V] --> a2[Lamp] --> a3[Line ~0 V] --> a4[D pin LOW]
  end
  subgraph ok["Key ON, switch open (OK)"]
    b1[Panel bus 12 V] --> b2[Lamp] --> b3[Line ~12 V] --> b4[D pin HIGH]
  end
  subgraph alarm["Key ON, switch closed (alarm)"]
    c1[Panel bus 12 V] --> c2[Lamp lit] --> c3[Line to GND] --> c4[D pin LOW]
  end
```

## Temperature sensors

The four DS18B20 sensors connect to the 1-Wire header, not to the engine harness. [temperature-sensors.md](temperature-sensors.md) has the wiring diagram, the sensor positions and the cable routing.

## Signal levels and conversions

### Analog inputs (ADS1115)

HALMET scales each analog terminal through a 33.3 : 3.3 divider before the ADC (`kVoltageDividerScale = 33.3 / 3.3 ≈ 10.09`). The firmware sets ADS1115 gain 1 (±4.096 V at the ADC).

| Terminal voltage | ADC input | Meaning on A2 |
|---|---|---|
| 0 V | 0 V | Key off |
| 12.0 V | 1.19 V | Key on, not charging |
| 14.4 V | 1.43 V | Alternator charging |

A2 voltage is computed as `V_A2 = calibration_factor × 10.09 × V_adc`. The calibration factor defaults to 1.0 and can be changed in the web UI.

A1 runs in resistance mode: HALMET drives a constant 10 mA through the sender (`kMeasurementCurrent`) and the firmware computes

```
R_sender = 10.09 × V_adc / 0.010 A
```

so a 180 Ω sender gives 1.8 V at the terminal and 0.178 V at the ADC.

Each analog input has a **CCS** (constant current source) jumper that switches the 10 mA source onto that terminal:

| Terminal | CCS jumper | Mode |
|---|---|---|
| A1 | **Fitted** | Resistance: the 10 mA source drives the fuel sender |
| A2 | **Removed** | Voltage: plain divider, no current injected into the panel 12 V line |
| A3, A4 | Removed | Unused |

If the ADC stops answering on I2C, A1 and A2 stop updating and the serial log shows `ADS1115 channel n: no answer`. The effect on the alarms is described in [engine-state-and-alarms.md](engine-state-and-alarms.md#limitations).

With the jumper missing on A1 the sender gets no current and the tank reads empty. With a jumper fitted on A2 the source pushes 10 mA into the panel supply and the voltage reading is wrong.

### Digital inputs

| Input | Sampling | Firmware handling |
|---|---|---|
| D1 | Hardware pulse counter (PCNT), rising edges, read every 500 ms | `Frequency` transform, multiplier default 1/100 (100 pulses per revolution) |
| D2–D4 | `DigitalInputState`, polled every 100 ms | `true` = HIGH = OK; the firmware inverts it: LOW = alarm |

The default tacho multiplier is almost certainly wrong for your engine. Calibrate it as described in [configuration-and-calibration.md](configuration-and-calibration.md#tacho-multiplier).

## NMEA 2000 connection

Connect HALMET to the backbone with a standard drop cable. The firmware claims node address 71 by default (the NMEA 2000 library negotiates another one on conflict) and runs in node-only mode (no message forwarding). Its NMEA 2000 unique number comes from the board-specific part of the MAC address, so several HALMETs can share one bus.

## Power

On the boat, power HALMET from the NMEA 2000 network. USB is for flashing and bench work. WiFi startup draws the highest current: a weak USB port, hub or cable can let the supply drop at that moment, and the board then restarts every few seconds.

## Mounting

- Mount HALMET in a dry place away from the exhaust and the alternator.
- Keep the tacho lead away from high-current cables to avoid induced pulses.
- Strain-relieve every tap; engine vibration breaks unsupported solder joints.
