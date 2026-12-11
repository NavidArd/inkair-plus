// Ink Air Plus - build-time configuration.
#pragma once

#define FW_VERSION "2.5"
#define DEBUG_LOG 1                // log wakes, button events, readings and sleeps on the serial port (115200)

// --- hardware (M5Stack CoreInk + Unit CO2 on the Grove port + SPS30 and LED strip on the pin header) ---
#define PIN_POWER_HOLD 12          // keeps the CoreInk powered; low = power off (battery only)
#define PIN_POWER_BTN 27
#define PIN_RTC_INT 19               // BM8563 interrupt line, low while the RTC asks for power
#define PIN_DIAL_UP 37              // dial rocker: G37 / G38 (press) / G39, low when touched
#define PIN_DIAL_PRESS 38
#define PIN_DIAL_DOWN 39
#define POWER_OFF_SETTLE_MS 2000    // step 1: wait this long with the power hold released (serial TX low)
#define POWER_OFF_PROBE_MS  3000    // step 2: deep sleep this long with the hold released; waking up from it = external power

// Dial and buttons
#define DEBOUNCE_OPEN_MS 40         // a press counts only if the contact was open this long before it
#define DEBOUNCE_GAP_MS 160         // and at most one press per contact in this time
#define HOLD_REPEAT_START_MS 700    // hold left/right this long to start auto-repeat
#define POWER_HOLD_SLEEP_MS 900     // power button held this long in a session = go to sleep; a click only wakes
#define HOLD_REPEAT_MS 200          // auto-repeat period
#define PIN_GROVE_SDA 32           // Grove yellow
#define PIN_GROVE_SCL 33           // Grove white
#define SCD4X_ADDR 0x62

// Particle sensor (Sensirion SPS30). It sits on the CoreInk's internal I2C bus (G21 data, G22 clock), which it
// shares with the clock chip. Its SEL pin goes to ground (= I2C). Power: 5 V.
#define SPS30_ADDR 0x69
#define SPS30_I2C_HZ 100000         // the sensor's maximum
#define PM_FAN_S 16                 // the fan runs this long before the reading counts (datasheet: 8 s in dusty air,
                                    // 16 s in normal room air, 30 s in very clean air)
#define PM_AVG_SAMPLES 4            // the reading is the mean of the last few one-second values
#define PM_CLEAN_DAYS 7             // full-speed fan cleaning (10 s) once a week, as Sensirion asks for sensors
                                    // that are switched off between readings
#define PM_CLEAN_MS 10500

// Light: 7 WS2812B LEDs behind the recess, data on G26, power 5 V.
#define PIN_LED 26
#define LED_COUNT 7
#define LIGHT_FADE_MS 600           // colour changes fade over this time
#define LIGHT_NIGHT_FROM 23         // "At night: dark" switches the light off between these hours
#define LIGHT_NIGHT_TO 7
// Colour at full brightness for GOOD, FAIR, POOR (red, green, blue; 0..255) ...
#define LIGHT_RGB {{20, 255, 70}, {255, 120, 0}, {255, 25, 10}}
// ... and how much of it each of the five brightness steps uses (out of 255).
#define LIGHT_STEPS {8, 20, 45, 100, 200}

// The CoreInk sits rotated a quarter turn in the Ink Air body (dial on top, USB-C on the right).
// If the picture is upside down on your unit use 3; for a stock, upright CoreInk use 0.
#define DISPLAY_ROTATION 1
// Dial "up" (G37) points left in the Ink Air body. Set to 1 to swap left/right.
#define SWAP_DIAL 0

// --- measuring ----------------------------------------------------------------------
// The SCD40 has no single-shot mode, so each wake starts periodic mode (one sample per 5 s),
// throws away WARMUP_DISCARD samples and keeps the next one.
#define WARMUP_DISCARD 1
#define SAMPLE_TIMEOUT_MS 9000     // per sample
#define USE_LIGHT_SLEEP 1          // sleep the ESP32 while the sensor measures
// (the temperature offsets live in the settings: model.h defaults, Settings > Adjust temp. on the device)
#define SCD_ALTITUDE_M 0           // Haarlem ~ sea level; set your altitude for pressure compensation

// --- screen -------------------------------------------------------------------------
#define REFRESH_PPM 15             // redraw when CO2 moved this much ...
#define REFRESH_PM 3               // ... or PM2.5 moved this much (ug/m3), or by a fifth of its value ...
#define REFRESH_MAX_SKIP 2         // ... or after this many skipped cycles
#define SPLASH_MS 900              // the Coffee Loop mark shows this long when the power button wakes the device; 0 = no start-up frame
#define FAN_BAR_STEP_S 2           // the fan count-down on the AIR page redraws this often
#define INTERACTIVE_IDLE_MS 30000  // battery: stay awake this long after the last input
#define INTERACTIVE_IDLE_USB_MS 120000  // USB power: no need to hurry

// --- alert / power --------------------------------------------------------------------
#define ALERT_HYSTERESIS 100
#define QUIET_FROM_HOUR 22         // no beeps between these hours
#define QUIET_TO_HOUR 8
#define BATT_EMPTY_MV 3300
#define BATT_FULL_MV 4150
