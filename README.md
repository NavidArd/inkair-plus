<p align="center">
  <img src="docs/img/banner.jpg" alt="Ink Air Plus, CO2 and particles with a light that shows the verdict" width="100%">
</p>

# Ink Air Plus

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/use-personal%20%26%20non--commercial-orange" alt="Personal and non-commercial use only"></a>
  <a href="LICENSES/CC-BY-NC-SA-4.0.txt"><img src="https://img.shields.io/badge/hardware%20%26%20docs-CC%20BY--NC--SA%204.0-lightgrey" alt="Hardware and docs: CC BY-NC-SA 4.0"></a>
  <a href="firmware/LICENSE"><img src="https://img.shields.io/badge/firmware-PolyForm%20Noncommercial%201.0.0-lightgrey" alt="Firmware: PolyForm Noncommercial 1.0.0"></a>
</p>

**An air quality monitor for the wall or the desk that you print and wire yourself.** It measures CO2 and fine particles, shows both as large numbers on an e-ink screen, and lights a slot in its face green, amber or red.

Inside are an M5Stack CoreInk, an M5Stack CO2 unit, a Sensirion SPS30 particle sensor, seven LEDs and a 3000 mAh cell. Eight wires are soldered to one pin strip; everything else plugs or snaps in.

<p align="center">
  <img src="docs/img/ink-air-plus.jpg" alt="Render of Ink Air Plus with its light on" width="49%">
  <img src="docs/img/exploded.jpg" alt="Exploded view" width="49%">
</p>

| | |
| --- | --- |
| **Size** | 80 × 122 × 28 mm |
| **Measures** | CO2, temperature, humidity (Sensirion SCD40) · PM1, PM2.5, PM4, PM10 (Sensirion SPS30) |
| **Screen** | 1.54″ e-ink, 200 × 200, from the CoreInk |
| **Light** | 7 × WS2812B behind a slot in the face |
| **Power** | 3.7 V 3000 mAh Li-Po, charged over the CoreInk's USB-C |
| **Mounting** | four magnets in the back; printed wall mount and desk stand |
| **Online** | optional upload of every reading to a ThingSpeak chart over Wi-Fi |
| **Firmware** | 2.5, Arduino |
| **Status** | first unit built; the case in this repository is a later revision (see [Status](#status)) |

## How it works

<p align="center">
  <img src="docs/img/light.jpg" alt="The light is green, amber or red" width="80%">
</p>

- **One verdict from two sensors.** The verdict is the worse of the two readings. CO2 is good below 1000 ppm, fair to 1400, poor above. PM2.5 is good below 12 µg/m³, fair to 35, poor above.
- **The light shows it.** The LEDs sit out of sight above a slot in the face and shine onto a slope behind it, so you see a lit bar and no LEDs. By default the light is on only while the cable is in.
- **The screen says why.** Next to GOOD, FAIR or POOR it names the reading that causes it, and each number has a three-step level meter.
- **Off between readings.** On battery the board switches itself off between readings, as in [Ink Air](https://github.com/NavidArd/inkair). The particle sensor's fan runs for 16 seconds per reading and the sensor sleeps in between.
- **Five pages on the wheel.** Home, CO2, particles, and a 24-hour chart for each.

<p align="center">
  <img src="docs/img/screens.jpg" alt="The screens of Ink Air Plus, drawn by the firmware" width="90%">
</p>

## Build one

| Step | Where |
| --- | --- |
| 1. Buy the parts and print the files | [Build guide](docs/build-guide.md) · MakerWorld listing in preparation |
| 2. Wire it | [Wiring](docs/wiring.md) |
| 3. Flash it and set it up | [Firmware](firmware/README.md) |

| Folder | Contents |
| --- | --- |
| [`print/`](print) | STL files, already turned to their print orientation. Small test pieces in `print/test/`, stand and wall mount in `print/optional/` |
| [`cad/`](cad) | The same parts as STEP, in assembled position, for editing |
| [`firmware/`](firmware) | Arduino sketch for the CoreInk, ready-made `.bin` files, and a simulator |
| [`docs/`](docs) | Build guide, wiring, pictures |

## Ink Air and Ink Air Plus

<p align="center">
  <img src="docs/img/ink-air-and-plus.jpg" alt="Ink Air next to Ink Air Plus at the same scale" width="80%">
</p>

[Ink Air](https://github.com/NavidArd/inkair) is the small version: the same CoreInk and CO2 unit in a 66 mm square case, with no soldering. If you have built one, both modules move over to the Plus.

## Status

Ink Air Plus is a working build, made once. Read this before you print.

- **Built and running:** the first unit, in the first revision of the case. Both sensors, the light and the screens work on it. Next to an air purifier's outlet the particle reading fell and the light turned green.
- **Not yet printed in this form:** the case in `print/` is revision 3. Compared with the first print it has snap hooks for both sensors, snap walls for the battery, a deeper thumb channel at the wheel, the LED wall printed into the face, and an open exit for the LED lead. It builds as clean solids with no collisions against the modelled components, but the snap parts are unproven; it has not been printed yet. **Print the three test pieces first.**
- **Firmware:** every screen and the whole measure-and-sleep cycle run in a simulator on a PC (13 scenarios). The Online upload cannot run there; it still has to be confirmed on the device.
- **Estimates, not measurements:** battery life. The simulator, with datasheet currents, gives roughly four weeks at a 5-minute interval with the light off; it has not been measured yet.
- **Light bleed:** a white face lets some LED light through above the slot. A strip of black tape on the inside fixes it; see the [build guide](docs/build-guide.md#the-light).
- **The pictures on this page are renders** of the CAD model with the firmware's real screens on them.

## The video

Ink Air and Ink Air Plus are the second build on the **Coffee Loop** YouTube channel: DIY builds you can print and wire yourself.

<p>
  <img src="docs/img/coffee-loop.jpg" alt="Coffee Loop" width="260">
</p>

## License

Ink Air Plus is free for **personal, non-commercial use**. Build one, change it, print parts for a friend, and share your changes with credit to this project. **Selling it is not allowed**: no units, kits, printed parts or firmware, modified or not, and no use in a commercial product or service.

| Part | License |
| --- | --- |
| Firmware ([`firmware/`](firmware)) | [PolyForm Noncommercial 1.0.0](firmware/LICENSE) |
| CAD, print files, docs and images | [CC BY-NC-SA 4.0](LICENSES/CC-BY-NC-SA-4.0.txt) |

The names **Ink Air**, **Ink Air Plus** and **Coffee Loop** and the Coffee Loop mark are not covered by either license. Call your build "based on Ink Air Plus", but do not name or brand your own product or listing "Ink Air Plus". [`LICENSE`](LICENSE) has the details and [`REUSE.toml`](REUSE.toml) maps every file to its license. The screen fonts are Barlow, under the SIL Open Font License.

Want to sell something based on Ink Air Plus? [Get in touch](https://github.com/NavidArd) first. Want to contribute? See [CONTRIBUTING.md](CONTRIBUTING.md).

© 2026 Navid
