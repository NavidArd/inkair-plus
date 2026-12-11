// PC preview for the Plus UI: renders stills and animation frames with the exact drawing code.
//   g++ -std=c++17 -I inkair_plus -I tools/sim/inc -DINKAIR_SIM tools/preview_plus.cpp inkair_plus/ui.cpp inkair_plus/fonts.cpp -o /tmp/plus_preview && /tmp/plus_preview out_dir
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "canvas.h"
#include "model.h"

static std::string OUT;
static FILE* MAN;
static bool first_anim = true, first_frame = true;

static void save(const Canvas& c, const std::string& name) {
  FILE* f = fopen((OUT + "/" + name + ".pbm").c_str(), "wb");
  fprintf(f, "P4\n%d %d\n", Canvas::W, Canvas::H);
  fwrite(c.buf, 1, sizeof(c.buf), f);
  fclose(f);
}

static void fillHistory(View& v, int co2_now, int pm_now, bool cooked) {
  unsigned seed = 7;
  for (int i = 0; i < HIST_BINS; ++i) {
    double t = i / 12.0;  // hours, 24 = now
    double base = 520 + 60 * sin(t / 3.8);
    double bump = 620 * exp(-pow((t - 9.5) / 1.6, 2)) + 380 * exp(-pow((t - 15.0) / 1.1, 2)) + 260 * exp(-pow((t - 22.4) / 0.9, 2));
    seed = seed * 1103515245u + 12345u;
    double noise = (double)((seed >> 16) % 30) - 15.0;
    v.hist[i] = (uint16_t)(base + bump + noise);
    double pm = 5 + 2.0 * sin(t / 2.1) + ((seed >> 20) % 3);
    pm += 9 * exp(-pow((t - 7.6) / 0.35, 2));                       // toast in the morning
    if (cooked) pm += 82 * exp(-pow((t - 18.6) / 0.45, 2));          // frying in the evening
    v.hist_pm[i] = (uint16_t)(pm < 0 ? 0 : pm) + 1;
  }
  v.hist_head = HIST_BINS - 1;
  for (int k = 0; k < 7; ++k) { v.hist[HIST_BINS - 1 - k] = (uint16_t)(co2_now - k * 4); v.hist_pm[HIST_BINS - 1 - k] = (uint16_t)(pm_now + (k > 3 ? 1 : 0)) + 1; }
}

static void setNow(View& v, int co2, int pm) {
  v.now.co2 = co2; v.now.pm25 = pm; v.now.pm1 = pm * 7 / 10; v.now.pm4 = pm + (pm + 5) / 6; v.now.pm10 = pm + (pm + 2) / 4; v.now.pm_valid = true;
}
static void push(View& v, int co2, int pm) {     // a new 5-minute reading
  v.hist_head = (v.hist_head + 1) % HIST_BINS;
  v.hist[v.hist_head] = co2; v.hist_pm[v.hist_head] = pm + 1;
  setNow(v, co2, pm);
  v.minute += 5; if (v.minute >= 60) { v.minute -= 60; v.hour = (v.hour + 1) % 24; }
}

static View base() {
  View v;
  v.screen = SCR_AIR; v.page = 0;
  setNow(v, 742, 6); v.now.temp_c10 = 214; v.now.rh = 46; v.hour = 14; v.minute = 35; v.batt_pct = 78; v.batt_mv = 3980;
  v.cycles = 4812; v.fan_hours = 21; v.fan_clean_days = 3; v.pm_present = true; v.temp_off_now_c10 = 35;
  fillHistory(v, 742, 6, false);
  return v;
}

static void animBegin(const char* id, const char* title) {
  fprintf(MAN, "%s\n  {\"id\": \"%s\", \"title\": \"%s\", \"frames\": [", first_anim ? "" : ",", id, title);
  first_anim = false; first_frame = true;
}
static int frame_no = 0;
static std::string cur_id;
static void frame(const View& v, int ms, const char* caption) {
  Canvas c; drawScreen(c, v);
  char name[64]; snprintf(name, sizeof(name), "%s_%03d", cur_id.c_str(), frame_no++);
  save(c, name);
  int led = v.cfg.light_mode == 0 || !v.usb ? -1 : airLevel(v);
  if (v.cfg.light_mode == 2) led = airLevel(v);
  fprintf(MAN, "%s\n    {\"f\": \"%s\", \"ms\": %d, \"led\": %d, \"lvl\": %d, \"cap\": \"%s\"}", first_frame ? "" : ",", name, ms, led, v.cfg.light_level, caption);
  first_frame = false;
}
static void animEnd() { fprintf(MAN, "\n  ]}"); }
static void start(const char* id, const char* title) { cur_id = id; frame_no = 0; animBegin(id, title); }

int main(int argc, char** argv) {
  OUT = argc > 1 ? argv[1] : ".";
  Canvas c;
  // ---------------------------------------------------------------- stills
  View v = base();
  drawScreen(c, v); save(c, "air_good");
  { View w = base(); w.screen = SCR_NOW; w.page = 1; drawScreen(c, w); save(c, "co2"); }
  { View w = base(); w.screen = SCR_PM; w.page = 2; drawScreen(c, w); save(c, "pm_good"); }
  { View w = base(); w.screen = SCR_TREND; w.page = 3; drawScreen(c, w); save(c, "trend_co2"); }
  { View w = base(); fillHistory(w, 742, 6, true); w.hour = 23; w.minute = 5; w.screen = SCR_TREND_PM; w.page = 4; drawScreen(c, w); save(c, "trend_pm"); }
  { View w = base(); for (int k = 0; k < 10; ++k) push(w, 742 + k * 42, 6 + (k % 3)); w.hour = 15; w.minute = 25; drawScreen(c, w); save(c, "air_fair"); }
  { View w = base(); int pm[] = {9, 16, 28, 47, 72, 86}; int co[] = {760, 790, 830, 880, 930, 980}; w.hour = 18; w.minute = 0; for (int k = 0; k < 6; ++k) push(w, co[k], pm[k]); drawScreen(c, w); save(c, "air_poor");
    w.screen = SCR_PM; w.page = 2; drawScreen(c, w); save(c, "pm_poor"); }
  { View w; w.screen = SCR_AIR; w.hour = 9; w.minute = 2; w.batt_pct = 100; w.measuring = true; w.pm_fan_secs = 11; drawScreen(c, w); save(c, "air_first"); }
  { View w = base(); w.measuring = true; w.pm_fan_secs = 9; drawScreen(c, w); save(c, "air_fan"); }
  { View w = base(); w.screen = SCR_MENU; w.menu_sel = MI_LIGHT; drawScreen(c, w); save(c, "menu"); }
  { View w = base(); w.screen = SCR_LIGHT; w.light_field = 1; w.usb = true; drawScreen(c, w); save(c, "light"); }
  { View w = base(); w.screen = SCR_ABOUT; w.usb = true; w.kept_on = 1; drawScreen(c, w); save(c, "about"); }
  { View w = base(); w.screen = SCR_SPLASH; drawScreen(c, w); save(c, "splash"); }

  // ---------------------------------------------------------------- animations
  MAN = fopen((OUT + "/manifest.json").c_str(), "w");
  fprintf(MAN, "{\"anims\": [");

  start("pages", "Turn the dial");
  { View w = base(); w.usb = true;
    w.screen = SCR_AIR; w.page = 0; frame(w, 1900, "AIR: one verdict, both readings, three hours each");
    w.screen = SCR_NOW; w.page = 1; frame(w, 1700, "CO2: the page you have today");
    w.screen = SCR_PM; w.page = 2; frame(w, 1700, "Particles: PM2.5 large, PM1, PM4 and PM10 below");
    w.screen = SCR_TREND; w.page = 3; frame(w, 1700, "24 hours of CO2");
    fillHistory(w, 742, 6, true); w.screen = SCR_TREND_PM; w.page = 4; frame(w, 1900, "24 hours of particles: toast at 7, frying at 18:30");
  }
  animEnd();

  start("reading", "A reading comes in");
  { View w = base(); w.usb = true;
    frame(w, 1500, "Asleep. The screen keeps its picture without power");
    w.measuring = true;
    for (int s = 16; s >= 1; --s) { w.pm_fan_secs = s; char cap[80]; snprintf(cap, sizeof(cap), "Awake: the fan runs %d s before the particle reading", 16); frame(w, 190, cap); }
    w.pm_fan_secs = 0; w.measuring = false; push(w, 758, 7);
    frame(w, 2600, "New values, new point on both lines. Asleep again");
  }
  animEnd();

  start("cooking", "Someone starts frying");
  { View w = base(); w.usb = true; w.hour = 18; w.minute = 0;
    int pm[] = {6, 9, 16, 28, 47, 72, 86, 74, 55, 38, 26, 17, 11, 8};
    int co[] = {745, 760, 790, 830, 880, 930, 980, 1010, 1020, 1000, 960, 910, 860, 820};
    frame(w, 1500, "18:00, all clear. Light green");
    for (int k = 0; k < 14; ++k) {
      push(w, co[k], pm[k]);
      int lvl = airLevel(w);
      char cap[96]; snprintf(cap, sizeof(cap), "%02d:%02d  %s. Light %s", w.hour, w.minute, lvl == 0 ? "back to good" : (lvl == 1 ? "particles climbing" : "frying, window still shut"), lvl == 0 ? "green" : (lvl == 1 ? "amber" : "red"));
      frame(w, k == 13 ? 2200 : 800, cap);
    }
  }
  animEnd();

  start("light", "Set the light");
  { View w = base(); w.usb = true; w.screen = SCR_MENU;
    w.menu_sel = 0; frame(w, 900, "Press the dial: settings");
    w.menu_sel = 1; frame(w, 500, "Turn");
    w.menu_sel = 2; frame(w, 1100, "Light");
    w.screen = SCR_LIGHT; w.light_field = 0; frame(w, 1300, "Mode: off, on the cable only, or always");
    w.light_field = 1; frame(w, 900, "Brightness");
    w.cfg.light_level = 4; frame(w, 600, "Brighter");
    w.cfg.light_level = 5; frame(w, 900, "Brightest");
    w.cfg.light_level = 2; frame(w, 1100, "Dimmer for the bedroom");
    w.light_field = 2; frame(w, 1100, "Dark between 23:00 and 07:00");
    w.cfg.light_night = 0; frame(w, 1100, "Or always lit");
    w.cfg.light_night = 1; w.light_field = 0; w.cfg.light_mode = 2; frame(w, 1600, "Always: also on battery, with a warning");
  }
  animEnd();

  fprintf(MAN, "\n]}\n");
  fclose(MAN);
  return 0;
}
