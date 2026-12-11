// Fake CoreInk for running src/main.cpp on a PC. One header stands in for the Arduino core, M5Unified,
// Preferences, the SCD4x library, Wire, the NeoPixel library and the ESP-IDF sleep/GPIO calls.
// The world behind it (clock, power, buttons, sensors, flash) lives in sim.cpp.
#pragma once
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Arduino core -------------------------------------------------------------------
#define IRAM_ATTR
#define RTC_NOINIT_ATTR __attribute__((section("rtcnoinit")))
#define LOW 0
#define HIGH 1
#define INPUT 0
#define OUTPUT 1
#define CHANGE 3
#define constrain(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
#define digitalPinToInterrupt(p) (p)
uint32_t millis();
void delay(uint32_t ms);
void pinMode(int pin, int mode);
int digitalRead(int pin);
void digitalWrite(int pin, int level);
void attachInterruptArg(int pin, void (*fn)(void*), void* arg, int mode);
void detachInterrupt(int pin);
inline void noInterrupts() {}
inline void interrupts() {}
struct SerialT {
  void printf(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
  void flush() {}
  void end() {}
  void begin(int) {}
};
extern SerialT Serial;
struct GpioRegs { uint32_t in; struct { uint32_t data; } in1; };
extern GpioRegs GPIO;

// ---- ESP-IDF ------------------------------------------------------------------------
typedef int gpio_num_t;
#define GPIO_NUM_1 1
enum { GPIO_INTR_LOW_LEVEL = 4 };
enum esp_sleep_wakeup_cause_t { ESP_SLEEP_WAKEUP_UNDEFINED, ESP_SLEEP_WAKEUP_ALL, ESP_SLEEP_WAKEUP_EXT0, ESP_SLEEP_WAKEUP_EXT1, ESP_SLEEP_WAKEUP_TIMER, ESP_SLEEP_WAKEUP_GPIO = 7 };
enum esp_reset_reason_t { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT };
void gpio_hold_en(gpio_num_t pin);
void gpio_hold_dis(gpio_num_t pin);
void gpio_wakeup_enable(gpio_num_t pin, int level);
void gpio_wakeup_disable(gpio_num_t pin);
void esp_sleep_enable_gpio_wakeup();
void esp_sleep_enable_timer_wakeup(uint64_t us);
void esp_sleep_disable_wakeup_source(esp_sleep_wakeup_cause_t);
void esp_light_sleep_start();
void esp_deep_sleep_start();
esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause();
esp_reset_reason_t esp_reset_reason();

// ---- M5Unified ----------------------------------------------------------------------
namespace m5 {
struct rtc_date_t { int year = 2000, month = 1, date = 1, weekDay = 0; };
struct rtc_time_t { int hours = 0, minutes = 0, seconds = 0; };
struct rtc_datetime_t { rtc_date_t date; rtc_time_t time; };
}
enum class epd_mode_t { epd_quality, epd_fast };
#define TFT_BLACK 0x0000
#define TFT_WHITE 0xFFFF
struct M5Sim {
  struct Config {
    int serial_baudrate = 0; bool clear_display = true, disable_rtc_irq = true, internal_imu = true, internal_mic = true, internal_spk = true;
    int external_display_value = 0; int led_brightness = 0;
  };
  Config config() { return Config(); }
  void begin(const Config&);
  struct DisplayT {
    void setRotation(int) {}
    void setAutoDisplay(bool) {}
    void waitDisplay() {}
    void powerSaveOn();
    void powerSaveOff();
    void setEpdMode(epd_mode_t m);
    void startWrite() {}
    void endWrite() {}
    void drawBitmap(int x, int y, const uint8_t* bits, int w, int h, int fg, int bg);
    void display();
  } Display;
  struct SpeakerT {
    void setVolume(int) {}
    void tone(int hz, int ms);
    void stop() {}
  } Speaker;
  struct RtcT {
    bool getIRQstatus();
    void disableIRQ();
    void clearIRQ();
    bool setTimerIRQ(uint32_t ms, uint32_t* applied_ms);
    m5::rtc_datetime_t getDateTime();
    void setDateTime(const m5::rtc_datetime_t& dt);
    bool getVoltLow() { return false; }
  } Rtc;
  struct PowerT { int getBatteryVoltage(); } Power;
  struct I2cT {
    bool start(uint8_t addr, bool read, uint32_t hz);
    bool write(const uint8_t* d, size_t n);
    bool read(uint8_t* d, size_t n, bool last_nack);
    bool stop();
  } In_I2C;
};
extern M5Sim M5;

// ---- Preferences (flash key/value store) ----------------------------------------------
class Preferences {
 public:
  bool begin(const char*, bool) { return true; }
  void end() {}
  bool clear();
  size_t getBytesLength(const char* key);
  size_t getBytes(const char* key, void* buf, size_t len);
  size_t putBytes(const char* key, const void* buf, size_t len);
  uint16_t getUShort(const char* key, uint16_t def);
  size_t putUShort(const char* key, uint16_t v);
  uint8_t getUChar(const char* key, uint8_t def);
  size_t putUChar(const char* key, uint8_t v);
  size_t getString(const char* key, char* buf, size_t len);
  size_t putString(const char* key, const char* v);
  bool remove(const char* key);
  bool isKey(const char* key);
};

// ---- Wire + SCD4x library -------------------------------------------------------------
struct TwoWire {
  void begin(int, int, uint32_t) {}
  void beginTransmission(uint8_t addr);
  void write(uint8_t b);
  uint8_t endTransmission();
};
extern TwoWire Wire;
class SensirionI2cScd4x {
 public:
  void begin(TwoWire&, uint8_t) {}
  int16_t getDataReadyStatus(bool& ready);
  int16_t stopPeriodicMeasurement();
  int16_t startPeriodicMeasurement();
  int16_t setAutomaticSelfCalibrationEnabled(uint16_t) { return present() ? 0 : -1; }
  int16_t setSensorAltitude(uint16_t) { return present() ? 0 : -1; }
  int16_t persistSettings() { return present() ? 0 : -1; }
  int16_t getSerialNumber(uint64_t& sn) { sn = 0x1234ABCD5678ULL; return present() ? 0 : -1; }
  int16_t setTemperatureOffset(float c);
  int16_t readMeasurement(uint16_t& co2, float& t, float& rh);
  int16_t performForcedRecalibration(uint16_t target, uint16_t& corr);
 private:
  bool present();
};

// ---- NeoPixel library -----------------------------------------------------------------
#define NEO_GRB 0x52
#define NEO_KHZ800 0x0000
class Adafruit_NeoPixel {
 public:
  Adafruit_NeoPixel(int n, int pin, int) : n_(n), pin_(pin) {}
  void begin();
  void setPixelColor(int i, uint8_t r, uint8_t g, uint8_t b) { if (i == 0) rgb_ = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; ++set_; }
  void show();
 private:
  int n_, pin_, set_ = 0;
  uint32_t rgb_ = 0;
};
