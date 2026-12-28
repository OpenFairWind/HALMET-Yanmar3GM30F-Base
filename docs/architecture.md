# Architecture

## System context

![System overview](figures/system-overview.svg)

HALMET sits in parallel with the original Yanmar cockpit panel. The panel keeps working as before; HALMET only listens to the same lines. It publishes:

- to a **Signal K server** over WiFi, as a WebSocket client (TLS supported);
- to the **NMEA 2000 backbone** over CAN, as a node with device function 140 (Engine), class 50 (Propulsion);
- to an optional **SSD1306 OLED** on the I2C bus, detected at boot;
- to its own **web UI** (configuration and status page) on port 80.

```mermaid
flowchart LR
  engine["Yanmar 3GM30F<br/>and cockpit panel"] -- electrical signals --> halmet["HALMET<br/>+ this firmware"]
  halmet -- "Signal K deltas<br/>(WebSocket, WiFi)" --> sk[("Signal K server")]
  halmet -- "PGN 127488, 127489,<br/>127505, 130316<br/>(CAN)" --> n2k[["NMEA 2000 network"]]
  browser["Web browser"] -- "HTTP :80<br/>config and status" --> halmet
  sk --> apps["Apps, dashboards,<br/>data logging"]
  n2k --> mfd["MFDs, gateways"]
```

## Hardware blocks

```mermaid
flowchart TB
  subgraph HALMET
    direction TB
    ESP[ESP32-WROOM<br/>dual core, 8 MB flash]
    ADS[ADS1115 ADC<br/>I2C 0x4B, gain 1]
    CAN[CAN transceiver]
    DIN[Digital input stage<br/>D1..D4]
    OLED[SSD1306 OLED<br/>I2C 0x3C, optional]
    ESP -- I2C SDA 21 / SCL 22 --> ADS
    ESP -- I2C --> OLED
    ESP -- TWAI TX 19 / RX 18 --> CAN
    DIN -- GPIO 23, 25, 27, 26 --> ESP
  end
  A1[A1 fuel sender] --> ADS
  A2[A2 panel 12 V] --> ADS
  D[D1 tacho, D2..D4 alarms] --> DIN
  TS[4 DS18B20 sensors] -- 1-Wire GPIO 4 --> ESP
  CAN --> BUS[[NMEA 2000]]
  ESP -. WiFi .-> AP((WiFi AP / router))
```

## Software layers

```mermaid
flowchart TB
  APP["Application: src/main.cpp<br/>inputs, engine state, alarm gating, outputs"]
  HELP["Board helpers: halmet_analog, halmet_digital, halmet_temperature,<br/>n2k_senders, halmet_display, counting_nmea2000"]
  SENSESP["SensESP 3.x<br/>producers/consumers, config UI, Signal K client"]
  LIBS["NMEA2000-library + NMEA2000_twai, Adafruit ADS1X15 / SSD1306,<br/>SensESP OneWire + OneWireNg,<br/>ReactESP event loop, ArduinoJson"]
  CORE["Arduino-ESP32 core"]
  IDF["ESP-IDF 5.3.2 (built from source)<br/>FreeRTOS, mbedTLS, TWAI, PCNT, WiFi"]
  APP --> HELP --> SENSESP --> LIBS --> CORE --> IDF
```

SensESP models the firmware as a graph of **producers** (sensors, transforms) connected to **consumers** (outputs). Every arrow below is a `connect_to()` call in `src/main.cpp`.

## Data flow

```mermaid
flowchart LR
  subgraph Inputs
    D1in["D1 PCNT counter<br/>500 ms"]
    A1in["ADS1115 ch0<br/>500 ms"]
    A2in["ADS1115 ch1<br/>500 ms"]
    D2in["D2 DigitalInputState<br/>100 ms"]
    D3in["D3 DigitalInputState<br/>100 ms"]
    D4in["D4 DigitalInputState<br/>100 ms"]
    OWin["4 DS18B20, 1-Wire<br/>2 s"]
  end

  D1in --> FREQ["Frequency<br/>× multiplier (1/100)"] --> REVS(["revolutions, Hz"])
  A1in --> RES["R = 10.09 · V / 10 mA"] --> CURVE["CurveInterpolator<br/>Ω → ratio"] --> LEVEL(["tank level, ratio"])
  A2in --> VOLT(["A2 volts"])

  VOLT --> HYS["Hysteresis<br/>ignition_on, charging,<br/>alternator_output"]
  REVS --> RUN["tacho_turning"]
  RAW -. "D4 HIGH: oil pressure present" .-> GATE
  D2in --> RAW["raw alarms<br/>(pin LOW = alarm)"]
  D3in --> RAW
  D4in --> RAW

  HYS --> GATE{{"Gating loop<br/>every 500 ms"}}
  RUN --> GATE
  RAW --> GATE

  GATE --> STATE(["ignition, running, charging"])
  GATE --> ALARMS(["saildrive, temperature,<br/>oil pressure, not charging"])

  REVS --> SK[(Signal K)]
  LEVEL --> SK
  VOLT --> SK
  STATE --> SK
  ALARMS --> SK

  REVS --> P488["PGN 127488<br/>every 100 ms"]
  VOLT --> P489["PGN 127489<br/>every 500 ms"]
  ALARMS --> P489
  LEVEL --> P505["PGN 127505<br/>every 2.5 s"]

  OWin --> TEMPS(["4 temperatures, K"])
  TEMPS --> SK
  TEMPS --> P130["PGN 130316<br/>every 2 s"]

  REVS --> DISP[OLED]
  LEVEL --> DISP
  ALARMS --> DISP
  TEMPS --> DISP
  VOLT --> DISP
```

## Scheduling

Everything runs on one cooperative event loop (ReactESP, through `event_loop()`) on the Arduino main task. `setup()` never returns: it calls `loop()` forever so that objects created in `setup()` stay alive.

| Period | Task | Source |
|---|---|---|
| 1 ms | `nmea2000->ParseMessages()` | `main.cpp` |
| 100 ms | Alarm pin sampling (D2 to D4) | `halmet_digital.cpp` |
| 100 ms | PGN 127488 Engine Parameters, Rapid | `n2k_senders.h` |
| 500 ms | Tacho PCNT read and frequency | `halmet_digital.cpp` |
| 500 ms | ADS1115 reads (A1, A2) | `halmet_analog.*` |
| 500 ms | Engine state and alarm gating, re-emit of all gated outputs | `main.cpp` |
| 500 ms | PGN 127489 Engine Parameters, Dynamic | `n2k_senders.h` |
| 1 s | OLED: IP address and alarm row | `main.cpp` |
| 3 s | OLED: next temperature | `main.cpp` |
| 1 s | NMEA 2000 watchdog (if enabled) | `main.cpp` |
| 2 s | Status page: largest free heap block, main loop stack | `main.cpp` |
| 2 s | DS18B20 conversion start, result read 750 ms later | `halmet_temperature.cpp` |
| 2 s | PGN 130316 Temperature, one per sensor | `n2k_senders.h` |
| 2.5 s | PGN 127505 Fluid Level | `n2k_senders.h` |

Because the loop is cooperative, a callback that waits forever stops everything, alarms and NMEA 2000 included. ADS1115 reads therefore go through `ReadADS1115Volts()`, which waits about 8 ms for a conversion and gives up after 50 ms. A failed read emits nothing. The Adafruit `readADC_SingleEnded()` has no timeout and must not be used. The DS18B20 conversion takes 750 ms, but the loop does not wait for it: a delayed event reads the result.

```mermaid
sequenceDiagram
  autonumber
  participant HW as Inputs (PCNT, ADS1115, GPIO)
  participant ST as Engine state (lambdas)
  participant G as Gating loop (500 ms)
  participant OUT as ObservableValues
  participant N2K as N2K Dynamic sender
  participant SK as Signal K output
  HW->>ST: A2 volts, revolutions, raw alarm levels
  ST->>ST: update ignition_on, charging, alternator_output, tacho_turning
  G->>G: running = ignition AND (tacho OR alternator OR oil pressure), update running_since, no_tacho_since
  G->>ST: read state
  G->>OUT: set(ignition, running, charging, alarms)
  OUT->>SK: delta (on every set)
  OUT->>N2K: RepeatExpiring.set()
  N2K-->>N2K: build PGN 127489 every 500 ms
```

## Memory budget

The ESP32 has about 300 KB of usable heap. A TLS Signal K connection needs a large *contiguous* block during the handshake. Three measures keep it available:

1. `CONFIG_MBEDTLS_DYNAMIC_BUFFER=y` allocates TLS record buffers per operation instead of holding two 16 KB buffers (only possible in the from-source `halmet_espidf` build).
2. The NMEA 2000 send buffer is reduced to 96 frames (about 2.5 KB).
3. The status page shows **Largest free block** and **Main loop min free stack**, so regressions are visible on the device.

## Source map

```mermaid
classDiagram
  class main_cpp {
    setup()
    loop()
    engine state lambdas
    gating loop
  }
  class halmet_analog {
    ReadADS1115Volts()
    ConnectTankSender()
    ADS1115VoltageInput
  }
  class halmet_digital {
    ConnectTachoSender()
    ConnectAlarmSender()
  }
  class halmet_temperature {
    ConnectTemperatureSensors()
  }
  class n2k_senders {
    N2kEngineParameterRapidSender
    N2kEngineParameterDynamicSender
    N2kFluidLevelSender
    N2kTemperatureSender
  }
  class CountingNMEA2000 {
    SendMsg()
    tx_count_
  }
  class halmet_display {
    InitializeSSD1306()
    PrintValue()
  }
  main_cpp --> halmet_analog
  main_cpp --> halmet_digital
  main_cpp --> halmet_temperature
  main_cpp --> n2k_senders
  main_cpp --> halmet_display
  n2k_senders --> CountingNMEA2000
  main_cpp --> CountingNMEA2000
```
