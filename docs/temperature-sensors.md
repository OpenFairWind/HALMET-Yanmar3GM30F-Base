# Temperature sensors

The firmware reads four DS18B20 digital temperature sensors, such as the [Hat Labs DS18B20 with 3 m cable](https://shop.hatlabs.fi/products/ds18b20-cable-3m). All four share the HALMET 1-Wire header. Each sensor is optional: one that is not fitted publishes nothing.

| # | Sensor | Measures | Signal K path | NMEA 2000 (PGN 130316) |
|---|---|---|---|---|
| 1 | Seawater Inlet | Raw water entering the engine | `propulsion.main.seawaterInletTemperature` | Instance 0, source 0 (sea) |
| 2 | Exhaust Outlet | Seawater and exhaust gas after the mixing elbow | `propulsion.main.exhaustTemperature` | Instance 1, source 14 (exhaust gas) |
| 3 | Engine Room | Air in the engine compartment | `environment.inside.engineRoom.temperature` | Instance 2, source 3 (engine room) |
| 4 | Alternator | Alternator case | `electrical.alternators.main.temperature` | Instance 3, source 129 (user defined) |

> **Safety.** These are measurements, not alarms: the firmware raises no alarm on any of them. The coolant over-temperature alarm still comes from the engine switch on D3, and the original panel stays the primary alarm indicator.

## What you need

| Item | Notes |
|---|---|
| 4 × DS18B20 with cable | Waterproof probe, three wires. Check the temperature rating of the *cable* as well as the probe before using it on the alternator |
| 3-pin 2.54 mm header or connector | HALMET ships without the 1-Wire header fitted |
| Junction box with three terminal rails, or splices | One rail each for data, 3.3 V and ground |
| Bus cable, twisted pair | Between HALMET and the junction box, for example Cat 5 or better |
| Hose clamps or cable ties, self-amalgamating tape, foam insulation | To fix the probes to hoses |
| Cable clips, sleeving, grommets | To fix and protect the cables |

No pull-up resistor is needed: HALMET has 2.2 kΩ on the board, between DQ and 3.3 V.

## Connect the sensors

![Wiring of the four sensors to the 1-Wire header](figures/temperature-wiring.svg)

| HALMET header | Sensor wire (Hat Labs cable) | Function |
|---|---|---|
| DQ | Yellow | Data (GPIO 4) |
| 3V3 | Red | 3.3 V supply |
| GND | Black | Ground |

The header is labelled `1-Wire` on the board, with `DQ`, `3V3` and `GND` printed next to the pins. Go by the printed labels. Other DS18B20 cables may use other colours: check the documentation of yours.

1. Turn off the engine and the battery isolator. Unplug HALMET from NMEA 2000 and USB.
2. Solder the 3-pin header to the 1-Wire position on HALMET. Check that it does not touch the enclosure panel or its connectors.
3. Mount the junction box in a dry place within 3 m of cable from every sensor.
4. Run the bus cable from HALMET to the junction box. Twist the data wire with a ground wire: in a Cat 5 cable, use one pair for DQ and GND, and a wire from another pair for 3V3.
5. Connect the sensors in parallel: all yellow wires to DQ, all red to 3V3, all black to GND. The order of the sensors does not matter, because each has its own address.
6. Before applying power, check with a multimeter that 3V3 is not shorted to GND or to DQ. Expect about 2.2 kΩ between 3V3 and DQ.
7. Seal the junction box and strain-relieve every cable.

> **Do not connect the 1-Wire GND to engine ground or battery negative.** The 1-Wire header is on the non-isolated side of HALMET. A second ground connection there defeats the isolation of the NMEA 2000 network. Never connect 3V3 to 5 V or 12 V.

## Place the probes

![Sensor positions and cable routes](figures/temperature-placement.svg)

Fix probes to the *outside* of hoses. Do not cut a hose or drill a fitting for them: a leak below the waterline can sink the boat.

| # | Sensor | Where | How |
|---|---|---|---|
| 1 | Seawater Inlet | Raw water hose, between the strainer and the raw water pump, as far from the engine as the cable allows | Lay the probe along the hose, tape it, cover it with foam and add a clamp or tie that does not deform the hose |
| 2 | Exhaust Outlet | Wet exhaust hose, just *after* the mixing elbow where the water is already injected | As above. Never on the manifold, the elbow or any dry exhaust part: they exceed the 125 °C limit of the DS18B20 |
| 3 | Engine Room | Free air, at mid height | Hang the probe from a clip. Keep it away from the engine block, the exhaust and the direct flow of an air intake |
| 4 | Alternator | Flat part of the alternator case | Clamp it under a bracket or use high-temperature tape. Keep it clear of the belt, the pulley, the fan openings and the B+ terminal |

A probe on a hose reads the hose surface, so it lags behind the water and reads slightly towards the engine room temperature. Foam over the probe reduces both effects.

## Route the cables

1. Plan the route with the engine cold, and check it again with the engine running: the engine moves on its mounts.
2. Run the bus cable along the hull or a bulkhead, not along the engine.
3. Keep each sensor cable to 3 m or less. If a sensor is further away, extend the *bus* cable and move the junction box; do not extend the sensor cable.
4. Leave a slack loop where a cable passes from the hull to the engine, so vibration does not pull on it.
5. Fix the cables about every 30 cm. Use sleeving where they could chafe, and grommets through bulkheads.
6. Stay away from the exhaust manifold, the mixing elbow, belts and pulleys.
7. Keep the cables apart from the alternator B+, starter and battery cables. Where they must cross, cross at a right angle.
8. Stay above the bilge water. Let the cable dip just before it enters the junction box and the HALMET enclosure, so that water drips off instead of running in.
9. Coil the spare length loosely in a dry place, or shorten the cable. Do not coil it around power cables.
10. Label both ends of each cable with the sensor name.

## Assign each sensor to its name

The DS18B20s are told apart by a factory address, not by their position. A name without an address takes the next free sensor found at boot, in the order of the table at the top, and stores it. To get the right assignment, connect them one at a time on the first start:

1. Install the firmware with no sensor connected.
2. With the power off, connect **Seawater Inlet** only. Power up, wait a minute, power off.
3. Add **Exhaust Outlet**. Power up, wait a minute, power off.
4. Do the same with **Engine Room**, then **Alternator**.
5. Power up and warm each probe in your hand in turn. The matching Signal K path must rise.

If all four were connected at once, the assignment is arbitrary. Do step 5 to find out which is which, then exchange the addresses in the web UI:

1. Open each **… Temperature Sensor** item and note its **OneWire address**.
2. Enter the right address in each item and save all of them.
3. Restart the device, then repeat the warming check.

### Replace a sensor

1. Power off and exchange the probe.
2. Power up. In the web UI, set the address of that sensor to `00:00:00:00:00:00:00:00` and save.
3. Restart. The new probe takes the free name, and its address is stored.

The bus is scanned only at boot: restart HALMET after connecting a sensor.

## Behaviour

- An OLED, if fitted, shows the connected sensors in turn on row 5, each for 3 s, in °C.
- Each sensor is read every 2 s, at 12-bit resolution (0.0625 °C steps).
- If a sensor stops answering, its value is no longer sent to Signal K, which keeps showing the last one: check the timestamp. On NMEA 2000 the temperature becomes "not available" after 10 s. Reading resumes on its own when the sensor answers again.
- A sensor with a stored address that is missing at boot stays off until the next restart. The others keep their names.
- **Seawater Inlet is sent as sea temperature** on NMEA 2000. It is only representative while the engine runs and water flows; with the engine stopped it drifts to the engine room temperature. If another device already measures sea temperature, select that one on the chart plotter, or change the source type in **Seawater Inlet Temperature NMEA 2000**.
- NMEA 2000 has no source type for an alternator. Many chart plotters do not show user-defined source 129; Signal K does show the value.

Checks and troubleshooting are in [testing-and-validation.md](testing-and-validation.md#temperature-sensors).

## References

- [HALMET hardware documentation](https://docs.hatlabs.fi/halmet/hardware/): 1-Wire header and GPIO 4.
- [HALMET hardware design files](https://github.com/hatlabs/HALMET-hardware): header pin order and the 2.2 kΩ pull-up (board v1.0.1).
- [Hat Labs 1-Wire tutorial](https://github.com/hatlabs/sh-esp32/blob/main/docs/en/tutorials/onewire-temperature/index.md): wire colours, cable lengths and mounting.
