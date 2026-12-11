# Ink Air Plus firmware 2.5

For an **M5Stack CoreInk** with a **Unit CO2 (SCD40)**, a **Sensirion SPS30** and a strip of seven **WS2812B** LEDs. Wiring is in [docs/wiring.md](../docs/wiring.md).

Compiled with the ESP32 Arduino board package 2.0.17, M5Unified 0.3.0, Sensirion I2C SCD4x and Adafruit NeoPixel. It uses 1.22 MB, 93 % of the program space of the default partition scheme.

Without a particle sensor or LED strip connected it behaves like the plain Ink Air with the new pages; the particle rows show dashes. So it can be flashed before the parts arrive.

## Flash

### The quick way: a ready-made file

[`bin/`](bin) has two files. Flash one of them with [esptool](https://github.com/espressif/esptool) or any ESP32 flashing tool:

| File | Flash at | Use it when |
| --- | --- | --- |
| `inkair-plus-2.5-full-0x0.bin` | `0x0` | first install. Erases settings, stored readings and Wi-Fi details |
| `inkair-plus-2.5-app-0x10000.bin` | `0x10000` | updating. Keeps all of those |

    esptool --chip esp32 --port COM5 write_flash 0x10000 inkair-plus-2.5-app-0x10000.bin

### Arduino IDE

1. Preferences > Additional boards manager URLs:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. Boards Manager: **esp32 by Espressif Systems 2.0.17**. Board **M5Stack-CoreInk**, partition scheme Default.
3. Library Manager: **M5Unified** (brings M5GFX), **Sensirion I2C SCD4x** (brings Sensirion Core) and **Adafruit NeoPixel**.
4. Open [`inkair_plus/inkair_plus.ino`](inkair_plus/inkair_plus.ino), Upload. Keep Tools > "Erase All Flash Before Sketch Upload" disabled if you want to keep your settings.

`platformio.ini` is provided; the releases here were built with the Arduino tools, not with PlatformIO.

Do not hold the wheel in while the device starts: that is the factory reset.

## Using it

| Control | Does |
| --- | --- |
| Power button | click: wake up. Hold about a second: go to sleep |
| Wheel left / right | next / previous page. In Settings: move; hold to repeat |
| Wheel press | on a page: Settings. In Settings: change or open the selected line |
| Wheel held in while pressing power | factory reset (settings and history) |

It goes to sleep by itself after 30 seconds without input, 2 minutes on the cable.

**Pages:** Home, CO2, Particles, CO2 over 24 hours, Particles over 24 hours. The page you leave is the page the device keeps showing.

**Home** shows the verdict on top (GOOD as a plain word, FAIR boxed, POOR as a black bar, with the reading that causes it), then CO2 and PM2.5 as large numbers with a three-step level meter each, then temperature, humidity, time and battery.

**The verdict** is the worse of the two readings. CO2: good below 1000 ppm, fair to 1400, poor above. PM2.5: good below 12 µg/m³, fair to 35, poor above (`pmLevel()` and `airLevel()` in `ui.cpp`).

**Settings:** Back, Measure every, Light, Alert above, Beeper, Units, Adjust temp., Calibrate CO2, Clean fan now, Set clock, Online, About.

Two limits that firmware cannot change:

- On battery the board is switched off between readings, so the power button has to be held for a fraction of a second until the ESP32 has started. A very short tap may not wake it.
- On the cable there is a window of about 3 seconds after each reading in which a click is not seen.

## Particle sensor

At every reading the SPS30's fan runs for 16 seconds and the last four one-second values are averaged. It runs at the same time as the CO2 sensor, so a reading takes about 17 seconds. Between readings the sensor is put to sleep.

Once a week the firmware runs the fan at full speed for 10 seconds (Sensirion's fan cleaning), never between 22:00 and 08:00. Settings > Clean fan now does it by hand. The SPS30 is calibrated at the factory; there is nothing to calibrate.

## Light

The slot shows the verdict: green, amber, red. Settings > Light sets the mode (off, on cable, always), the brightness (5 steps) and whether it is dark from 23:00 to 07:00.

- **on cable** (default): the board cannot tell that the cable is in until it has tried to switch itself off once. So after plugging in, the light comes on at the first sleep, about half a minute later. Pull the cable and it goes dark at once.
- **always**: on battery the board has to stay switched on to keep the LEDs powered. Expect one day to a few days per charge, depending on brightness.

## Online

Settings > Online sends every scheduled reading to a [ThingSpeak](https://thingspeak.com) channel over Wi-Fi, which gives you a chart page you can open anywhere. Wi-Fi is on only for the seconds of an upload. Off by default.

Set-up, once:

1. Make a free ThingSpeak account and a new channel. Tick fields 1 to 8 and name them: 1 CO2 ppm, 2 Temperature C, 3 Humidity %, 4 PM1, 5 PM2.5, 6 PM4, 7 PM10, 8 Battery V.
2. Copy the channel's Write API Key (channel > API Keys).
3. On the device: Settings > Online > Set up Wi-Fi. The screen shows a Wi-Fi name and a password.
4. Join that Wi-Fi with your phone and open `192.168.4.1`. Pick your home Wi-Fi (2.4 GHz), enter its password and the key.
5. The device tests the connection and sends one reading. If that works, Upload switches itself on.

Notes:

- "Send a test" sends the reading on screen right now. "Last upload" shows how the last one went: sent, Wi-Fi not found, server not reached, or key refused.
- Uploads happen on the scheduled readings (Measure every), not on the readings you take by waking the device.
- On battery below 3.5 V the radio stays off.
- The Wi-Fi password and the key are stored in the device's flash only. They are not in this code and are never printed on the serial port.
- The connection is encrypted, but the server's certificate is not checked.

## Temperature

The SCD40 warms itself while it measures, and the particle sensor's fan and the LEDs change how warm it sits. Once everything is in the case, leave the device alone for 20 to 30 minutes next to a thermometer you trust, then turn the wheel in Settings > Adjust temp. until the big number matches, and press.

The SCD40's automatic self-calibration is switched off because it needs continuous power. Use Settings > Calibrate CO2 outdoors now and then; the reference is 425 ppm.

## How it saves power

- On battery the CoreInk's clock chip switches the board on for each reading; in between it is fully off and the e-ink keeps its picture.
- The screen is redrawn only when a value has moved (CO2 by 15 ppm, PM2.5 by 3 µg/m³, a change of verdict) or on every third reading. On the cable every reading is drawn.
- With the light off or "on cable", the simulator, with datasheet currents, gives about four weeks from 3000 mAh at a 5-minute interval. That is an estimate on paper, not a measurement; real cells and the boost converter will give less.

## Things you may want to change (`inkair_plus/config.h`)

| Constant | Why |
| --- | --- |
| `LIGHT_RGB` | the three colours at full brightness |
| `LIGHT_STEPS` | how bright each of the five steps is (0..255) |
| `LIGHT_NIGHT_FROM`, `LIGHT_NIGHT_TO` | the dark hours |
| `LIGHT_FADE_MS` | how long a colour change fades |
| `PM_FAN_S` | fan time before a particle reading. 16 s suits normal room air; 30 s is more exact in very clean air |
| `PM_CLEAN_DAYS` | days between fan cleanings |
| `REFRESH_PPM`, `REFRESH_PM`, `REFRESH_MAX_SKIP` | how eagerly the screen redraws on battery |
| `LED_COUNT`, `PIN_LED` | strip length and data pin |
| `SPLASH_MS` | how long the start-up frame shows; 0 = none |
| `DISPLAY_ROTATION`, `SWAP_DIAL` | screen and wheel direction |

## Serial log

115200 baud (`DEBUG_LOG 1` in `config.h`). Every boot, button event, screen change, reading, upload and sleep is one line:

    [    824] particles: SPS30 found, sensor firmware 2.2
    [  15397] reading #2: 719 ppm, 21.4 C, 46 %RH, PM1 4  PM2.5 5  PM4 6  PM10 7 ug/m3
    [    840] light: on (R 4 G 45 B 12)
    [    290] particles: no SPS30 answers on G21/G22

"no SPS30 answers" on every reading means power or wiring: 5V OUT, SEL to ground, SDA and SCL not swapped.

## Simulator

`tools/sim/run_all.sh` builds `main.cpp` unchanged against a fake CoreInk and runs every file in `tools/sim/scenarios`: on battery, on the cable, the wheel through every page and setting, no particle sensor, eight days untouched, a night on the cable, the power button, faults. Each run writes the serial log and every screen frame (`fNNNN.pbm`) to the output folder. The fake SPS30 speaks the real I2C protocol with checksums, so the driver in `sps30.h` is exercised as written. The radio is not simulated. Needs g++ on Linux (WSL on Windows works).

`tools/gen_fonts.py` rebuilds `inkair_plus/fonts.cpp` from the Barlow fonts in `assets/`.

## Files

    inkair_plus/main.cpp     life cycle: wake, measure, store, light, draw, upload, sleep; interactive session
    inkair_plus/online.h     Wi-Fi set-up page and the upload
    inkair_plus/sps30.h      SPS30 driver (no hardware calls of its own)
    inkair_plus/ui.cpp       every screen, drawn on a 1-bit canvas
    inkair_plus/canvas.h, fonts.cpp, model.h, config.h
    tools/sim                the simulator

## Version history

- **2.5** About shows the real version number; two hints on the Online screen no longer run off the screen.
- **2.4** New home page: verdict, two large numbers with level meters, small footer.
- **2.3** Online: Wi-Fi set-up from a phone and upload to ThingSpeak.
- **2.2** No more speckled pages after waking; on the cable every reading is drawn.
- **2.1** Power button: a click only wakes, a hold puts it to sleep; faster answer on waking.
- **2.0** Particle sensor, five pages, the light, start-up frame.
