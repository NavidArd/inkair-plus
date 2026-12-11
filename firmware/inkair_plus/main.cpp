// Ink Air Plus - CO2 and particle monitor with a status light, for M5Stack CoreInk + Unit CO2 (SCD40)
// + Sensirion SPS30 + 7 WS2812B LEDs.  Firmware 2.0
//
// On battery the CoreInk is completely powered off between readings. Its RTC (BM8563) switches the power
// back on, the firmware measures CO2 and particles, redraws the e-ink screen if the air changed, stores
// the reading and cuts its own power again. The power button starts an interactive session (dial: five
// pages, press for settings).
//
// One reading takes about 17 s: the SCD40 needs two samples (10 s), the particle sensor's fan runs for
// 16 s and the last four one-second values are averaged. Both run at the same time.
//
// The light shows the verdict of the AIR page (green, amber, red). By default it is lit only on the cable.
// "Always" keeps the board switched on on battery so the LEDs stay lit, which empties the cell in days.
//
// To switch off, the firmware arms the RTC, closes the serial port and parks its TX pin low, releases
// the power hold (GPIO12) and light-sleeps for 2 s. If the board is still running after that it goes
// into a 3 s deep sleep with the hold released: every pin floats there, so nothing can keep the power
// switch closed. Only external power survives that; the chip then restarts, knows it is on USB and
// sleeps lightly until the next reading, where the dial or the power button wakes it instantly.
// (Some CoreInk boards do not switch off while the serial TX pin is high; see sleepFor().)
//
// Every wake, button event, reading and sleep is logged on the serial port (115200 baud).
#include <Adafruit_NeoPixel.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <SensirionI2cScd4x.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <soc/gpio_struct.h>

#include "canvas.h"
#include "config.h"
#include "model.h"
#include "sps30.h"

#if DEBUG_LOG
#define LOG(fmt, ...) do { Serial.printf("[%7lu] " fmt "\n", (unsigned long)millis(), ##__VA_ARGS__); Serial.flush(); } while (0)
#else
#define LOG(...) do {} while (0)
#endif

#include "online.h"
static OnlineCfg ocfg;                 // Wi-Fi name, password and ThingSpeak key; kept in flash, never logged
#define ONLINE_MIN_MV 3500             // on battery, below this the radio stays off: its current peaks could brown the board out

struct Persist {                 // everything that must survive a power-off, besides history
  uint32_t magic = 0x494E4B33;   // "INK3"
  Sample last;
  uint32_t last_bin = 0;         // absolute 5-minute bin of the newest history entry
  uint32_t cycles = 0;
  uint32_t fan_s = 0;            // particle sensor: seconds its fan has run
  uint32_t clean_bin = 0;        // 5-minute bin of its last fan cleaning
  uint16_t shown_co2 = 0;        // what the picture on the glass shows
  uint16_t shown_pm25 = 0;
  uint8_t shown_pm_valid = 0;
  uint8_t shown_level = 0;
  uint8_t shown_screen = 0xFF;
  uint8_t shown_usb = 0;         // the picture on the glass carries the USB bolt
  uint8_t skipped = 0;
  uint8_t alert_latched = 0;
  uint8_t scd_configured = 0;
  uint8_t home = 0;              // the page the device keeps showing: the one you left it on
  uint8_t pm_seen = 0;           // a particle sensor has answered at least once
};

// Layouts written by firmware 1.x, read once to take the settings over.
struct SettingsV3 {
  uint16_t interval_s; uint16_t alert_ppm; uint8_t sound; uint8_t fahrenheit; int8_t temp_trim_c10;
  uint16_t frc_target; uint8_t night_saver; uint8_t temp_off_c10; uint8_t version;
};
struct PersistV2 {
  uint32_t magic;                // "INK2"
  struct { uint16_t co2; int16_t temp_c10; uint8_t rh; } last;
  uint32_t last_bin; uint32_t cycles; uint16_t shown_co2;
  uint8_t skipped, alert_latched, shown_screen, scd_configured, shown_usb;
};

static_assert(sizeof(SettingsV3) == 14 && sizeof(PersistV2) == 28, "these must match what firmware 1.x stored");
static_assert(sizeof(Settings) != sizeof(SettingsV3) && sizeof(Persist) != sizeof(PersistV2), "old and new are told apart by size");

enum Mode : uint8_t { MODE_CYCLE, MODE_SESSION };

static const Screen PAGE_SCREENS[PAGES] = {SCR_AIR, SCR_NOW, SCR_PM, SCR_TREND, SCR_TREND_PM};

static Canvas canvas;
static View view;
static Persist st;
static Preferences prefs;
static SensirionI2cScd4x scd;
static Adafruit_NeoPixel strip(LED_COUNT, PIN_LED, NEO_GRB + NEO_KHZ800);
static bool usb_power = false;   // the board survived a power-off attempt: it runs from USB
static bool sensor_ok = false;
static bool sensor_running = false;
static bool wire_started = false;
static uint8_t applied_off_c10 = 0;   // temperature offset the sensor is using now (0.1 C)
#define DYING_MAGIC 0x0FF0D1E5u
RTC_NOINIT_ATTR static uint32_t dying;  // set while the power hold is released; survives a reset, not a power loss
#define PROBE_MAGIC 0x50524F42u
RTC_NOINIT_ATTR static uint32_t probe_magic;    // set before the deep-sleep power-off probe; waking up from it = external power
RTC_NOINIT_ATTR static uint32_t probe_left_ms;  // how much of the sleep was left when the probe started
#define LED_MAGIC 0x4C454431u
RTC_NOINIT_ATTR static uint32_t led_magic;      // led_rgb is what the LEDs show right now. The LEDs keep their colour
RTC_NOINIT_ATTR static uint32_t led_rgb;        // through the restart after the probe, and so do these two.
static bool splash_pending = false;             // woken by the power button from off: show the start-up frame once
static uint32_t resume_ms = 0;                  // back from the probe on USB power: finish this much sleep first
static uint8_t frames_since_full = 0;
static bool need_full = true;          // the panel was powered down (or we just booted): the next frame must be a full refresh
static Mode mode = MODE_SESSION;
static uint32_t work_start_ms = 0;

// ---------------------------------------------------------------- input --------------
// The dial contacts are latched by interrupts, so a short flick is never lost while the
// e-ink panel refreshes or the sensor is being read.
static const uint8_t PIN_L = SWAP_DIAL ? PIN_DIAL_DOWN : PIN_DIAL_UP;
static const uint8_t PIN_R = SWAP_DIAL ? PIN_DIAL_UP : PIN_DIAL_DOWN;
static const uint8_t in_pins[4] = {PIN_L, PIN_R, PIN_DIAL_PRESS, PIN_POWER_BTN};
static const char* const in_names[4] = {"dial LEFT", "dial RIGHT", "dial PRESS", "POWER"};
static volatile uint8_t in_count[4] = {0, 0, 0, 0};
static volatile uint32_t in_open[4] = {0, 0, 0, 0};   // last time the contact was seen open
static volatile uint32_t in_hit[4] = {0, 0, 0, 0};    // last counted press
static uint32_t hold_since[2] = {0, 0}, repeat_at = 0;
static bool inputs_attached = false;

static inline bool IRAM_ATTR pinLow(uint8_t pin) {
  return !(((pin < 32) ? (GPIO.in >> pin) : (GPIO.in1.data >> (pin - 32))) & 1);
}
// Runs on every edge. A press counts once, and only if the contact had been open for a while:
// that rejects the bounce when the contact closes, the bounce when it opens again (the cause of
// double clicks) and the ~80 ns glitch the ESP32 puts on G39 when the ADC starts.
static void IRAM_ATTR onInput(void* arg) {
  int i = (int)(intptr_t)arg;
  uint32_t now = millis();
  if (!pinLow(in_pins[i])) { in_open[i] = now; return; }
  if (now - in_open[i] < DEBOUNCE_OPEN_MS || now - in_hit[i] < DEBOUNCE_GAP_MS) return;
  if (i < 2 && now - in_hit[1 - i] < DEBOUNCE_GAP_MS) return;   // the wheel springing back onto the other contact
  in_hit[i] = now;
  in_count[i] = in_count[i] + 1;
}
static void inputsAttach() {
  if (inputs_attached) return;
  for (int i = 0; i < 4; ++i) {
    pinMode(in_pins[i], INPUT);
    attachInterruptArg(digitalPinToInterrupt(in_pins[i]), onInput, (void*)(intptr_t)i, CHANGE);
  }
  inputs_attached = true;
}
static void inputsDetach() {
  if (!inputs_attached) return;
  for (int i = 0; i < 4; ++i) detachInterrupt(digitalPinToInterrupt(in_pins[i]));
  inputs_attached = false;
}
static void inputsClear() {
  noInterrupts();
  for (int i = 0; i < 4; ++i) in_count[i] = 0;
  interrupts();
  hold_since[0] = hold_since[1] = 0;
}
static uint8_t take(int i) {
  noInterrupts();
  uint8_t n = in_count[i];
  in_count[i] = 0;
  interrupts();
  if (n) LOG("input: %s (G%u) x%u", in_names[i], in_pins[i], n);
  return n;
}
static bool inputsPending() { return in_count[0] || in_count[1] || in_count[2] || in_count[3]; }
struct Input { int step = 0; bool press = false; bool power = false; bool any() const { return step || press || power; } };

static Input readInput() {
  Input in;
  in.step = (int)take(1) - (int)take(0);
  in.press = take(2) > 0;
  in.power = take(3) > 0;
  uint32_t now = millis();
  for (int k = 0; k < 2; ++k) {                       // hold left/right = auto-repeat
    if (digitalRead(in_pins[k]) == LOW) {
      if (!hold_since[k]) hold_since[k] = now;
      else if (now - hold_since[k] > HOLD_REPEAT_START_MS && now - repeat_at > HOLD_REPEAT_MS) { repeat_at = now; in.step += k ? 1 : -1; }
    } else hold_since[k] = 0;
  }
  return in;
}
static void logPins(const char* when) {
  LOG("%s: pins (0 = pressed)  left G%u=%d  right G%u=%d  press G%u=%d  power G%u=%d", when,
      PIN_L, digitalRead(PIN_L), PIN_R, digitalRead(PIN_R), PIN_DIAL_PRESS, digitalRead(PIN_DIAL_PRESS), PIN_POWER_BTN, digitalRead(PIN_POWER_BTN));
}

// ---------------------------------------------------------------- storage ------------
// CO2 history: one 2-byte key per 5-minute bin (h000..h287), as in 1.x. Particle history: 24 one-hour
// blobs of 12 bins (p00..p23); the flash area for settings has no room for another 288 keys.
static const int PM_CHUNK = 12;
static uint32_t pm_dirty = 0;                   // one bit per one-hour blob that changed

static void saveSettings() { prefs.putBytes("cfg", &view.cfg, sizeof(Settings)); }
static void savePersist() { prefs.putBytes("st", &st, sizeof(Persist)); }

static void loadAll() {
  prefs.begin("inkair", false);
  Settings cfg;
  size_t n = prefs.getBytesLength("cfg");
  if (n == sizeof(Settings)) {
    prefs.getBytes("cfg", &cfg, sizeof(cfg));
  } else if (n == sizeof(SettingsV3)) {          // first start after the update from 1.x
    SettingsV3 o;
    prefs.getBytes("cfg", &o, sizeof(o));
    cfg.interval_s = o.interval_s; cfg.alert_ppm = o.alert_ppm; cfg.sound = o.sound; cfg.fahrenheit = o.fahrenheit;
    cfg.temp_trim_c10 = o.temp_trim_c10; cfg.frc_target = o.frc_target; cfg.night_saver = o.night_saver;
    cfg.temp_off_c10 = o.temp_off_c10;
    prefs.putBytes("cfg", &cfg, sizeof(cfg));
    LOG("settings: taken over from firmware 1.x");
  }
  view.cfg = cfg;
  n = prefs.getBytesLength("st");
  if (n == sizeof(Persist)) {
    Persist p;
    prefs.getBytes("st", &p, sizeof(p));
    if (p.magic == Persist().magic) st = p;
  } else if (n == sizeof(PersistV2)) {
    PersistV2 o;
    prefs.getBytes("st", &o, sizeof(o));
    if (o.magic == 0x494E4B32) {
      st.last.co2 = o.last.co2; st.last.temp_c10 = o.last.temp_c10; st.last.rh = o.last.rh;
      st.last_bin = o.last_bin; st.cycles = o.cycles; st.scd_configured = o.scd_configured;
      savePersist();
    }
  }
  if (st.home >= PAGES) st.home = 0;
  char key[8];
  for (int i = 0; i < HIST_BINS; ++i) {
    snprintf(key, sizeof(key), "h%03d", i);
    view.hist[i] = prefs.getUShort(key, 0);
  }
  for (int c = 0; c < HIST_BINS / PM_CHUNK; ++c) {
    snprintf(key, sizeof(key), "p%02d", c);
    if (prefs.getBytesLength(key) == PM_CHUNK * sizeof(uint16_t)) prefs.getBytes(key, &view.hist_pm[c * PM_CHUNK], PM_CHUNK * sizeof(uint16_t));
  }
  view.hist_head = st.last_bin % HIST_BINS;
  view.now = st.last;
  view.cycles = st.cycles;
  view.fan_hours = (uint16_t)(st.fan_s / 3600);
  view.pm_fan_total = PM_FAN_S;
  prefs.getString("o_ssid", ocfg.ssid, sizeof(ocfg.ssid));
  prefs.getString("o_pass", ocfg.pass, sizeof(ocfg.pass));
  prefs.getString("o_key", ocfg.key, sizeof(ocfg.key));
  view.online_ready = onlineReady(ocfg);
  view.online_on = view.online_ready && prefs.getUChar("o_on", 0) != 0;
  view.online_last = prefs.getUChar("o_res", 0);
  snprintf(view.online_ssid, sizeof(view.online_ssid), "%s", ocfg.ssid);
}
static void saveBin(int slot, uint16_t value) {
  char key[8];
  snprintf(key, sizeof(key), "h%03d", slot);
  if (view.hist[slot] == value) return;
  view.hist[slot] = value;
  if (value) prefs.putUShort(key, value); else prefs.remove(key);
}
static void setPmBin(int slot, uint16_t value) {   // value = PM2.5 + 1, 0 = no data
  if (view.hist_pm[slot] == value) return;
  view.hist_pm[slot] = value;
  pm_dirty |= 1u << (slot / PM_CHUNK);
}
static void flushPmHist() {
  char key[8];
  for (int c = 0; c < HIST_BINS / PM_CHUNK; ++c) {
    if (!(pm_dirty & (1u << c))) continue;
    snprintf(key, sizeof(key), "p%02d", c);
    const uint16_t* blob = &view.hist_pm[c * PM_CHUNK];
    bool any = false;
    for (int i = 0; i < PM_CHUNK; ++i) any |= blob[i] != 0;
    if (any) prefs.putBytes(key, blob, PM_CHUNK * sizeof(uint16_t));
    else if (prefs.isKey(key)) prefs.remove(key);
  }
  pm_dirty = 0;
}

// ---------------------------------------------------------------- clock --------------
static bool clockValid(const m5::rtc_datetime_t& dt) { return dt.date.year >= 2025 && dt.date.year < 2100; }

static long daysFromCivil(int y, int m, int d) {  // days since 1970-01-01
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097L + (long)doe - 719468L;
}

static void setClockFromBuildTime() {
  static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char mon[4] = {0};
  int d = 1, y = 2025, hh = 0, mm = 0, ss = 0;
  sscanf(__DATE__, "%3s %d %d", mon, &d, &y);
  sscanf(__TIME__, "%d:%d:%d", &hh, &mm, &ss);
  const char* p = strstr(months, mon);
  m5::rtc_datetime_t dt;
  dt.date.year = y; dt.date.month = p ? (p - months) / 3 + 1 : 1; dt.date.date = d; dt.date.weekDay = 0;
  dt.time.hours = hh; dt.time.minutes = mm; dt.time.seconds = ss;
  M5.Rtc.setDateTime(dt);
}

// Absolute 5-minute bin; falls back to counting cycles when the clock was never set.
static uint32_t currentBin() {
  m5::rtc_datetime_t dt = M5.Rtc.getDateTime();
  if (clockValid(dt)) {
    view.hour = dt.time.hours; view.minute = dt.time.minutes;
    long minutes = (daysFromCivil(dt.date.year, dt.date.month, dt.date.date) - 20089L) * 1440L + dt.time.hours * 60 + dt.time.minutes;  // since 2025-01-01
    return (uint32_t)(minutes / HIST_BIN_MIN);
  }
  view.hour = -1;
  uint32_t step = view.cfg.interval_s / (HIST_BIN_MIN * 60);
  return st.last_bin + (step ? step : 1);
}

static bool hourIn(int from, int to) {            // true between two clock hours that span midnight; false without a clock
  return view.hour >= 0 && (view.hour >= from || view.hour < to);
}

static void recordSample(const Sample& s) {
  uint32_t bin = currentBin();
  uint16_t pm_new = s.pm_valid ? (uint16_t)(s.pm25 + 1) : 0;
  uint16_t pm_old = st.last.pm_valid ? (uint16_t)(st.last.pm25 + 1) : 0;
  if (st.last_bin && bin > st.last_bin) {  // the slots between the last reading and this one
    uint32_t gap = bin - st.last_bin - 1;
    if (gap > HIST_BINS) gap = HIST_BINS;
    // A pause as long as the measuring interval (doubled at night) is normal: fill it with a straight line
    // between the two readings. A longer one means the device was off: leave it empty.
    uint32_t normal = (uint32_t)view.cfg.interval_s * (view.cfg.night_saver ? 2 : 1) / (HIST_BIN_MIN * 60) + 1;
    bool fill = gap < normal && st.last.co2 && s.co2;
    for (uint32_t k = 1; k <= gap; ++k) {
      uint16_t v = fill ? (uint16_t)((long)st.last.co2 + ((long)s.co2 - (long)st.last.co2) * (long)k / (long)(gap + 1)) : 0;
      uint16_t p = fill && pm_new && pm_old ? (uint16_t)((long)pm_old + ((long)pm_new - (long)pm_old) * (long)k / (long)(gap + 1)) : 0;
      saveBin((st.last_bin + k) % HIST_BINS, v);
      setPmBin((st.last_bin + k) % HIST_BINS, p);
    }
  } else if (bin + HIST_BINS < st.last_bin) {  // clock was set backwards: start over
    for (int i = 0; i < HIST_BINS; ++i) { saveBin(i, 0); setPmBin(i, 0); }
  }
  saveBin(bin % HIST_BINS, s.co2);
  setPmBin(bin % HIST_BINS, pm_new);
  flushPmHist();
  st.last_bin = bin;
  st.last = s;
  st.cycles++;
  view.hist_head = bin % HIST_BINS;
  view.now = s;
  view.cycles = st.cycles;
  if (s.pm_valid) LOG("reading #%lu: %u ppm, %d.%d C, %u %%RH, PM1 %u  PM2.5 %u  PM4 %u  PM10 %u ug/m3", (unsigned long)st.cycles, s.co2,
                      s.temp_c10 / 10, abs(s.temp_c10 % 10), s.rh, s.pm1, s.pm25, s.pm4, s.pm10);
  else LOG("reading #%lu: %u ppm, %d.%d C, %u %%RH, no particle reading", (unsigned long)st.cycles, s.co2, s.temp_c10 / 10, abs(s.temp_c10 % 10), s.rh);
}

// ---------------------------------------------------------------- power --------------
static void readBattery() {
  int mv = M5.Power.getBatteryVoltage();
  if (mv <= 0) mv = 3700;
  view.batt_mv = mv;
  static const int pts[][2] = {{3300, 0}, {3500, 5}, {3600, 12}, {3700, 30}, {3800, 52}, {3900, 70}, {4000, 84}, {4100, 95}, {BATT_FULL_MV, 100}};
  int pct = 100;
  if (mv <= pts[0][0]) pct = 0;
  else for (int i = 1; i < 9; ++i) if (mv <= pts[i][0]) { pct = pts[i - 1][1] + (long)(mv - pts[i - 1][0]) * (pts[i][1] - pts[i - 1][1]) / (pts[i][0] - pts[i - 1][0]); break; }
  view.batt_pct = pct;
  view.usb = usb_power;
}

// Light sleep with the power-hold pin latched. With wake_on_input the dial and the power
// button end the sleep; returns true when one of them did.
static bool lightSleep(uint32_t ms, bool wake_on_input, bool rehold = false) {
  bool armed[4] = {false, false, false, false};
  if (wake_on_input) {
    inputsDetach();
    for (int i = 0; i < 4; ++i) {
      armed[i] = digitalRead(in_pins[i]) != LOW;   // a contact that is closed right now (still held, or stuck) cannot wake us
      if (armed[i]) gpio_wakeup_enable((gpio_num_t)in_pins[i], GPIO_INTR_LOW_LEVEL);
    }
    esp_sleep_enable_gpio_wakeup();
  }
  gpio_hold_en((gpio_num_t)PIN_POWER_HOLD);
  gpio_hold_en((gpio_num_t)PIN_LED);               // LED data line stays low: the LEDs keep their colour
  esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000ULL);
#if DEBUG_LOG
  Serial.flush();
#endif
  esp_light_sleep_start();
  gpio_hold_dis((gpio_num_t)PIN_POWER_HOLD);
  gpio_hold_dis((gpio_num_t)PIN_LED);
  bool by_input = false;
  if (wake_on_input) {
    by_input = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO;
    if (by_input && rehold) digitalWrite(PIN_POWER_HOLD, HIGH);   // somebody wants us: keep the power first
    for (int i = 0; i < 4; ++i) gpio_wakeup_disable((gpio_num_t)in_pins[i]);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    if (by_input) {                       // the contact that woke us closed before the interrupts were back
      for (int i = 0; i < 4; ++i) if (armed[i] && digitalRead(in_pins[i]) == LOW) { in_count[i] = 1; in_hit[i] = millis(); }
    }
    inputsAttach();
  }
  return by_input;
}

// Waiting while the sensors measure, unattended. With wait_wakes set (during a scheduled reading) a touch on
// the dial or the power button ends the wait at once; the reading is then handed over to a session.
static bool wait_wakes = false;
static bool poked() { return wait_wakes && inputsPending(); }
static void lowPowerWait(uint32_t ms) {
  if (!ms || poked()) return;
#if USE_LIGHT_SLEEP
  if (!usb_power) { lightSleep(ms, wait_wakes); return; }
#endif
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    if (poked()) return;
    uint32_t left = ms - (millis() - t0);
    delay(left < 20 ? left : 20);
  }
}

static void beep(int n) {
  if (!view.cfg.sound) return;
  for (int i = 0; i < n; ++i) {
    M5.Speaker.tone(2700, 70);
    delay(150);
  }
  M5.Speaker.stop();
}

// ---------------------------------------------------------------- light --------------
static bool strip_started = false;

static void ledWrite(uint32_t rgb) {
  if (!strip_started) { strip.begin(); strip_started = true; }
  for (int i = 0; i < LED_COUNT; ++i) strip.setPixelColor(i, (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
  strip.show();
  led_rgb = rgb;
  led_magic = LED_MAGIC;
}
static bool lightIsOn() { return led_magic == LED_MAGIC && led_rgb != 0; }

// The colour the LEDs should have now; 0 = dark. `preview`: the LIGHT settings screen is open, so show
// what is being set whatever the power source or the hour.
static uint32_t lightTarget(bool preview) {
  static const uint8_t rgb[3][3] = LIGHT_RGB;
  static const uint8_t steps[5] = LIGHT_STEPS;
  if (view.cfg.light_mode == 0) return 0;
  if (!preview) {
    if (!view.now.co2 && !view.now.pm_valid) return 0;                   // nothing measured yet
    if (view.cfg.light_night && hourIn(LIGHT_NIGHT_FROM, LIGHT_NIGHT_TO)) return 0;
    if (!usb_power && (view.cfg.light_mode != 2 || view.batt_mv < BATT_EMPTY_MV + 100)) return 0;
  }
  int lvl = airLevel(view);
  int k = steps[constrain((int)view.cfg.light_level, 1, 5) - 1];
  uint32_t r = (rgb[lvl][0] * k + 127) / 255, g = (rgb[lvl][1] * k + 127) / 255, b = (rgb[lvl][2] * k + 127) / 255;
  uint32_t c = (r << 16) | (g << 8) | b;
  return c ? c : 0x000100;
}
static void lightUpdate(bool preview = false, bool fade = true) {
  uint32_t want = lightTarget(preview);
  if (led_magic != LED_MAGIC) { ledWrite(want); return; }               // after a cold start: say it once
  uint32_t have = led_rgb;
  if (want == have) return;
  if (fade) {
    const int n = LIGHT_FADE_MS / 20;
    for (int i = 1; i < n; ++i) {
      uint32_t c = 0;
      for (int sh = 16; sh >= 0; sh -= 8) {
        int a = (have >> sh) & 0xFF, b = (want >> sh) & 0xFF;
        c |= (uint32_t)(a + (b - a) * i / n) << sh;
      }
      ledWrite(c);
      delay(20);
    }
  }
  ledWrite(want);
  LOG("light: %s (R %u G %u B %u)", want ? "on" : "off", (unsigned)(want >> 16), (unsigned)((want >> 8) & 0xFF), (unsigned)(want & 0xFF));
}

// ---------------------------------------------------------------- particle sensor ----
// The SPS30 hangs on the CoreInk's internal I2C bus (M5Unified's In_I2C: G21/G22, shared with the clock chip).
static bool spsWrite(const uint8_t* d, size_t n) {
  bool ok = M5.In_I2C.start(SPS30_ADDR, false, SPS30_I2C_HZ);
  ok = ok && M5.In_I2C.write(d, n);
  bool end = M5.In_I2C.stop();
  return ok && end;
}
static bool spsRead(uint8_t* d, size_t n) {
  bool ok = M5.In_I2C.start(SPS30_ADDR, true, SPS30_I2C_HZ);
  ok = ok && M5.In_I2C.read(d, n, true);
  bool end = M5.In_I2C.stop();
  return ok && end;
}
static void spsWait(uint32_t ms) { delay(ms); }
static Sps30 sps(Sps30Bus{spsWrite, spsRead, spsWait});
static bool pm_running = false;
static uint32_t pm_t0 = 0;                       // millis() when the fan started
static float pm_sum[4] = {0, 0, 0, 0};
static int pm_n = 0;

// Fan and laser on. False when no sensor answers; everything else then works as on the plain Ink Air.
static bool pmStart() {
  if (pm_running) return true;
  // Right after power-on the sensor may not answer yet. One that has been seen before gets more than a second;
  // without one fitted the search is over quickly.
  bool ok = false;
  const int tries = st.pm_seen ? 8 : 3;
  for (int attempt = 0; attempt < tries && !ok; ++attempt) {
    if (attempt) delay(150);
    sps.wake();
    ok = sps.start();
  }
  view.pm_present = ok;
  if (!ok) { LOG("particles: no SPS30 answers on G21/G22"); return false; }
  pm_running = true;
  pm_t0 = millis();
  pm_n = 0;
  pm_sum[0] = pm_sum[1] = pm_sum[2] = pm_sum[3] = 0;
  if (!st.pm_seen) {
    uint8_t major = 0, minor = 0;
    if (sps.version(major, minor)) LOG("particles: SPS30 found, sensor firmware %u.%u", major, minor);
  }
  return true;
}
static void pmStop() {
  if (!pm_running) return;
  uint32_t reg = 0;
  if (sps.status(reg) && reg) LOG("particles: SPS30 reports a fault, status register 0x%08lX (bit 21 fan speed, 5 laser, 4 fan)", (unsigned long)reg);
  sps.stop();
  sps.sleep();
  st.fan_s += (millis() - pm_t0 + 500) / 1000;
  view.fan_hours = (uint16_t)(st.fan_s / 3600);
  pm_running = false;
}
static bool pmTakeOne() {                         // adds the sensor's newest one-second value to the average
  bool ready = false;
  if (!sps.dataReady(ready) || !ready) return false;
  Sps30Values v;
  if (!sps.read(v)) return false;
  pm_sum[0] += v.pm1; pm_sum[1] += v.pm25; pm_sum[2] += v.pm4; pm_sum[3] += v.pm10;
  ++pm_n;
  return true;
}
static uint16_t pmRound(float sum) {
  float v = sum / (float)pm_n;
  return (uint16_t)constrain(lroundf(v), 0L, 999L);
}
static bool pmResult(Sample& s) {
  s.pm_valid = pm_n > 0;
  if (!s.pm_valid) { s.pm1 = s.pm25 = s.pm4 = s.pm10 = 0; LOG("particles: the sensor gave no values"); return false; }
  s.pm1 = pmRound(pm_sum[0]); s.pm25 = pmRound(pm_sum[1]); s.pm4 = pmRound(pm_sum[2]); s.pm10 = pmRound(pm_sum[3]);
  return true;
}
// Unattended: sleep through the rest of the fan time, then average the last values.
static void pmMeasureBlocking(Sample& s) {
  const uint32_t settle = (uint32_t)(PM_FAN_S - PM_AVG_SAMPLES) * 1000UL;
  uint32_t el = millis() - pm_t0;
  if (el < settle) lowPowerWait(settle - el);
  const uint32_t limit = (uint32_t)PM_FAN_S * 1000UL + 3000;
  while (pm_n < PM_AVG_SAMPLES && millis() - pm_t0 < limit) {
    if (poked()) return;                           // somebody wants the device: the session finishes this reading
    if (pmTakeOne()) { if (pm_n < PM_AVG_SAMPLES) lowPowerWait(850); }
    else delay(60);
  }
  pmResult(s);
}
static void fanCleaned(uint32_t bin) {
  st.clean_bin = bin;
  view.fan_clean_days = 0;
  savePersist();
}

static void sensorStop();

// The serial TX pin idles high. On CoreInk boards with the CH9102 USB bridge that level leaks into the
// unpowered bridge and keeps the board switched on after the power hold is released (M5Stack's own fix is
// to pull G1 low before power-off). So before every power-off attempt the port is closed and TX parked low.
static void serialPinsRelease() {
  Serial.flush();
  Serial.end();
  pinMode(1, OUTPUT);
  digitalWrite(1, LOW);
  pinMode(3, INPUT);                               // no pull-up towards the bridge either
  gpio_hold_en(GPIO_NUM_1);                        // keep it low through light sleep
}
static void serialPinsRestore() {
  gpio_hold_dis(GPIO_NUM_1);
  Serial.begin(115200);
}

// The board is on external power (or something else keeps it on): sleep lightly with the power hold released
// until it is time for the next reading or somebody touches a control. Pulling the cable here switches it off.
static Mode stayAsleep(uint32_t left_ms) {
  Mode next = MODE_CYCLE;
  uint32_t t_end = millis() + left_ms;
  for (;;) {
    int32_t left = (int32_t)(t_end - millis());
    if (left <= 0) break;
    if (inputsPending() || lightSleep((uint32_t)left, true, true)) { next = MODE_SESSION; break; }
  }
  digitalWrite(PIN_POWER_HOLD, HIGH);              // still running: hold the power again
  dying = 0;
  serialPinsRestore();
  M5.Display.powerSaveOff();
  M5.Rtc.disableIRQ();
  M5.Rtc.clearIRQ();
  LOG("%s", next == MODE_SESSION ? "wake: button" : "wake: time for the next reading");
  if (next == MODE_SESSION) logPins("wake");
  return next;
}

// "Light: always" on battery. The 5 V for the LEDs is gone as soon as the board switches off, so it stays on:
// light sleep with the power held until the next reading. The dial and the power button wake it.
static Mode sleepLit(uint32_t seconds) {
  LOG("sleep: %lu s with the light on (board stays switched on)", (unsigned long)seconds);
  Mode next = MODE_CYCLE;
  uint32_t t_end = millis() + seconds * 1000UL;
  for (;;) {
    int32_t left = (int32_t)(t_end - millis());
    if (left <= 0) break;
    if (inputsPending() || lightSleep((uint32_t)left, true)) { next = MODE_SESSION; break; }
  }
  M5.Display.powerSaveOff();
  LOG("%s", next == MODE_SESSION ? "wake: button" : "wake: time for the next reading");
  return next;
}

// Ends the working phase. Arms the RTC and switches the board off in two steps:
//  1. serial TX low, power hold released, light sleep for POWER_OFF_SETTLE_MS. A healthy board on battery dies here.
//  2. still alive: deep sleep for POWER_OFF_PROBE_MS with the hold released. Every pin floats in deep sleep, so
//     nothing on the board can feed the power switch any more. On battery it dies here at the latest; the RTC
//     switches it back on for the next reading.
// Only external power survives step 2. The chip then restarts, setup() sees the probe flag and finishes the
// sleep in stayAsleep(). Returns MODE_SESSION when a control was touched during step 1.
static Mode sleepFor(uint32_t seconds) {
  if (seconds < 20) seconds = 20;
  sensorStop();                                    // readings are always taken in bursts, also on USB
  pmStop();
  savePersist();
  // Switch the e-ink panel's drive voltages off properly before the supply disappears. Cutting the power with
  // the panel still driven leaves charge on it, and the picture fades to grey within minutes.
  M5.Display.waitDisplay();
  M5.Display.powerSaveOn(); need_full = true;
  M5.Display.waitDisplay();
  if (lightIsOn() && !usb_power) return sleepLit(seconds);
  uint32_t applied_ms = 0;
  M5.Rtc.disableIRQ();
  M5.Rtc.clearIRQ();
  bool armed = M5.Rtc.setTimerIRQ(seconds * 1000UL, &applied_ms);   // RTC alarm -> switches the board on again
  if (!armed || !applied_ms) applied_ms = seconds * 1000UL;
  LOG("sleep: %lu s, RTC alarm %s. Serial off, releasing the power hold (on battery the board switches off here)",
      (unsigned long)(applied_ms / 1000), armed ? "armed" : "COULD NOT BE SET");
  uint32_t t0 = millis();
  dying = DYING_MAGIC;
  serialPinsRelease();
  digitalWrite(PIN_POWER_HOLD, LOW);
  for (;;) {                                       // step 1
    uint32_t since = millis() - t0;
    if (since >= POWER_OFF_SETTLE_MS) break;
    if (inputsPending() || lightSleep(POWER_OFF_SETTLE_MS - since, true, true)) {
      digitalWrite(PIN_POWER_HOLD, HIGH);
      dying = 0;
      serialPinsRestore();
      M5.Display.powerSaveOff();
      M5.Rtc.disableIRQ();
      M5.Rtc.clearIRQ();
      LOG("wake: button");
      logPins("wake");
      return MODE_SESSION;
    }
  }
  // Still running. The RTC's interrupt line (low = it is asking for power) and the power key (low = closed)
  // keep the board on by design; a deep sleep would not change that, so just report it and wait here.
  pinMode(PIN_RTC_INT, INPUT);
  bool rtc_low = digitalRead(PIN_RTC_INT) == LOW, key_low = digitalRead(PIN_POWER_BTN) == LOW;
  uint32_t since = millis() - t0;
  uint32_t left = applied_ms > since ? applied_ms - since : 0;
  if (rtc_low || key_low) {
    view.kept_on = rtc_low ? 2 : 3;
    usb_power = false;
    return stayAsleep(left);
  }
  if (left < POWER_OFF_PROBE_MS + 5000) return stayAsleep(left);   // too close to the next reading to probe
  prefs.putUChar("probe", 1);                      // step 2
  probe_left_ms = left - POWER_OFF_PROBE_MS;
  probe_magic = PROBE_MAGIC;
  gpio_hold_dis(GPIO_NUM_1);
  pinMode(1, INPUT);                               // let TX float
  gpio_hold_en((gpio_num_t)PIN_POWER_HOLD);        // latched low through the deep sleep
  gpio_hold_en((gpio_num_t)PIN_LED);               // and the LED data line too: lit LEDs must not see noise on it
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_enable_timer_wakeup((uint64_t)POWER_OFF_PROBE_MS * 1000ULL);
  esp_deep_sleep_start();
  return MODE_CYCLE;                               // never reached
}

static uint32_t nextInterval() {
  uint32_t s = view.cfg.interval_s;
  if (view.cfg.night_saver && view.hour >= 0 && (view.hour >= 23 || view.hour < 7)) s *= 2;
  uint32_t worked = (millis() - work_start_ms) / 1000;
  return s > worked + 20 ? s - worked : 20;
}

// ---------------------------------------------------------------- display ------------
static void show(bool full) {
  uint32_t t0 = millis();
  drawScreen(canvas, view);
  if (need_full) full = true;            // a fast refresh on a panel that was powered down leaves speckled ghosts (2.1 did this)
  if (!full && ++frames_since_full > 12) full = true;  // clear ghosting now and then
  if (full) { frames_since_full = 0; need_full = false; }
  M5.Display.setEpdMode(full ? epd_mode_t::epd_quality : epd_mode_t::epd_fast);
  M5.Display.startWrite();
  M5.Display.drawBitmap(0, 0, canvas.buf, Canvas::W, Canvas::H, TFT_BLACK, TFT_WHITE);
  M5.Display.endWrite();
  M5.Display.display();
  M5.Display.waitDisplay();
  LOG("screen %d drawn (%s refresh, %lu ms)", (int)view.screen, full ? "full" : "fast", (unsigned long)(millis() - t0));
}
static void gotoPage(int p) {
  view.page = (uint8_t)((p % PAGES + PAGES) % PAGES);
  view.screen = PAGE_SCREENS[view.page];
}
static void markShown() {                          // remember what the picture on the glass says
  st.shown_co2 = view.now.co2; st.shown_pm25 = view.now.pm25; st.shown_pm_valid = view.now.pm_valid;
  st.shown_level = (uint8_t)airLevel(view); st.shown_screen = view.screen; st.shown_usb = view.usb; st.skipped = 0;
}

// ---------------------------------------------------------------- sensor -------------
static bool sensorStart() {
  if (!wire_started) { Wire.begin(PIN_GROVE_SDA, PIN_GROVE_SCL, 100000); scd.begin(Wire, SCD4X_ADDR); wire_started = true; delay(30); }
  bool ready = false;
  if (sensor_running && scd.getDataReadyStatus(ready) == 0) return true;   // already measuring
  if (!st.scd_configured) {  // once: settings go to the sensor's EEPROM
    scd.stopPeriodicMeasurement();
    bool ok = scd.setAutomaticSelfCalibrationEnabled(0) == 0;   // ASC needs continuous power; we calibrate by hand
    ok &= scd.setSensorAltitude(SCD_ALTITUDE_M) == 0;
    if (ok && scd.persistSettings() == 0) { st.scd_configured = 1; savePersist(); }
    uint64_t sn = 0;
    if (scd.getSerialNumber(sn) == 0) {
      char buf[16];
      snprintf(buf, sizeof(buf), "%04X-%04X-%04X", (unsigned)((sn >> 32) & 0xFFFF), (unsigned)((sn >> 16) & 0xFFFF), (unsigned)(sn & 0xFFFF));
      prefs.putString("sn", buf);
    }
  }
  // Self-heating offset. Not stored in the sensor: it is set at every start.
  applied_off_c10 = view.cfg.temp_off_c10;
  view.temp_off_now_c10 = applied_off_c10;
  if (scd.setTemperatureOffset(applied_off_c10 / 10.0f) != 0) {   // refused while measuring (left running by a reset)
    scd.stopPeriodicMeasurement();
    scd.setTemperatureOffset(applied_off_c10 / 10.0f);
  }
  int16_t err = scd.startPeriodicMeasurement();
  if (err) {  // probably still measuring after a reset: stop and retry
    scd.stopPeriodicMeasurement();
    err = scd.startPeriodicMeasurement();
  }
  sensor_running = err == 0;
  if (sensor_running) LOG("sensor: measuring, temperature offset %u.%u C", applied_off_c10 / 10, applied_off_c10 % 10);
  else LOG("sensor: NOT FOUND on the Grove port");
  return sensor_running;
}

// Stops the measurement without waiting for it: the sensor has the whole sleep to settle.
static void sensorStop() {
  if (!sensor_running) return;
  Wire.beginTransmission((uint8_t)SCD4X_ADDR);
  Wire.write(0x3F); Wire.write(0x86);            // stop_periodic_measurement
  Wire.endTransmission();
  sensor_running = false;
}

// "Adjust temp.": the user dialled in the true temperature. Turn the difference into the sensor's offset.
static void saveTempAdjust() {
  int delta = view.now.temp_c10 - view.edit_temp_c10;            // the sensor reads this much too warm
  if (!delta || !sensor_ok) return;
  int off = constrain((int)applied_off_c10 + delta, 0, 200);
  view.cfg.temp_off_c10 = off;
  saveSettings();
  scd.stopPeriodicMeasurement();
  scd.setTemperatureOffset(off / 10.0f);
  sensor_running = scd.startPeriodicMeasurement() == 0;
  LOG("temperature: offset %u.%u -> %d.%d C", applied_off_c10 / 10, applied_off_c10 % 10, off / 10, off % 10);
  applied_off_c10 = off;
  view.temp_off_now_c10 = off;
  view.now.temp_c10 = view.edit_temp_c10;                        // until the next sample arrives (5 s)
}

static bool sensorPoll(Sample& out) {  // true when a fresh sample was read
  bool ready = false;
  if (scd.getDataReadyStatus(ready) != 0 || !ready) return false;
  uint16_t co2 = 0; float t = 0, rh = 0;
  if (scd.readMeasurement(co2, t, rh) != 0 || co2 == 0) return false;
  out.co2 = co2;
  out.temp_c10 = (int16_t)lroundf(t * 10.0f);
  out.rh = (uint8_t)constrain(lroundf(rh), 0L, 100L);
  return true;
}

static bool sensorWaitSample(Sample& out, uint32_t first_wait_ms) {
  lowPowerWait(first_wait_ms);
  uint32_t t0 = millis();
  while (millis() - t0 < SAMPLE_TIMEOUT_MS - first_wait_ms + 1500) {
    if (poked()) return false;
    if (sensorPoll(out)) return true;
    delay(120);
  }
  return false;
}

// ---------------------------------------------------------------- unattended cycle ---
static void maybeAlert() {
  uint16_t lim = view.cfg.alert_ppm;
  if (!lim) { st.alert_latched = 0; return; }
  if (view.now.co2 >= lim && !st.alert_latched) {
    st.alert_latched = 1;
    bool quiet = view.hour >= 0 && (view.hour >= QUIET_FROM_HOUR || view.hour < QUIET_TO_HOUR);
    if (!quiet) beep(3);
  } else if (view.now.co2 + ALERT_HYSTERESIS < lim) {
    st.alert_latched = 0;
  }
}

static void onlineNote(OnlineResult r);
static uint32_t unattendedCycle() {     // returns the seconds to sleep afterwards
  LOG("cycle: scheduled reading");
  readBattery();
  uint32_t bin = currentBin();
  if (view.batt_mv < BATT_EMPTY_MV && !usb_power) {
    lightUpdate(false, false);                       // dark
    if (st.shown_screen != SCR_LOW_BATT) { view.screen = SCR_LOW_BATT; show(true); st.shown_screen = SCR_LOW_BATT; }
    return 3600;
  }
  bool was_running = sensor_running;
  sensor_ok = sensorStart();
  bool pm = pmStart();
  Sample s;
  bool got = sensor_ok;
  int discard = was_running ? 0 : WARMUP_DISCARD;     // a sensor that kept running needs no warm-up
  wait_wakes = true;                                  // from here a touch on a control ends the cycle (see loop())
  for (int i = 0; i <= discard && got; ++i) got = sensorWaitSample(s, was_running ? 0 : 4800);
  if (poked()) { wait_wakes = false; LOG("cycle: a control was touched, handing over to a session"); return 20; }
  if (!got) {
    wait_wakes = false;
    pmStop();
    sensor_running = false;
    if (st.shown_screen != SCR_NO_SENSOR) { view.screen = SCR_NO_SENSOR; show(true); st.shown_screen = SCR_NO_SENSOR; }
    return view.cfg.interval_s;
  }
  sensorStop();                                       // the CO2 sensor is done; the particle sensor needs a few seconds more
  if (pm) {
    pmMeasureBlocking(s);
    if (poked()) { wait_wakes = false; LOG("cycle: a control was touched, handing over to a session"); return 20; }
    wait_wakes = false;                               // the rest (fan cleaning, drawing) is not interrupted
    if (!st.pm_seen) { st.pm_seen = 1; st.clean_bin = bin; }
    else if (bin - st.clean_bin >= (uint32_t)PM_CLEAN_DAYS * (1440 / HIST_BIN_MIN) && !hourIn(QUIET_FROM_HOUR, QUIET_TO_HOUR)) {
      LOG("particles: weekly fan cleaning, 10 s at full speed");
      if (sps.startFanCleaning()) { lowPowerWait(PM_CLEAN_MS); fanCleaned(bin); }
    }
    pmStop();
  }
  wait_wakes = false;
  view.fan_clean_days = (uint8_t)constrain((long)((bin - st.clean_bin) / (1440 / HIST_BIN_MIN)), 0L, 255L);
  recordSample(s);
  maybeAlert();
  lightUpdate();
  Screen home = PAGE_SCREENS[st.home];
  int d_co2 = abs((int)s.co2 - (int)st.shown_co2), d_pm = abs((int)s.pm25 - (int)st.shown_pm25);
  int pm_step = st.shown_pm25 / 5 > REFRESH_PM ? st.shown_pm25 / 5 : REFRESH_PM;
  bool changed = st.shown_screen != home || d_co2 >= REFRESH_PPM || qualityLevel(s.co2) != qualityLevel(st.shown_co2)
                 || (uint8_t)s.pm_valid != st.shown_pm_valid || (s.pm_valid && d_pm >= pm_step)
                 || airLevel(view) != st.shown_level || st.shown_usb != (uint8_t)view.usb
                 || usb_power;                        // on the cable there is no reason to save refreshes: show every reading
  if (changed || st.skipped >= REFRESH_MAX_SKIP) {
    gotoPage(st.home);
    view.measuring = false;
    view.pm_fan_secs = 0;
    show(true);
    markShown();
  } else {
    st.skipped++;
  }
  if (view.online_on && (usb_power || view.batt_mv >= ONLINE_MIN_MV)) onlineNote(onlineUpload(ocfg, s, view.batt_mv));
  return nextInterval();
}

// ---------------------------------------------------------------- interactive --------
static void cycleValue(uint16_t& v, const uint16_t* opts, int n) {
  int i = 0;
  while (i < n && opts[i] != v) ++i;
  v = opts[(i + 1) % n];
}

static void onlineNote(OnlineResult r) {
  if ((uint8_t)r != view.online_last) { view.online_last = (uint8_t)r; prefs.putUChar("o_res", view.online_last); }
}
static void onlineTest() {                 // joins the Wi-Fi and sends the reading on screen
  view.online_stage = 2; show(false);
  onlineNote(onlineUpload(ocfg, view.now, view.batt_mv));
  if (view.online_last == ON_OK) beep(1);
  view.online_stage = 0;
}
static void onlineSetup() {                // access point + page; the form's values are stored, then tested
  view.online_stage = 1;
  portalStart(view.online_ap, sizeof(view.online_ap), view.online_ap_pw, sizeof(view.online_ap_pw));
  show(false);
  inputsClear();
  uint32_t t_end = millis() + 300000UL;
  bool saved = false;
  OnlineCfg fresh;
  while ((int32_t)(t_end - millis()) > 0) {
    Input in = readInput();
    if (in.press) { LOG("online: set-up cancelled"); break; }
    if (portalLoop(fresh)) { saved = true; break; }
    delay(5);
  }
  portalStop();
  view.online_stage = 0;
  if (!saved) return;
  ocfg = fresh;
  prefs.putString("o_ssid", ocfg.ssid); prefs.putString("o_pass", ocfg.pass); prefs.putString("o_key", ocfg.key);
  snprintf(view.online_ssid, sizeof(view.online_ssid), "%s", ocfg.ssid);
  view.online_ready = onlineReady(ocfg);
  LOG("online: settings saved for network '%s'", ocfg.ssid);
  onlineTest();
  view.online_on = view.online_last == ON_OK;          // switched on by a test that worked
  prefs.putUChar("o_on", view.online_on ? 1 : 0);
  view.online_field = view.online_on ? 3 : 1;
}

static void runCalibration() {  // sensor has been in periodic mode; needs >= 3 min in fresh air
  uint32_t t_end = millis() + 180000UL;
  view.cal_stage = 1;
  uint16_t last_shown = 0xFFFF;
  LOG("calibration: started");
  while ((int32_t)(t_end - millis()) > 0) {
    Input in = readInput();
    if (in.step) { view.cal_stage = 0; view.screen = SCR_MENU; LOG("calibration: cancelled"); return; }
    Sample s;
    if (sensorPoll(s)) view.now = s;
    uint16_t left = (uint16_t)((t_end - millis()) / 1000);
    if (left / 5 != last_shown) { last_shown = left / 5; view.cal_secs_left = left; show(false); }
    delay(50);
  }
  uint16_t corr = 0xFFFF;
  scd.stopPeriodicMeasurement();
  int16_t err = scd.performForcedRecalibration(view.cfg.frc_target, corr);
  if (err == 0 && corr != 0xFFFF) {
    view.cal_correction = (int16_t)((int32_t)corr - 0x8000);
    view.cal_stage = 2;
    beep(2);
  } else {
    view.cal_stage = 3;
  }
  LOG("calibration: %s, correction %d ppm", view.cal_stage == 2 ? "done" : "failed", view.cal_correction);
  scd.startPeriodicMeasurement();
}

static uint32_t interactiveSession() {   // returns the seconds to sleep afterwards
  static const uint16_t intervals[] = {120, 300, 600, 900, 1800};
  static const uint16_t alerts[] = {0, 1000, 1200, 1400, 1600, 2000};
  uint32_t idle_ms = usb_power ? INTERACTIVE_IDLE_USB_MS : INTERACTIVE_IDLE_MS;
  LOG("session: started, sleeps after %lu s without input", (unsigned long)(idle_ms / 1000));
  logPins("session");
  const uint32_t sess_t0 = millis();
  // Answer the button before anything else: a short tick, and the start-up frame with a fast refresh.
  // The sensors are started after that, while the frame is on the glass.
  if (view.cfg.sound) M5.Speaker.tone(2700, 30);
  const bool splash = splash_pending && SPLASH_MS;
  splash_pending = false;
  if (splash) { view.screen = SCR_SPLASH; show(true); }
  const uint32_t splash_t0 = millis();
  readBattery();
  uint32_t bin0 = currentBin();
  view.fan_clean_days = (uint8_t)constrain((long)((bin0 - st.clean_bin) / (1440 / HIST_BIN_MIN)), 0L, 255L);
  prefs.getString("sn", view.serial, sizeof(view.serial));
  bool was_running = sensor_running;
  sensor_ok = sensorStart();
  bool pm_busy = pmStart();                        // this session's particle reading is still being taken
  bool pm_done = !pm_busy;
  if (pm_busy && !st.pm_seen) { st.pm_seen = 1; st.clean_bin = bin0; view.fan_clean_days = 0; }
  if (splash) { uint32_t el = millis() - splash_t0; if (el < SPLASH_MS) delay(SPLASH_MS - el); }
  gotoPage(st.home);
  if (!sensor_ok) view.screen = SCR_NO_SENSOR;
  view.measuring = (sensor_ok && !was_running) || pm_busy;
  view.pm_fan_secs = pm_busy ? PM_FAN_S : 0;
  view.fan_cleaning = false;
  uint32_t last_input = millis(), pm_poll_at = 0, clean_end = 0;
  int samples = 0;
  bool have_co2 = false, recorded = false, clean_request = false;
  bool dirty = true, full = true;                  // first frame: always a full refresh
  uint32_t pwr_seen = in_hit[3];                   // power-button presses up to here are the ones that woke us
  Sample pending;                                  // this session's reading, stored once both sensors have delivered
  Sample drawn = view.now;
  uint8_t drawn_fan = view.pm_fan_secs;

  while (millis() - last_input < idle_ms) {
    Input in = readInput();
    // Power button: a click only wakes the device and keeps it awake. Holding it for about a second puts it
    // to sleep. (Before 2.1 every second click sent it back to sleep, which made waking it a matter of luck.)
    {
      noInterrupts();
      uint32_t hit = in_hit[3], open = in_open[3];
      interrupts();
      if (hit != pwr_seen && (int32_t)(hit - sess_t0) > 0) {
        bool down = digitalRead(PIN_POWER_BTN) == LOW;
        uint32_t held = (down ? millis() : open) - hit;
        if (!down && (int32_t)(open - hit) < 0) held = 0;                 // release not seen yet
        if (held >= POWER_HOLD_SLEEP_MS && view.screen != SCR_CALIBRATE) { LOG("session: power button held, going to sleep"); beep(1); break; }
        if (!down) pwr_seen = hit;                                        // a click: done with it
      }
    }
    if (in.any()) { last_input = millis(); if (in.step || in.press) dirty = true; }   // a power click keeps it awake, nothing to redraw
    int step = in.step > 0 ? 1 : (in.step < 0 ? -1 : 0);
    bool press = in.press;
    Screen before = view.screen;

    switch (view.screen) {
      case SCR_AIR:
      case SCR_NOW:
      case SCR_PM:
      case SCR_TREND:
      case SCR_TREND_PM:
      case SCR_NO_SENSOR:
        if (step) gotoPage(view.screen == SCR_NO_SENSOR ? 0 : view.page + step);
        else if (press) { view.screen = SCR_MENU; view.menu_sel = MI_INTERVAL; }
        break;
      case SCR_MENU:
        if (step) view.menu_sel = (view.menu_sel + step + MI_COUNT) % MI_COUNT;
        if (press) switch (view.menu_sel) {
          case MI_BACK: gotoPage(view.page); break;
          case MI_INTERVAL: cycleValue(view.cfg.interval_s, intervals, 5); saveSettings(); break;
          case MI_LIGHT: view.screen = SCR_LIGHT; view.light_field = 0; break;
          case MI_ALERT: cycleValue(view.cfg.alert_ppm, alerts, 6); saveSettings(); break;
          case MI_SOUND: view.cfg.sound ^= 1; saveSettings(); beep(1); break;
          case MI_UNITS: view.cfg.fahrenheit ^= 1; saveSettings(); break;
          case MI_TEMP_ADJ:
            if (view.now.co2 && sensor_ok) { view.screen = SCR_TEMP; view.edit_temp_c10 = view.now.temp_c10; }
            break;
          case MI_CALIBRATE: view.screen = SCR_CALIBRATE; view.cal_stage = 0; break;
          case MI_FAN_CLEAN: if (!view.fan_cleaning) clean_request = true; break;
          case MI_CLOCK:
            view.screen = SCR_CLOCK; view.clock_field = 0;
            view.edit_hour = view.hour >= 0 ? view.hour : 12; view.edit_minute = view.hour >= 0 ? view.minute : 0;
            break;
          case MI_ONLINE: view.screen = SCR_ONLINE; view.online_field = view.online_ready ? 0 : 1; view.online_stage = 0; break;
          case MI_ABOUT: view.screen = SCR_ABOUT; break;
        }
        break;
      case SCR_LIGHT:
        if (step) {
          if (view.light_field == 0) view.cfg.light_mode = (uint8_t)((view.cfg.light_mode + step + 3) % 3);
          else if (view.light_field == 1) view.cfg.light_level = (uint8_t)constrain((int)view.cfg.light_level + step, 1, 5);
          else view.cfg.light_night ^= 1;
          saveSettings();
        }
        if (press) {
          if (view.light_field < 2) view.light_field++;
          else view.screen = SCR_MENU;
        }
        break;
      case SCR_ONLINE:
        if (step) view.online_field = (uint8_t)((view.online_field + step + 4) % 4);
        if (press) {
          if (view.online_field == 3) view.screen = SCR_MENU;
          else if (view.online_field == 0 && view.online_ready) { view.online_on = !view.online_on; prefs.putUChar("o_on", view.online_on ? 1 : 0); }
          else {
            if (pm_busy) { pmStop(); pm_busy = false; pm_done = true; view.pm_fan_secs = 0; }   // no fan while the radio is on
            if (view.online_field == 2 && view.online_ready) onlineTest(); else onlineSetup();
            last_input = millis(); inputsClear();
          }
        }
        break;
      case SCR_CLOCK:
        if (in.step) {
          if (view.clock_field == 0) view.edit_hour = ((view.edit_hour + in.step) % 24 + 24) % 24;
          else view.edit_minute = ((view.edit_minute + in.step) % 60 + 60) % 60;
        }
        if (press) {
          if (view.clock_field == 0) view.clock_field = 1;
          else {
            m5::rtc_datetime_t dt = M5.Rtc.getDateTime();
            if (!clockValid(dt)) { dt.date.year = 2025; dt.date.month = 1; dt.date.date = 1; }
            dt.time.hours = view.edit_hour; dt.time.minutes = view.edit_minute; dt.time.seconds = 0;
            M5.Rtc.setDateTime(dt);
            currentBin();
            view.screen = SCR_MENU;
          }
        }
        break;
      case SCR_CALIBRATE:
        if (step && view.cal_stage == 0) view.screen = SCR_MENU;
        if (press) {
          if (view.cal_stage == 0 && sensor_ok) {
            if (pm_busy) { pmStop(); pm_busy = false; pm_done = true; view.pm_fan_secs = 0; }   // the fan must not run for three minutes
            runCalibration(); last_input = millis(); inputsClear();
          }
          else { view.cal_stage = 0; view.screen = SCR_MENU; }
        }
        break;
      case SCR_ABOUT:
        if (press || step) view.screen = SCR_MENU;
        break;
      case SCR_TEMP:
        if (in.step) view.edit_temp_c10 = constrain(view.edit_temp_c10 + in.step, -200, 600);
        if (press) { saveTempAdjust(); view.screen = SCR_MENU; }
        break;
      default: gotoPage(view.page); break;
    }
    if (view.screen != before) LOG("session: screen %d -> %d", (int)before, (int)view.screen);

    // CO2: the first good sample belongs to this session's reading; after that the number follows the sensor live
    Sample s;
    if (sensor_ok && sensorPoll(s)) {
      if (++samples > WARMUP_DISCARD || was_running) {
        if (!have_co2) {
          have_co2 = true;
          pending.co2 = s.co2; pending.temp_c10 = s.temp_c10; pending.rh = s.rh;
          view.now.temp_c10 = s.temp_c10; view.now.rh = s.rh;
        }
        view.now.co2 = s.co2;                    // temperature and humidity stay at the burst reading,
                                                 // a sensor that keeps running warms itself up
        bool moved = abs((int)view.now.co2 - (int)drawn.co2) >= 3 || view.now.temp_c10 != drawn.temp_c10 || view.now.rh != drawn.rh;
        if ((view.screen == SCR_AIR || view.screen == SCR_NOW || view.screen == SCR_TEMP) && moved) dirty = true;
      }
    }

    // particles: fan count-down, then the mean of the last few one-second values
    if (pm_busy) {
      uint32_t el = millis() - pm_t0;
      uint32_t total = (uint32_t)PM_FAN_S * 1000UL;
      view.pm_fan_secs = el < total ? (uint8_t)((total - el + 999) / 1000) : 1;
      if (el >= total - (uint32_t)PM_AVG_SAMPLES * 1000UL && (int32_t)(millis() - pm_poll_at) >= 0) { pm_poll_at = millis() + 150; pmTakeOne(); }
      if (pm_n >= PM_AVG_SAMPLES || el > total + 3000) {
        pmResult(pending);
        view.now.pm1 = pending.pm1; view.now.pm25 = pending.pm25; view.now.pm4 = pending.pm4; view.now.pm10 = pending.pm10;
        view.now.pm_valid = pending.pm_valid;
        if (!clean_request) pmStop();
        pm_busy = false; pm_done = true;
        view.pm_fan_secs = 0;
        dirty = true;
      } else if (view.screen == SCR_AIR && view.pm_fan_secs > FAN_BAR_STEP_S &&
                 (view.pm_fan_secs + FAN_BAR_STEP_S - 1) / FAN_BAR_STEP_S != (drawn_fan + FAN_BAR_STEP_S - 1) / FAN_BAR_STEP_S) {
        dirty = true;                              // the bar moves on
      }
    }
    if (!recorded && have_co2 && pm_done) {
      recordSample(pending);
      recorded = true;
      maybeAlert();
      dirty = true;
    }
    if (view.measuring && (recorded || (!sensor_ok && pm_done))) { view.measuring = false; dirty = true; }

    // Settings > Clean fan now: the fan runs at full speed for ten seconds
    if (clean_request && !pm_busy) {
      clean_request = false;
      if (pmStart() && sps.startFanCleaning()) {
        LOG("particles: fan cleaning started by hand");
        view.fan_cleaning = true;
        clean_end = millis() + PM_CLEAN_MS + 1000;
      } else {
        pmStop();
      }
      dirty = true;
    }
    if (view.fan_cleaning) {
      last_input = millis();                       // stay awake until it is done
      if ((int32_t)(millis() - clean_end) >= 0) {
        pmStop();
        view.fan_cleaning = false;
        fanCleaned(currentBin());
        dirty = true;
      }
    }

    lightUpdate(view.screen == SCR_LIGHT, view.screen != SCR_LIGHT);
    if (dirty) { show(full); dirty = false; full = false; drawn = view.now; drawn_fan = view.pm_fan_secs; }   // dial events during the refresh are latched
    delay(10);
  }

  LOG("session: ended");
  pmStop();                                        // also ends a fan cleaning that was cut short
  view.fan_cleaning = false;
  view.pm_fan_secs = 0;
  view.measuring = false;
  if (!recorded) view.now = st.last;               // left before both sensors had delivered: keep the last full reading
  st.home = view.page;                             // the page you leave is the page it keeps showing
  gotoPage(st.home);
  if (!sensor_ok) view.screen = SCR_NO_SENSOR;
  lightUpdate();
  show(true);                                    // leave a clean, full-quality image behind
  markShown();
  inputsClear();
  return nextInterval();
}

// ---------------------------------------------------------------- entry --------------
void setup() {
  pinMode(PIN_LED, OUTPUT);                      // LED data line low before its latch is opened: lit LEDs keep their colour
  digitalWrite(PIN_LED, LOW);
  gpio_hold_dis((gpio_num_t)PIN_LED);
  gpio_hold_dis((gpio_num_t)PIN_POWER_HOLD);     // the power-off probe leaves the pad latched low
  gpio_hold_dis(GPIO_NUM_1);
  pinMode(PIN_POWER_HOLD, OUTPUT);
  // Woken by the probe's own timer: the board survived a deep sleep with its power hold released, which only
  // external power allows.
  bool probe_back = probe_magic == PROBE_MAGIC && esp_reset_reason() == ESP_RST_DEEPSLEEP &&
                    esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
  uint32_t probe_left = probe_back ? probe_left_ms : 0;
  probe_magic = 0;
  if (dying == DYING_MAGIC && esp_reset_reason() == ESP_RST_BROWNOUT) {
    // We released the power hold and the supply was on its way down when the chip reset. Holding the power
    // again here would keep a half-dead board alive, so let it finish. If it is still alive in 30 s, boot normally.
    dying = 0;
    digitalWrite(PIN_POWER_HOLD, LOW);
    esp_sleep_enable_timer_wakeup(30ULL * 1000000ULL);
    esp_deep_sleep_start();
  }
  dying = 0;
  digitalWrite(PIN_POWER_HOLD, HIGH);            // first thing: keep ourselves powered

  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  esp_reset_reason_t reset = esp_reset_reason();
  if (reset == ESP_RST_POWERON) led_magic = 0;   // the LEDs lost their power too: whatever they showed is gone

  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  cfg.clear_display = false;                     // keep the picture that is on the e-ink
  cfg.disable_rtc_irq = false;                   // we want to read the alarm flag ourselves
  cfg.internal_imu = false;
  cfg.internal_mic = false;
  cfg.internal_spk = true;                       // buzzer
  cfg.external_display_value = 0;                // do not probe for external displays (faster boot)
  cfg.led_brightness = 0;
  M5.begin(cfg);
  M5.Display.setRotation(DISPLAY_ROTATION);
  M5.Display.setAutoDisplay(false);
  M5.Speaker.setVolume(160);

  bool alarm = M5.Rtc.getIRQstatus();            // true: the RTC switched us on; false: the power button did
  if (!probe_back) {                             // back from the probe the alarm stays armed: it must still switch the
    M5.Rtc.disableIRQ();                         // board on if the cable is pulled during the rest of the sleep
    M5.Rtc.clearIRQ();
  }
  bool scheduled = alarm || cause == ESP_SLEEP_WAKEUP_TIMER || cause == ESP_SLEEP_WAKEUP_EXT0;
  LOG("");
  LOG("Ink Air Plus " FW_VERSION " boot: reset reason %d, wake cause %d, RTC alarm %d -> %s", (int)reset, (int)cause, (int)alarm,
      probe_back ? "survived the power-off probe: external power" : (scheduled ? "scheduled reading" : "interactive session"));

  inputsAttach();
  logPins("boot");
  if (!scheduled && digitalRead(PIN_DIAL_PRESS) == LOW) {   // dial held in at power-on: factory reset
    delay(50);
    if (digitalRead(PIN_DIAL_PRESS) == LOW) {
      prefs.begin("inkair", false); prefs.clear(); prefs.end();
      LOG("factory reset");
      M5.Speaker.tone(2700, 70); delay(150);
    }
  }
  loadAll();
  // Power-off bookkeeping for the serial log. "quick": the board died as soon as the hold was released.
  // "deep": it needed the deep-sleep step. Both are counted here, on the next start.
  view.off_quick = prefs.getUShort("offq", 0);
  view.off_deep = prefs.getUShort("offd", 0);
  bool probe_pending = prefs.getUChar("probe", 0) != 0;
  if (probe_pending) prefs.putUChar("probe", 0);
  if (probe_back) {
    usb_power = true;
    view.kept_on = 1;
    if (!alarm) resume_ms = probe_left;          // alarm already due: go straight to the reading
    LOG("power: on external power, %lu s of sleep left", (unsigned long)(resume_ms / 1000));
  } else if (reset == ESP_RST_POWERON) {
    if (probe_pending) prefs.putUShort("offd", ++view.off_deep);
    else if (alarm) prefs.putUShort("offq", ++view.off_quick);
    LOG("power: last power-off %s (so far %u quick, %u deep)", probe_pending ? "needed the deep-sleep step" : (alarm ? "was quick" : "not counted"),
        view.off_quick, view.off_deep);
  }
  m5::rtc_datetime_t dt = M5.Rtc.getDateTime();
  if (!clockValid(dt) || M5.Rtc.getVoltLow()) setClockFromBuildTime();
  currentBin();                                  // the hour, for the light's night rule
  readBattery();
  // Light. After the restart that follows the probe the LEDs still show their colour: send it once more in case
  // the data line picked something up, then move to what is right now (on the cable this is where it comes on).
  if (led_magic == LED_MAGIC) ledWrite(led_rgb);
  lightUpdate();
  inputsClear();
  mode = scheduled ? MODE_CYCLE : MODE_SESSION;
  splash_pending = !scheduled && !probe_back;
}

void loop() {
  if (resume_ms) {                               // on external power, back from the probe: finish the sleep
    uint32_t left = resume_ms;
    resume_ms = 0;
    dying = DYING_MAGIC;
    M5.Display.waitDisplay();
    M5.Display.powerSaveOn(); need_full = true;
    M5.Display.waitDisplay();
    serialPinsRelease();
    digitalWrite(PIN_POWER_HOLD, LOW);
    mode = stayAsleep(left);
  }
  work_start_ms = millis();
  uint32_t seconds = mode == MODE_SESSION ? interactiveSession() : unattendedCycle();
  if (mode == MODE_CYCLE && inputsPending()) {     // touched during the reading: stay on and show it
    mode = MODE_SESSION;
    return;
  }
  mode = sleepFor(seconds);                      // returns only when a control was touched or something keeps the board on
}
