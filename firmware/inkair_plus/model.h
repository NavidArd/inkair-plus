// Ink Air Plus - data model shared by the firmware and the PC preview.
#pragma once
#include <stdint.h>

static const int HIST_BINS = 288;       // 24 h of 5-minute bins
static const int HIST_BIN_MIN = 5;

enum Screen : uint8_t { SCR_NOW, SCR_TREND, SCR_MENU, SCR_CALIBRATE, SCR_CLOCK, SCR_ABOUT, SCR_NO_SENSOR, SCR_LOW_BATT, SCR_TEMP,
                        SCR_AIR, SCR_PM, SCR_TREND_PM, SCR_LIGHT,     // Plus: home, particles, particles over 24 h, light settings
                        SCR_SPLASH,                                    // start-up frame with the Coffee Loop mark
                        SCR_ONLINE };                                  // start-up frame with the Coffee Loop mark

static const int PAGES = 5;                // the dial turns through: AIR, CO2, PARTICLES, 24 H CO2, 24 H PARTICLES

enum MenuItem : uint8_t { MI_BACK, MI_INTERVAL, MI_LIGHT, MI_ALERT, MI_SOUND, MI_UNITS, MI_TEMP_ADJ, MI_CALIBRATE, MI_FAN_CLEAN, MI_CLOCK, MI_ONLINE, MI_ABOUT, MI_COUNT };

struct Settings {
  uint16_t interval_s = 300;     // time between measurements
  uint16_t alert_ppm = 1400;     // 0 = off
  uint8_t sound = 1;
  uint8_t fahrenheit = 0;
  int8_t temp_trim_c10 = 0;      // extra display trim, 0.1 C steps
  uint16_t frc_target = 425;     // outdoor reference for fresh-air calibration
  uint8_t night_saver = 1;       // double the interval 23:00-07:00
  // The SCD40 warms itself while it measures and subtracts this offset (0.1 C). Readings are always taken
  // in short bursts, on battery and on USB alike, so one offset fits both. Settings > Adjust temp. sets it.
  uint8_t temp_off_c10 = 10;
  uint8_t light_mode = 1;        // 0 off, 1 on the cable only, 2 always (costs battery)
  uint8_t light_level = 3;       // 1..5
  uint8_t light_night = 1;       // dark from 23:00 to 07:00
  uint8_t version = 4;
};

struct Sample {
  uint16_t co2 = 0;              // ppm, 0 = none yet
  int16_t temp_c10 = 0;          // 0.1 C
  uint8_t rh = 0;                // %
  uint16_t pm1 = 0, pm25 = 0, pm4 = 0, pm10 = 0;   // ug/m3, rounded; pm_valid says whether they are real
  bool pm_valid = false;
};

struct View {
  Screen screen = SCR_NOW;
  Sample now;
  uint16_t hist[HIST_BINS] = {0};  // ppm per 5-min bin, 0 = no data
  uint16_t hist_head = 0;          // slot of the newest bin
  uint16_t hist_pm[HIST_BINS] = {0};   // PM2.5 + 1 per 5-min bin (so a clean 0 is not 'no data'), 0 = no data
  uint8_t page = 0;                // which of the PAGES is showing, for the dots in the header
  uint8_t pm_fan_secs = 0;         // > 0 while the particle sensor's fan runs before a reading
  uint8_t pm_fan_total = 16;
  bool pm_present = false;         // a particle sensor answered on this wake
  bool fan_cleaning = false;       // Settings > Clean fan now is running
  uint8_t light_field = 0;         // LIGHT screen: 0 mode, 1 brightness, 2 night
  uint16_t fan_hours = 0;          // particle sensor fan, hours run
  uint8_t fan_clean_days = 0;      // days since its last self-cleaning
  int8_t hour = -1, minute = 0;    // -1 = clock not set
  uint8_t batt_pct = 100;
  uint16_t batt_mv = 4100;
  bool usb = false;
  bool measuring = false;          // header activity dot (interactive sessions)
  Settings cfg;
  // menu / sub-screens
  uint8_t menu_sel = 0;
  uint8_t clock_field = 0;         // 0 hour, 1 minute
  int8_t edit_hour = 12, edit_minute = 0;
  int16_t edit_temp_c10 = 0;       // "Adjust temp.": the true temperature being dialled in
  // calibration
  uint8_t cal_stage = 0;           // 0 intro, 1 counting, 2 done, 3 failed
  uint16_t cal_secs_left = 0;
  int16_t cal_correction = 0;
  // about
  uint32_t cycles = 0;
  uint8_t temp_off_now_c10 = 0;    // offset in use, shown on the About screen
  uint8_t kept_on = 0;             // why the board stayed on after releasing its power hold: 0 not seen yet,
                                   // 1 USB, 2 the RTC line is low, 3 the power key is closed
  uint16_t off_quick = 0;          // power-offs that worked as soon as the hold was released
  uint16_t off_deep = 0;           // power-offs that needed the deep-sleep step
  char serial[16] = "";
  // online
  uint8_t online_field = 0;        // ONLINE screen: 0 upload on/off, 1 set up, 2 send a test, 3 back
  bool online_on = false;          // send each scheduled reading
  bool online_ready = false;       // Wi-Fi name and key are stored
  uint8_t online_last = 0;         // result of the last upload: 0 none yet, 1 sent, 2 no Wi-Fi, 3 server not reached, 4 refused
  uint8_t online_stage = 0;        // 0 the list, 1 set-up page open, 2 testing
  char online_ssid[33] = "";
  char online_ap[16] = "", online_ap_pw[12] = "";
};

const char* qualityWord(uint16_t co2);
int qualityLevel(uint16_t co2);       // 0..5
int pmLevel(uint16_t pm25);           // 0 good, 1 fair, 2 poor
int airLevel(const View& v);          // 0 good, 1 fair, 2 poor: the worse of CO2 and particles. This is what the light shows.
int trendPerHour(const View& v);      // ppm/h over the last 30 min, 0 if unknown
void drawScreen(class Canvas& c, const View& v);
