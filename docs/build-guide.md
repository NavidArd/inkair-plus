# Build guide

Everything needed to build an Ink Air Plus: what to buy, what to print, and how it goes together. Wiring has its own page: [wiring.md](wiring.md). Flashing and set-up are in the [firmware README](../firmware/README.md).

- [Parts to buy](#parts-to-buy)
- [Printed parts](#printed-parts)
- [Print the test pieces first](#print-the-test-pieces-first)
- [Assembly](#assembly)
- [The light](#the-light)
- [Wall mount and desk stand](#wall-mount-and-desk-stand)
- [First start](#first-start)
- [Troubleshooting](#troubleshooting)

## Parts to buy

| Part | What to look for | Size the model assumes |
| --- | --- | --- |
| Controller and screen | **M5Stack CoreInk** | taken out of its own case |
| CO2 sensor | **M5Stack Unit CO2** (the SCD40 one), with its 20 cm Grove cable | board 43.8 × 20.6 mm |
| Particle sensor | **Sensirion SPS30** | 40.6 × 40.6 × 12.2 mm |
| Sensor cable | 5-pin JST-ZH (1.5 mm pitch) with loose wire ends | often sold together with the SPS30 |
| LEDs | WS2812B strip, 144 LEDs per metre, cut to **7 LEDs** | 10 mm wide, about 49 mm long |
| Battery | 3.7 V Li-Po with protection board, about 3000 mAh | **65 × 36 × 10 mm** maximum |
| Pin strip | plain 2 × 8 pin header, 2.54 mm | pushes into the socket on the back of the CoreInk |
| Magnets | 4 × disc, **15 × 1 mm**, self-adhesive (8 with the wall mount or the stand) | pockets are 15.3 mm wide |
| Case screws | 4 × **M3 × 12** | from the back |
| Board screws | 2 × M2 × 10 | the two screws from the CoreInk's own case |
| Tape | black or aluminium tape, a few centimetres | against stray light, see [The light](#the-light) |
| Foam | 1 mm self-adhesive foam, optional | a pad between cell and sensor, and around the air slits |

You also need a soldering iron and a multimeter. The multimeter is not optional: see the polarity warnings in [wiring.md](wiring.md).

## Printed parts

| File | Print orientation | Notes |
| --- | --- | --- |
| [`01_face.stl`](../print/01_face.stl) | front down | no supports. A smooth or satin plate gives the front its surface |
| [`02_back.stl`](../print/02_back.stl) | wall side down | no supports. The Coffee Loop mark is sunk 0.4 mm into the wall side |
| [`03_m2_sleeves.stl`](../print/03_m2_sleeves.stl) | as exported | two small sleeves for the M2 screws |
| [`optional/02_back_plain.stl`](../print/optional/02_back_plain.stl) | wall side down | the back without the mark |
| [`optional/wall_mount.stl`](../print/optional/wall_mount.stl) | wall side down | flat plate, 44 × 62 × 2.6 mm |
| [`optional/desk_stand.stl`](../print/optional/desk_stand.stl) | on its side, as exported | leans the device back 12° |

Settings to start from:

- 0.16 mm layers for face and back, 0.2 mm for the rest. 3 walls, 15 % infill.
- PETG or PLA+ for face and back: they carry the snap hooks. Plain PLA should work if you push parts in gently.
- **Face colour:** keep it light. The slope behind the slot is part of the face and reflects the light; a dark face swallows the glow. For a black front, print the first 4.5 mm (the visible plate) in black and change to white for the rest.

## Print the test pieces first

The three files in [`print/test/`](../print/test) are small slices of the real parts. They take well under an hour each and tell you whether your printer and filament give the fits this case needs.

| File | What it checks |
| --- | --- |
| `test_light_face.stl` | bottom of the face: the lit slot, the LED wall and its strip gap, the CO2 board seats and hooks, the exit for the LED lead |
| `test_top_face.stl` | top of the face: the display pocket, the two M2 posts, the USB tunnel |
| `test_top_back.stl` | top of the back: the wheel and thumb channel, the power key, the USB plug. Screws to `test_top_face` with two M3 × 12 |

The battery walls and the particle sensor's hooks are not in a test piece.

## Assembly

<p align="center">
  <img src="img/assembly-order.jpg" alt="Assembly order" width="80%">
</p>

Do the soldering first, on the bench ([wiring.md](wiring.md)), and flash the firmware before closing the case so you can see each part working.

1. **Face, front down** on a soft cloth.
2. **CoreInk.** Take it out of its own case as for Ink Air. Display into its pocket, then the two M2 screws through the board with the printed sleeves.
3. **LED strip.** Peel the backing and slide the strip, LEDs first, in from behind through the 2.4 mm gap between the LED wall and the slope. It sticks to the underside of the wall; press it on from the front through the slot. The wire end goes at the open end of the pocket.
4. **CO2 board, chip side down.** The silver sensor faces the face and sits in the space above the slot. Lower edge under the two fixed lips on the LED wall first, then press the upper edge past the snap hooks. Plug in the Grove cable.
5. **Particle sensor.** Air slits toward the side wall, plug toward the middle. Press it between its fences until the two hooks snap behind it.
6. **Pin strip** with its eight wires into the socket on the back of the CoreInk.
7. **Back.** Magnets into their four pockets, battery pressed between the three snap walls, battery lead to the CoreInk.
8. **Close** the case and fit the four M3 screws from the back.

<p align="center">
  <img src="img/face-sensor-clips.jpg" alt="How both sensors are held in the face" width="49%">
  <img src="img/back-battery-bay.jpg" alt="The battery bay in the back" width="49%">
</p>

## The light

<p align="center">
  <img src="img/face-led-lead-exit.jpg" alt="The cable end of the LED strip" width="70%">
</p>

- **The cable end.** The soldered, heat-shrunk end of the strip is thick and stiff. The LED wall stops 5 mm before the end of the strip and the end wall of the pocket is open, so the lead can leave straight on, with 8 mm clear.
- **Stray light.** Two places leak on a light-coloured print: the face glows faintly above the slot, and light escapes backward through the strip gap into the case. A strip of black or aluminium tape on the inside of the face above the slot, and one over the gap once the LEDs are in, stop both.

## Wall mount and desk stand

<p align="center">
  <img src="img/wall-mount.jpg" alt="The wall mount plate behind the device" width="70%">
</p>

- **Wall mount.** A flat plate that hides behind the device. Two countersunk 3.5 to 4 mm screws or double-sided tape. Four magnets in it meet the four in the back; fit them with opposite poles facing.
- **Desk stand.** One printed loop with four magnets in its plate. The device leans back 12° and floats 1.5 mm above the desk.
- Magnets of 1 mm are thin. On the wall they alone keep the device from sliding down; if it creeps, add a strip of thin rubber or grippy tape to the plate.

## First start

1. Flash the firmware ([firmware README](../firmware/README.md)).
2. Press the power button. A bar counts the fan's 16 seconds down; the CO2 number appears after about 10 seconds, the particle number when the bar is full.
3. Set the clock: press the wheel for Settings, then Set clock.
4. Check the particle sensor: hold the device in the outlet of an air purifier. The reading should fall to nearly zero and the light turn green.
5. Set the temperature after 20 to 30 minutes in the closed case: Settings > Adjust temp.
6. Optional: Settings > Online to send readings to a chart.

## Troubleshooting

| What you see | Likely cause |
| --- | --- |
| Particle rows show dashes, the log says "no SPS30 answers" | power or wiring: 5V OUT (not 5V IN), SEL to ground, SDA and SCL not swapped. If all is right and it once had reversed power, the sensor may be dead |
| LEDs stay dark on battery | normal: by default the light is on only on the cable (Settings > Light) |
| LEDs stay dark for half a minute after plugging in | normal: the board notices the cable at its next sleep |
| The case will not close | the CO2 board is in chip side up; it goes chip side down |
| Speckled, ghosted screen | flash 2.2 or later |
| Light is always amber | PM2.5 between 12 and 35 µg/m³ is "fair". Try the air purifier test above; if that turns it green, the reading is real |
| Temperature reads high | the sensors and LEDs warm the case; set Settings > Adjust temp. |
