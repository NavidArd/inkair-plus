// The simulated world behind sim.h: clock, power switch, buttons, RTC alarm, flash store, e-ink panel,
// SCD40, SPS30 (at I2C byte level, so the firmware's own driver and CRC run) and the LED strip.
//
// Every start of the ESP32 (power-on, or the restart after a deep sleep) runs in a fresh child process, so the
// firmware's variables start from scratch exactly as on the chip. The world itself sits in memory shared with
// the parent, which decides when the board comes back on: RTC alarm, power key, or the cable.
//
//   sim <scenario file> <output folder>
#include "sim.h"

#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

void setup();
void loop();

// ---- pins of the CoreInk as the firmware uses them
enum { PIN_TX = 1, PIN_HOLD = 12, PIN_RTC = 19, PIN_LEDS = 26, PIN_KEY = 27, PIN_UP = 37, PIN_PRESS = 38, PIN_DOWN = 39 };
enum { EXIT_OFF = 1, EXIT_DEEP = 2, EXIT_END = 3 };
enum { SPS_IDLE, SPS_MEAS, SPS_SLEEP };
enum { EV_PIN, EV_USB, EV_SPS, EV_SCD };

struct Event { int64_t t; int kind, a, b; };
struct Curve { int n; int64_t t[64]; float v[64]; };
struct Nvs { char key[16]; uint16_t len; uint8_t used; uint8_t data[80]; };

struct World {
  int64_t t, end, boot_t;
  // power
  int usb, batt_mv, exit_kind;
  int64_t deep_ms;
  int level[40], held[40], pending[40], driven[40];
  // RTC chip
  int64_t clock_base_s, alarm_at;
  int irq_flag;
  // start-up information for the next boot
  int reset_reason, wake_cause;
  uint8_t rtcmem[64];
  // devices
  int scd_present, scd_running; int64_t scd_start, scd_taken;
  int sps_present, sps_state, sps_iface; int64_t sps_start, sps_taken, sps_iface_t, sps_clean_until;
  uint32_t led_rgb;
  int epd_saving;
  // scenario
  Event ev[1024]; int n_ev, next_ev;
  Curve co2, pm;
  Nvs nvs[900];
  // statistics
  double mAs, mAs_on; int64_t on_ms, fan_ms;
  int boots, frames, cleanings, beeps, warnings, nvs_writes, nvs_peak, readings_hint;
  char out[256];
};
static World* W;

// ---- child-only state
static void (*isr_fn[40])(void*);
static void* isr_arg[40];
static int wake_pin[40];
static uint64_t sleep_timer_us;
static esp_sleep_wakeup_cause_t last_wake = ESP_SLEEP_WAKEUP_UNDEFINED;
static bool epd_full = true;
extern char __start_rtcnoinit[], __stop_rtcnoinit[];

SerialT Serial;
GpioRegs GPIO;
M5Sim M5;
TwoWire Wire;

static void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char* fmt, ...) {
  printf("%9.1f s  # ", W->t / 1000.0);
  va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
  printf("\n"); fflush(stdout);
}
void SerialT::printf(const char* fmt, ...) {
  ::printf("%9.1f s  | ", W->t / 1000.0);
  va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
  fflush(stdout);
}

static float curve(const Curve& c, int64_t t, float def) {
  if (!c.n) return def;
  if (t <= c.t[0]) return c.v[0];
  for (int i = 1; i < c.n; ++i) if (t <= c.t[i]) return c.v[i - 1] + (c.v[i] - c.v[i - 1]) * (float)(t - c.t[i - 1]) / (float)(c.t[i] - c.t[i - 1]);
  return c.v[c.n - 1];
}

// ---- power and energy -----------------------------------------------------------------
static bool supplied() {      // does anything keep the board's power switch closed?
  return W->usb || W->level[PIN_HOLD] || W->irq_flag || !W->level[PIN_KEY];
}
static void syncRegs() {
  GPIO.in = 0; GPIO.in1.data = 0;
  for (int p = 0; p < 32; ++p) if (W->level[p]) GPIO.in |= 1u << p;
  for (int p = 32; p < 40; ++p) if (W->level[p]) GPIO.in1.data |= 1u << (p - 32);
}
// Battery-side current in mA. Rough figures from the datasheets; the 5 V parts go through the boost converter (x1.5).
static double currentNow(bool cpu_sleeping) {
  double i = cpu_sleeping ? 2.5 : 48.0;
  i += W->scd_running ? 18.0 * 1.5 : 0.3;
  if (W->sps_present) i += (W->sps_state == SPS_MEAS ? (W->t < W->sps_clean_until ? 80.0 : 58.0) : (W->sps_state == SPS_IDLE ? 0.33 : 0.05)) * 1.5;
  double led = 7 * 0.8;
  led += 7 * (((W->led_rgb >> 16) & 255) + ((W->led_rgb >> 8) & 255) + (W->led_rgb & 255)) / 255.0 * 20.0;
  i += led * 1.5;
  return i;
}
static void leave(int kind) {
  memcpy(W->rtcmem, __start_rtcnoinit, (size_t)(__stop_rtcnoinit - __start_rtcnoinit));
  W->exit_kind = kind;
  fflush(stdout);
  _exit(0);
}
static void applyEvent(const Event& e, bool running) {
  if (e.kind == EV_PIN) {
    W->level[e.a] = e.b;
    if (running) { syncRegs(); if (isr_fn[e.a]) isr_fn[e.a](isr_arg[e.a]); }
  } else if (e.kind == EV_USB) {
    W->usb = e.a; say("cable %s", e.a ? "plugged in" : "pulled");
  } else if (e.kind == EV_SPS) {
    W->sps_present = e.a; W->sps_state = SPS_IDLE; say("particle sensor %s", e.a ? "connected" : "disconnected");
  } else if (e.kind == EV_SCD) {
    W->scd_present = e.a; W->scd_running = 0;
  }
}
// Lets `ms` of time pass with the firmware running (sleeping = false) or in light sleep. Returns true when a
// wake-up pin went low during a light sleep.
static bool advance(int64_t ms, bool sleeping) {
  int64_t until = W->t + ms;
  static int64_t die_at = -1;
  for (;;) {
    for (int p = 0; sleeping && p < 40; ++p) if (wake_pin[p] && !W->level[p]) return true;
    if (!supplied()) { if (die_at < 0) die_at = W->t + 120; } else die_at = -1;   // nothing holds the power switch: 0.12 s to live
    int64_t next = until;
    if (W->next_ev < W->n_ev && W->ev[W->next_ev].t < next) next = W->ev[W->next_ev].t;
    if (W->alarm_at >= 0 && W->alarm_at > W->t && W->alarm_at < next) next = W->alarm_at;
    if (die_at >= 0 && die_at < next) next = die_at;
    if (W->end < next) next = W->end;
    if (next < W->t) next = W->t;
    double i = currentNow(sleeping);
    W->mAs += i * (double)(next - W->t) / 1000.0;
    W->mAs_on += i * (double)(next - W->t) / 1000.0;
    W->on_ms += next - W->t;
    if (W->sps_state == SPS_MEAS && W->sps_present) W->fan_ms += next - W->t;
    W->t = next;
    if (W->t >= W->end) leave(EXIT_END);
    if (W->alarm_at >= 0 && W->t >= W->alarm_at) { W->alarm_at = -1; W->irq_flag = 1; W->level[PIN_RTC] = 0; }
    while (W->next_ev < W->n_ev && W->ev[W->next_ev].t <= W->t) applyEvent(W->ev[W->next_ev++], !sleeping);
    if (!supplied() && die_at >= 0 && W->t >= die_at) { say("power off (board was on for %.1f s)", (W->t - W->boot_t) / 1000.0); leave(EXIT_OFF); }
    if (W->t >= until) return false;
  }
}

// ---- Arduino core ---------------------------------------------------------------------
uint32_t millis() { return (uint32_t)(W->t - W->boot_t); }
void delay(uint32_t ms) { advance(ms, false); }
void pinMode(int pin, int mode) { if (mode == OUTPUT) W->driven[pin] = 1; }
int digitalRead(int pin) { return W->level[pin]; }
void digitalWrite(int pin, int level) {
  if (W->held[pin]) { W->pending[pin] = level; return; }
  W->level[pin] = level;
  W->pending[pin] = level;
}
void attachInterruptArg(int pin, void (*fn)(void*), void* arg, int) { isr_fn[pin] = fn; isr_arg[pin] = arg; }
void detachInterrupt(int pin) { isr_fn[pin] = nullptr; }

// ---- ESP-IDF --------------------------------------------------------------------------
void gpio_hold_en(gpio_num_t pin) { W->held[pin] = 1; W->pending[pin] = W->level[pin]; }
void gpio_hold_dis(gpio_num_t pin) {
  if (!W->held[pin]) return;
  W->held[pin] = 0;
  if (pin == PIN_LEDS && !W->driven[pin] && W->led_rgb) { say("WARNING: LED data line released while it is not driven and the LEDs are lit"); W->warnings++; }
  W->level[pin] = W->pending[pin];
}
void gpio_wakeup_enable(gpio_num_t pin, int) { wake_pin[pin] = 1; }
void gpio_wakeup_disable(gpio_num_t pin) { wake_pin[pin] = 0; }
void esp_sleep_enable_gpio_wakeup() {}
void esp_sleep_enable_timer_wakeup(uint64_t us) { sleep_timer_us = us; }
void esp_sleep_disable_wakeup_source(esp_sleep_wakeup_cause_t) {}
void esp_light_sleep_start() {
  bool by_pin = advance((int64_t)(sleep_timer_us / 1000), true);
  last_wake = by_pin ? ESP_SLEEP_WAKEUP_GPIO : ESP_SLEEP_WAKEUP_TIMER;
}
void esp_deep_sleep_start() {
  if (W->led_rgb && !W->held[PIN_LEDS] && (W->usb || W->irq_flag)) { say("WARNING: deep sleep with lit LEDs and a floating data line"); W->warnings++; }
  W->deep_ms = (int64_t)(sleep_timer_us / 1000);
  for (int p = 0; p < 40; ++p) if (!W->held[p] && (p == PIN_HOLD || p == PIN_TX || p == PIN_LEDS)) W->level[p] = 0;
  if (!W->held[PIN_HOLD]) W->level[PIN_HOLD] = 0;
  leave(EXIT_DEEP);
}
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return last_wake; }
esp_reset_reason_t esp_reset_reason() { return (esp_reset_reason_t)W->reset_reason; }

// ---- M5Unified ------------------------------------------------------------------------
void M5Sim::begin(const Config&) { W->epd_saving = 0; advance(260, false); }   // the panel is set up again at every start
void M5Sim::DisplayT::powerSaveOn() { W->epd_saving = 1; }
void M5Sim::DisplayT::powerSaveOff() { W->epd_saving = 0; }
void M5Sim::DisplayT::setEpdMode(epd_mode_t m) { epd_full = m == epd_mode_t::epd_quality; }
void M5Sim::DisplayT::drawBitmap(int, int, const uint8_t* bits, int w, int h, int, int) {
  char name[400];
  snprintf(name, sizeof(name), "%s/f%04d.pbm", W->out, W->frames);
  FILE* f = fopen(name, "wb");
  if (f) { fprintf(f, "P4\n%d %d\n", w, h); fwrite(bits, 1, (size_t)(w / 8 * h), f); fclose(f); }
  snprintf(name, sizeof(name), "%s/frames.txt", W->out);
  f = fopen(name, "a");
  if (f) { fprintf(f, "%d %.1f %s %06X\n", W->frames, W->t / 1000.0, epd_full ? "full" : "fast", (unsigned)W->led_rgb); fclose(f); }
  W->frames++;
}
void M5Sim::DisplayT::display() {
  if (W->epd_saving) { say("WARNING: screen refresh while the panel is in power-save"); W->warnings++; }
  W->mAs += 10.0 * (epd_full ? 0.9 : 0.3);
  advance(epd_full ? 900 : 300, false);
}
void M5Sim::SpeakerT::tone(int, int) { W->beeps++; }

static int64_t clockNow() { return W->clock_base_s + W->t / 1000; }
bool M5Sim::RtcT::getIRQstatus() { return W->irq_flag; }
void M5Sim::RtcT::disableIRQ() { W->alarm_at = -1; }
void M5Sim::RtcT::clearIRQ() { W->irq_flag = 0; W->level[PIN_RTC] = 1; }
bool M5Sim::RtcT::setTimerIRQ(uint32_t ms, uint32_t* applied) {
  uint32_t a = ms <= 255000 ? (ms / 1000) * 1000 : ((ms + 30000) / 60000) * 60000;   // the BM8563 counts seconds up to 255, then minutes
  if (applied) *applied = a;
  W->alarm_at = W->t + a;
  return true;
}
m5::rtc_datetime_t M5Sim::RtcT::getDateTime() {
  time_t s = (time_t)clockNow();
  struct tm tm;
  gmtime_r(&s, &tm);
  m5::rtc_datetime_t dt;
  dt.date.year = tm.tm_year + 1900; dt.date.month = tm.tm_mon + 1; dt.date.date = tm.tm_mday;
  dt.time.hours = tm.tm_hour; dt.time.minutes = tm.tm_min; dt.time.seconds = tm.tm_sec;
  return dt;
}
void M5Sim::RtcT::setDateTime(const m5::rtc_datetime_t& dt) {
  struct tm tm = {};
  tm.tm_year = dt.date.year - 1900; tm.tm_mon = dt.date.month - 1; tm.tm_mday = dt.date.date;
  tm.tm_hour = dt.time.hours; tm.tm_min = dt.time.minutes; tm.tm_sec = dt.time.seconds;
  W->clock_base_s = (int64_t)timegm(&tm) - W->t / 1000;
}
int M5Sim::PowerT::getBatteryVoltage() { return W->batt_mv; }

// ---- SPS30 on the internal I2C bus ------------------------------------------------------
static uint8_t i2c_addr; static bool i2c_read; static uint8_t tx[16]; static size_t tx_n; static uint8_t rx[64]; static size_t rx_n;
static uint8_t crc8(const uint8_t* d, size_t n) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < n; ++i) { crc ^= d[i]; for (int b = 0; b < 8; ++b) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1); }
  return crc;
}
static void putFloat(uint8_t* p, float f) {
  uint32_t u; memcpy(&u, &f, 4);
  p[0] = (uint8_t)(u >> 24); p[1] = (uint8_t)(u >> 16); p[2] = crc8(p, 2); p[3] = (uint8_t)(u >> 8); p[4] = (uint8_t)u; p[5] = crc8(p + 3, 2);
}
static bool spsCommand() {      // true = acknowledged
  if (i2c_addr != 0x69 || !W->sps_present) return false;
  if (tx_n < 2) return false;
  uint16_t cmd = (uint16_t)((tx[0] << 8) | tx[1]);
  if (W->sps_state == SPS_SLEEP) {
    bool iface = W->sps_iface && W->t - W->sps_iface_t < 100;
    W->sps_iface = 1; W->sps_iface_t = W->t;
    if (!iface || cmd != 0x1103) return false;
    W->sps_state = SPS_IDLE;
    return true;
  }
  rx_n = 0;
  switch (cmd) {
    case 0x1103: return true;
    case 0x0010:
      if (tx_n != 5 || tx[2] != 0x03 || crc8(tx + 2, 2) != tx[4] || W->sps_state == SPS_MEAS) return false;
      W->sps_state = SPS_MEAS; W->sps_start = W->t; W->sps_taken = 0;
      return true;
    case 0x0104: W->sps_state = SPS_IDLE; return true;
    case 0x1001: if (W->sps_state != SPS_IDLE) return false; W->sps_state = SPS_SLEEP; W->sps_iface = 0; return true;
    case 0x5607: if (W->sps_state != SPS_MEAS) return false; W->sps_clean_until = W->t + 10000; W->cleanings++; return true;
    case 0x0202: {
      bool ready = W->sps_state == SPS_MEAS && (W->t - W->sps_start) / 1000 > W->sps_taken;
      rx[0] = 0; rx[1] = ready; rx[2] = crc8(rx, 2); rx_n = 3;
      return true;
    }
    case 0x0300: {
      if (W->sps_state != SPS_MEAS) return false;
      W->sps_taken = (W->t - W->sps_start) / 1000;
      // the first seconds after the fan starts read high: that is why the firmware waits
      float pm = curve(W->pm, W->t, 5.0f) * (1.0f + 0.8f * expf(-(float)(W->t - W->sps_start) / 2500.0f));
      if (W->t < W->sps_clean_until) pm *= 3.0f;
      const float f[10] = {pm * 0.7f, pm, pm * 1.15f, pm * 1.25f, pm * 6, pm * 7, pm * 7.2f, pm * 7.3f, pm * 7.3f, 0.6f};
      for (int i = 0; i < 10; ++i) putFloat(rx + i * 6, f[i]);
      rx_n = 60;
      return true;
    }
    case 0xD100: rx[0] = 2; rx[1] = 2; rx[2] = crc8(rx, 2); rx_n = 3; return true;
    case 0xD206: memset(rx, 0, 6); rx[2] = crc8(rx, 2); rx[5] = crc8(rx + 3, 2); rx_n = 6; return true;
    default: return false;
  }
}
bool M5Sim::I2cT::start(uint8_t addr, bool read, uint32_t hz) {
  if (addr == 0x69 && hz > 100000) { say("WARNING: SPS30 addressed faster than 100 kHz"); W->warnings++; }
  i2c_addr = addr; i2c_read = read; tx_n = 0;
  return true;
}
bool M5Sim::I2cT::write(const uint8_t* d, size_t n) { for (size_t i = 0; i < n && tx_n < sizeof(tx); ++i) tx[tx_n++] = d[i]; return true; }
bool M5Sim::I2cT::read(uint8_t* d, size_t n, bool) {
  if (i2c_addr != 0x69 || !W->sps_present || W->sps_state == SPS_SLEEP || rx_n < n) { memset(d, 0xFF, n); return false; }
  memcpy(d, rx, n);
  return true;
}
bool M5Sim::I2cT::stop() {
  advance(1, false);
  if (i2c_read) return i2c_addr == 0x69 && W->sps_present && W->sps_state != SPS_SLEEP;
  return spsCommand();
}

// ---- SCD40 ------------------------------------------------------------------------------
static uint8_t wire_addr, wire_buf[4]; static int wire_n;
void TwoWire::beginTransmission(uint8_t addr) { wire_addr = addr; wire_n = 0; }
void TwoWire::write(uint8_t b) { if (wire_n < 4) wire_buf[wire_n++] = b; }
uint8_t TwoWire::endTransmission() {
  if (wire_addr != 0x62 || !W->scd_present) return 2;
  if (wire_n == 2 && wire_buf[0] == 0x3F && wire_buf[1] == 0x86) W->scd_running = 0;
  return 0;
}
bool SensirionI2cScd4x::present() { return W->scd_present; }
int16_t SensirionI2cScd4x::getDataReadyStatus(bool& ready) {
  advance(1, false);
  if (!present()) return -1;
  ready = W->scd_running && (W->t - W->scd_start) / 5000 > W->scd_taken;
  return 0;
}
int16_t SensirionI2cScd4x::stopPeriodicMeasurement() { if (!present()) return -1; W->scd_running = 0; advance(500, false); return 0; }
int16_t SensirionI2cScd4x::startPeriodicMeasurement() {
  if (!present()) return -1;
  if (W->scd_running) return 1;
  W->scd_running = 1; W->scd_start = W->t; W->scd_taken = 0;
  return 0;
}
int16_t SensirionI2cScd4x::setTemperatureOffset(float) { return !present() ? -1 : (W->scd_running ? 1 : 0); }
int16_t SensirionI2cScd4x::readMeasurement(uint16_t& co2, float& t, float& rh) {
  if (!present() || !W->scd_running) return -1;
  W->scd_taken = (W->t - W->scd_start) / 5000;
  co2 = (uint16_t)lroundf(curve(W->co2, W->t, 700.0f)); t = 21.4f; rh = 46.0f;
  return 0;
}
int16_t SensirionI2cScd4x::performForcedRecalibration(uint16_t, uint16_t& corr) { advance(400, false); corr = 0x8000 + 12; return present() ? 0 : -1; }

// ---- LED strip ------------------------------------------------------------------------
void Adafruit_NeoPixel::begin() { W->driven[pin_] = 1; }
void Adafruit_NeoPixel::show() {
  if (W->held[pin_]) { say("WARNING: LED data sent while the pin is latched"); W->warnings++; return; }
  if (set_ % n_) { say("WARNING: not every LED was set"); W->warnings++; }
  set_ = 0;
  W->led_rgb = rgb_;
}

// ---- flash store ------------------------------------------------------------------------
static Nvs* nvsFind(const char* key, bool create) {
  Nvs* free_slot = nullptr;
  for (Nvs& e : W->nvs) {
    if (e.used && !strcmp(e.key, key)) return &e;
    if (!e.used && !free_slot) free_slot = &e;
  }
  if (!create || !free_slot) return nullptr;
  memset(free_slot, 0, sizeof(Nvs));
  snprintf(free_slot->key, sizeof(free_slot->key), "%s", key);
  free_slot->used = 1;
  return free_slot;
}
static int nvsEntries() {       // entries the real store needs: 1 per number, 2 + len/32 per blob or string
  int n = 0;
  for (const Nvs& e : W->nvs) if (e.used) n += e.len <= 2 ? 1 : 2 + (e.len + 31) / 32;
  return n;
}
static size_t nvsPut(const char* key, const void* buf, size_t len) {
  if (strlen(key) > 15 || len > sizeof(Nvs::data)) { say("WARNING: flash key or value too long: %s", key); W->warnings++; return 0; }
  Nvs* e = nvsFind(key, true);
  if (!e) { say("WARNING: flash store full"); W->warnings++; return 0; }
  e->len = (uint16_t)len; memcpy(e->data, buf, len);
  W->nvs_writes += len <= 2 ? 1 : 2 + (int)(len + 31) / 32;
  int n = nvsEntries();
  if (n > W->nvs_peak) W->nvs_peak = n;
  return len;
}
bool Preferences::clear() { for (Nvs& e : W->nvs) e.used = 0; return true; }
size_t Preferences::getBytesLength(const char* key) { Nvs* e = nvsFind(key, false); return e ? e->len : 0; }
size_t Preferences::getBytes(const char* key, void* buf, size_t len) { Nvs* e = nvsFind(key, false); if (!e || e->len > len) return 0; memcpy(buf, e->data, e->len); return e->len; }
size_t Preferences::putBytes(const char* key, const void* buf, size_t len) { return nvsPut(key, buf, len); }
uint16_t Preferences::getUShort(const char* key, uint16_t def) { Nvs* e = nvsFind(key, false); uint16_t v = def; if (e && e->len == 2) memcpy(&v, e->data, 2); return v; }
size_t Preferences::putUShort(const char* key, uint16_t v) { return nvsPut(key, &v, 2); }
uint8_t Preferences::getUChar(const char* key, uint8_t def) { Nvs* e = nvsFind(key, false); return e && e->len == 1 ? e->data[0] : def; }
size_t Preferences::putUChar(const char* key, uint8_t v) { return nvsPut(key, &v, 1); }
size_t Preferences::getString(const char* key, char* buf, size_t len) { Nvs* e = nvsFind(key, false); if (!e || e->len > len) { if (len) buf[0] = 0; return 0; } memcpy(buf, e->data, e->len); return e->len; }
size_t Preferences::putString(const char* key, const char* v) { return nvsPut(key, v, strlen(v) + 1); }
bool Preferences::remove(const char* key) { Nvs* e = nvsFind(key, false); if (!e) return false; e->used = 0; W->nvs_writes++; return true; }
bool Preferences::isKey(const char* key) { return nvsFind(key, false) != nullptr; }

// ---- scenario -----------------------------------------------------------------------------
static void addEvent(int64_t t, int kind, int a, int b) {
  if (W->n_ev >= 1024) { fprintf(stderr, "too many events\n"); exit(2); }
  W->ev[W->n_ev++] = Event{t, kind, a, b};
}
static void addPress(int64_t t, int pin, int ms) { addEvent(t, EV_PIN, pin, 0); addEvent(t + ms, EV_PIN, pin, 1); }

// What firmware 1.7 left in the flash: its settings and state blobs and a few history bins.
static void preload17() {
  struct { uint16_t interval_s, alert_ppm; uint8_t sound, fahrenheit; int8_t trim; uint16_t frc; uint8_t night, off, version; } cfg = {600, 1200, 0, 0, 0, 425, 1, 27, 3};
  struct { uint32_t magic; struct { uint16_t co2; int16_t t; uint8_t rh; } last; uint32_t last_bin, cycles; uint16_t shown; uint8_t a, b, c, d, e; } st =
      {0x494E4B32, {812, 203, 51}, 0, 4321, 812, 0, 0, 0, 1, 0};
  int64_t minutes = (W->clock_base_s - 1735689600LL) / 60;     // since 2025-01-01, as the firmware counts
  st.last_bin = (uint32_t)(minutes / 5) - 1;
  nvsPut("cfg", &cfg, sizeof(cfg));
  nvsPut("st", &st, sizeof(st));
  for (int k = 0; k < 120; ++k) {
    char key[8]; snprintf(key, sizeof(key), "h%03d", (int)((st.last_bin - (uint32_t)k) % 288));
    uint16_t v = (uint16_t)(700 + 150 * sinf((float)k / 14.0f));
    nvsPut(key, &v, 2);
  }
  W->nvs_writes = 0;
}

static void loadScenario(const char* path) {
  FILE* f = fopen(path, "r");
  if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
  struct tm tm = {};
  tm.tm_year = 126; tm.tm_mon = 11; tm.tm_mday = 2; tm.tm_hour = 8;
  W->clock_base_s = (int64_t)timegm(&tm);
  W->batt_mv = 3950; W->scd_present = 1; W->sps_present = 1; W->end = 600000; W->alarm_at = -1;
  for (int p = 0; p < 40; ++p) W->level[p] = 1;
  W->level[PIN_HOLD] = 0; W->level[PIN_LEDS] = 0;
  char line[512];
  bool old = false;
  while (fgets(line, sizeof(line), f)) {
    char cmd[32] = "", arg[32] = ""; double a = 0, b = 0; int n = 0;
    if (line[0] == '#' || sscanf(line, "%31s%n", cmd, &n) < 1) continue;
    const char* rest = line + n;
    if (!strcmp(cmd, "usb")) W->usb = atoi(rest);
    else if (!strcmp(cmd, "batt")) W->batt_mv = atoi(rest);
    else if (!strcmp(cmd, "scd")) W->scd_present = atoi(rest);
    else if (!strcmp(cmd, "sps")) W->sps_present = atoi(rest);
    else if (!strcmp(cmd, "end")) W->end = (int64_t)(atof(rest) * 1000);
    else if (!strcmp(cmd, "clock")) { int h = 8, m = 0; sscanf(rest, "%d:%d", &h, &m); tm.tm_hour = h; tm.tm_min = m; W->clock_base_s = (int64_t)timegm(&tm); }
    else if (!strcmp(cmd, "from17")) old = true;
    else if (!strcmp(cmd, "co2") || !strcmp(cmd, "pm")) {
      Curve& c = cmd[0] == 'c' ? W->co2 : W->pm;
      int used = 0;
      while (c.n < 64 && sscanf(rest, "%lf %lf%n", &a, &b, &used) == 2) { c.t[c.n] = (int64_t)(a * 1000); c.v[c.n++] = (float)b; rest += used; }
    } else if (!strcmp(cmd, "at") && sscanf(rest, "%lf %31s", &a, arg) == 2) {
      int64_t t = (int64_t)(a * 1000);
      if (!strcmp(arg, "power")) addPress(t, PIN_KEY, 300);
      else if (!strcmp(arg, "hold")) addPress(t, PIN_KEY, 1500);
      else if (!strcmp(arg, "left")) addPress(t, PIN_UP, 90);
      else if (!strcmp(arg, "right")) addPress(t, PIN_DOWN, 90);
      else if (!strcmp(arg, "press")) addPress(t, PIN_PRESS, 110);
      else if (!strcmp(arg, "plug")) addEvent(t, EV_USB, 1, 0);
      else if (!strcmp(arg, "unplug")) addEvent(t, EV_USB, 0, 0);
      else if (!strcmp(arg, "sps_on")) addEvent(t, EV_SPS, 1, 0);
      else if (!strcmp(arg, "sps_off")) addEvent(t, EV_SPS, 0, 0);
      else if (!strcmp(arg, "scd_off")) addEvent(t, EV_SCD, 0, 0);
      else { fprintf(stderr, "unknown event %s\n", arg); exit(2); }
    } else { fprintf(stderr, "unknown line: %s", line); exit(2); }
  }
  fclose(f);
  for (int i = 1; i < W->n_ev; ++i) for (int j = i; j > 0 && W->ev[j].t < W->ev[j - 1].t; --j) { Event e = W->ev[j]; W->ev[j] = W->ev[j - 1]; W->ev[j - 1] = e; }
  if (old) preload17();
}

int main(int argc, char** argv) {
  if (argc < 3) { fprintf(stderr, "usage: sim <scenario> <output folder>\n"); return 2; }
  W = (World*)mmap(nullptr, sizeof(World), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  memset(W, 0, sizeof(World));
  snprintf(W->out, sizeof(W->out), "%s", argv[2]);
  loadScenario(argv[1]);
  W->reset_reason = ESP_RST_POWERON;
  bool on = false;
  int crashed = 0;
  while (W->t < W->end) {
    if (!on) {
      // The board is off. It comes on with the RTC alarm, the power key, or the cable.
      W->led_rgb = 0; W->scd_running = 0; W->sps_state = SPS_IDLE; W->sps_iface = 0;
      for (int p = 0; p < 40; ++p) { W->held[p] = 0; W->driven[p] = 0; }
      W->level[PIN_HOLD] = 0; W->level[PIN_LEDS] = 0; W->level[PIN_TX] = 1;
      int64_t t0 = W->t;
      for (;;) {
        if (W->usb || W->irq_flag || !W->level[PIN_KEY]) break;
        int64_t next = W->end;
        if (W->next_ev < W->n_ev && W->ev[W->next_ev].t < next) next = W->ev[W->next_ev].t;
        if (W->alarm_at >= 0 && W->alarm_at < next) next = W->alarm_at;
        if (next < W->t) next = W->t;
        W->t = next;
        if (W->t >= W->end) break;
        if (W->alarm_at >= 0 && W->t >= W->alarm_at) { W->alarm_at = -1; W->irq_flag = 1; W->level[PIN_RTC] = 0; }
        while (W->next_ev < W->n_ev && W->ev[W->next_ev].t <= W->t) { applyEvent(W->ev[W->next_ev++], false); if (!W->level[PIN_KEY] || W->usb) break; }
      }
      W->mAs += 0.006 * (double)(W->t - t0) / 1000.0;      // clock chip and leakage while off
      if (W->t >= W->end) break;
      W->reset_reason = ESP_RST_POWERON;
      memset(W->rtcmem, 0xA5, sizeof(W->rtcmem));
      printf("%9.1f s  # power on: %s\n", W->t / 1000.0, W->irq_flag ? "RTC alarm" : (!W->level[PIN_KEY] ? "power key" : "cable"));
    }
    W->boots++;
    W->boot_t = W->t;
    W->exit_kind = 0;
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
      memcpy(__start_rtcnoinit, W->rtcmem, (size_t)(__stop_rtcnoinit - __start_rtcnoinit));
      last_wake = (esp_sleep_wakeup_cause_t)W->wake_cause;
      syncRegs();
      setup();
      for (;;) loop();
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !W->exit_kind) { printf("%9.1f s  # FIRMWARE CRASHED (status %d)\n", W->t / 1000.0, status); crashed = 1; break; }
    W->wake_cause = ESP_SLEEP_WAKEUP_UNDEFINED;
    if (W->exit_kind == EXIT_END) break;
    if (W->exit_kind == EXIT_OFF) { on = false; continue; }
    // deep sleep: only a board that still has power comes back from it
    if (W->usb || W->irq_flag || !W->level[PIN_KEY]) {
      W->mAs += (0.5 + 7 * 0.8 * 1.5) * (double)W->deep_ms / 1000.0;
      W->t += W->deep_ms;
      for (int p = 0; p < 40; ++p) W->driven[p] = 0;
      W->scd_running = W->scd_running;   // the sensors keep their state: they never lost power
      W->reset_reason = ESP_RST_DEEPSLEEP; W->wake_cause = ESP_SLEEP_WAKEUP_TIMER;
      on = true;
    } else {
      printf("%9.1f s  # power off in the deep-sleep step\n", W->t / 1000.0);
      on = false;
    }
  }
  double hours = (double)W->t / 3600000.0;
  double avg = W->mAs / ((double)W->t / 1000.0);
  printf("\nSUMMARY\n");
  printf("simulated %.2f h, %d starts, %d screen refreshes, %d beeps, %d fan cleanings\n", hours, W->boots, W->frames, W->beeps, W->cleanings);
  printf("board on %.1f %% of the time, fan ran %.0f s\n", 100.0 * (double)W->on_ms / (double)W->t, W->fan_ms / 1000.0);
  printf("average current %.3f mA -> a 3400 mAh cell lasts about %.1f days (datasheet currents, an estimate)\n", avg, 3400.0 / avg / 24.0);
  printf("flash store: %d of 504 entries used at the peak, %.0f entries written per day\n", W->nvs_peak, W->nvs_writes / hours * 24.0);
  printf("light at the end: %06X\n", (unsigned)W->led_rgb);
  printf("warnings: %d%s\n", W->warnings, crashed ? ", CRASH" : "");
  return crashed || W->warnings ? 1 : 0;
}
