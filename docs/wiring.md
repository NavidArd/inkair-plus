# Wiring

<p align="center">
  <img src="img/wiring.jpg" alt="Wiring diagram: eight wires to one pin strip" width="90%">
</p>

Two cables plug in as they are: the Grove cable to the CO2 unit and the battery. Eight wire ends are soldered to one pin strip that pushes into the socket on the back of the CoreInk: five from the particle sensor and three from the LED strip.

## The pin strip

A plain 2 × 8 pin header goes into the M-Bus socket on the back of the CoreInk. Seen in pairs, counting from the end marked BAT and GND:

| Pair | Pin | Pin |
| --- | --- | --- |
| 1 | BAT | **GND** |
| 2 | **5V OUT** | 5V IN |
| 3 | 3V3 | RST |
| 4 | G14 | G13 |
| 5 | **G22** | **G21** |
| 6 | G36 | G18 |
| 7 | **G26** | G34 |
| 8 | G25 | G23 |

Only the five pins in bold are used. Check the labels printed on your own board before soldering; do not rely on this table alone.

**Use 5V OUT, not 5V IN.** Only 5V OUT has power when the device runs on its battery.

There is just under 10 mm of room behind the strip. Solder the wires to its short side and bend them flat.

## Particle sensor (SPS30)

The SPS30 has a 5-pin JST-ZH socket (1.5 mm pitch). Sensirion's datasheet shows which end is pin 1.

| SPS30 pin | Goes to |
| --- | --- |
| 1 · VDD | 5V OUT |
| 2 · SDA | G21 |
| 3 · SCL | G22 |
| 4 · SEL | GND (this selects I2C) |
| 5 · GND | GND |

**Go by pin position, not by wire colour.** Ready-made JST-ZH cables come with their colours in different orders, and a cable can be reversed end to end. Check with a multimeter that pin 1 gets +5 V and pin 5 is ground before the sensor is plugged in. A sensor that is powered the wrong way round can be destroyed. The first one in this project was.

G21 and G22 are the CoreInk's internal I2C bus. The SPS30 shares it with the clock chip.

## LED strip

Seven WS2812B LEDs cut from a 144-per-metre strip (10 mm wide, about 49 mm long).

| Strip pad | Goes to |
| --- | --- |
| 5 V | 5V OUT |
| GND | GND |
| DIN | G26 |

- Solder to the input end of the strip: the arrows printed on it point away from your wires.
- The data line works at the ESP32's 3.3 V without a level shifter on the first unit.
- If your strip came with a second pair of power wires, they duplicate 5 V and GND; cut them off or insulate the ends.
- Three wires share the one GND pin: the sensor's SEL and GND, and the strip's GND.

## CO2 unit

The stock 20 cm Grove cable, uncut, from the CoreInk's Grove port to the CO2 unit: 5 V, ground, G32 (data) and G33 (clock).

## Battery

A single 3.7 V Li-Po cell with a protection board replaces the CoreInk's small cell on the same socket.

- The plug on most cells does not match the CoreInk's socket. The simplest route is to cut the lead off the CoreInk's original cell, leaving a few centimetres on the plug, and splice it to the new cell's wires.
- **Match the polarity of the original cell and check it with a multimeter before plugging in.** Red and black are not a guarantee on these plugs.
- Cut and splice one wire at a time so the two never touch.
