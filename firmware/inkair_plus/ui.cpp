// Ink Air Plus - every screen is drawn here, on the 1-bit canvas. No hardware calls.
#include <stdio.h>

#include "canvas.h"
#include "model.h"
#include "config.h"

#define DEG "\x7f"

// ---- air-quality wording ---------------------------------------------------------
int qualityLevel(uint16_t co2) {
  if (co2 < 600) return 0;
  if (co2 < 800) return 1;
  if (co2 < 1000) return 2;
  if (co2 < 1400) return 3;
  if (co2 < 2000) return 4;
  return 5;
}
const char* qualityWord(uint16_t co2) {
  static const char* const words[] = {"FRESH", "GOOD", "OK", "STUFFY", "POOR", "BAD"};
  return co2 ? words[qualityLevel(co2)] : "WAIT";
}

// Particles (PM2.5, ug/m3) and the overall verdict. The light shows airLevel(): green, amber, red.
int pmLevel(uint16_t pm25) { return pm25 < 12 ? 0 : (pm25 < 35 ? 1 : 2); }
int airLevel(const View& v) {
  int a = !v.now.co2 ? 0 : (v.now.co2 < 1000 ? 0 : (v.now.co2 < 1400 ? 1 : 2));
  int b = v.now.pm_valid ? pmLevel(v.now.pm25) : 0;
  return a > b ? a : b;
}
static const char* const AIR_WORDS[] = {"GOOD", "FAIR", "POOR"};

static uint16_t histAt(const uint16_t* h, const View& v, int back) {  // value `back` bins before the newest
  return h[(v.hist_head + HIST_BINS - (back % HIST_BINS)) % HIST_BINS];
}
static uint16_t histBack(const View& v, int back) { return histAt(v.hist, v, back); }

int trendPerHour(const View& v) {
  uint16_t a = histBack(v, 0), b = histBack(v, 6);  // 30 min apart
  if (!a) a = histBack(v, 1);                       // readings further apart than a slot leave empty slots
  if (!b) b = histBack(v, 7);
  if (!b) b = histBack(v, 5);
  if (!a || !b) return 0;
  return ((int)a - (int)b) * 2;
}

// ---- small parts -------------------------------------------------------------------
static void battery(Canvas& c, int x, int y, const View& v) {  // 24 x 12 incl. tip
  c.roundRect(x, y, 21, 12, 3, 1);
  c.fillRect(x + 21, y + 4, 2, 4);
  int w = (v.batt_pct * 15 + 50) / 100;
  if (v.batt_pct > 0 && w < 2) w = 2;
  c.fillRect(x + 3, y + 3, w, 6);
  if (v.usb) {  // bolt, knocked out of the fill
    c.fillTriangle(x + 12, y + 1, x + 7, y + 7, x + 11, y + 7, false);
    c.fillTriangle(x + 9, y + 11, x + 14, y + 5, x + 10, y + 5, false);
    c.line(x + 12, y + 2, x + 9, y + 6);
    c.line(x + 9, y + 6, x + 12, y + 6);
    c.line(x + 12, y + 6, x + 9, y + 10);
  }
}

static void header(Canvas& c, const View& v, const char* title, bool co2_label = false) {
  int x = 10;
  if (co2_label) {
    x = c.text(FONT_UI_S, x, 20, "CO", LEFT, true, 1);
    x = c.text(FONT_UI_S, x + 1, 24, "2");
    c.text(FONT_UI_S, x + 6, 20, "PPM", LEFT, true, 1);
  } else {
    c.text(FONT_UI_S, x, 20, title, LEFT, true, 1);
  }
  battery(c, 167, 9, v);
  if (v.screen == SCR_AIR || v.screen == SCR_NOW || v.screen == SCR_PM || v.screen == SCR_TREND || v.screen == SCR_TREND_PM) {
    for (int i = 0; i < PAGES; ++i) {   // which page the dial is on
      int cx = 114 + i * 9;
      if (i == v.page) c.fillCircle(cx, 15, 3); else { c.fillCircle(cx, 15, 2); c.fillCircle(cx, 15, 1, false); }
    }
  } else if (v.measuring) {             // activity dot. Not on the five pages: there it would read as a sixth page
    c.fillCircle(157, 15, 3);
  }
}

// "ug/m3" with a real micro sign and a raised 3; returns the x after it
static int unitUg(Canvas& c, int x, int y) {
  int x1 = c.text(FONT_UI_S, x, y, "u");
  c.vline(x + 1, y, 4);
  x1 = c.text(FONT_UI_S, x1, y, "g/m");
  return c.text(FONT_UI_S, x1 + 1, y - 4, "3");
}

static void arrow(Canvas& c, int x, int y, int dir) {  // 13x13 box, dir +1 up, 0 flat, -1 down
  if (dir > 0) {
    c.line(x + 1, y + 11, x + 10, y + 2, 2);
    c.fillTriangle(x + 12, y, x + 4, y, x + 12, y + 8);
  } else if (dir < 0) {
    c.line(x + 1, y + 1, x + 10, y + 10, 2);
    c.fillTriangle(x + 12, y + 12, x + 4, y + 12, x + 12, y + 4);
  } else {
    c.line(x, y + 6, x + 9, y + 6, 2);
    c.fillTriangle(x + 13, y + 6, x + 7, y, x + 7, y + 12);
  }
}

static int tempUnits(const View& v, int t_c10) { return v.cfg.fahrenheit ? t_c10 * 9 / 5 + 320 : t_c10; }

static void formatTemp(char* out, size_t n, const View& v) {
  int t = tempUnits(v, v.now.temp_c10 + v.cfg.temp_trim_c10);
  snprintf(out, n, "%s%d.%d" DEG "%c", t < 0 ? "-" : "", (t < 0 ? -t : t) / 10, (t < 0 ? -t : t) % 10, v.cfg.fahrenheit ? 'F' : 'C');
}

static const int GRAPH_BRIDGE_SLOTS = 2;   // up to 10 minutes without a reading is drawn as a continuous line

// Line graph of `count` newest bins inside (x, y, w, h); returns the y of `ref` ppm or -1.
static void graphH(Canvas& c, const View& v, const uint16_t* hist, int bias, int x, int y, int w, int h, int count, int lo, int hi, int thick, bool fill, bool dot = true) {
  int px = -1, py = -1, empty = 0;
  for (int i = 0; i < count; ++i) {
    uint16_t raw = histAt(hist, v, count - 1 - i);
    if (!raw) { if (++empty > GRAPH_BRIDGE_SLOTS) px = -1; continue; }   // short holes are bridged, long ones stay open
    int val = (int)raw - bias;
    empty = 0;
    int cx = x + (long)i * (w - 1) / (count - 1);
    int cl = val < lo ? lo : (val > hi ? hi : val);
    int cy = y + h - 1 - (long)(cl - lo) * (h - 1) / (hi - lo);
    if (fill) {
      int x_from = px < 0 ? cx : px + 1;
      for (int xx = x_from; xx <= cx; ++xx) {
        int yy = px < 0 ? cy : py + (long)(cy - py) * (xx - px) / (cx - px);
        for (int j = yy + 1; j < y + h; ++j) if (Canvas::shadeAt(xx, j, 1)) c.px(xx, j);
      }
    }
    if (px >= 0) c.line(px, py, cx, cy, thick); else c.fillRect(cx, cy, thick, thick);
    px = cx; py = cy;
  }
  if (dot && px >= 0 && histAt(hist, v, 0)) {  // emphasise the newest point
    c.fillCircle(px - 1, py, 4, false);
    c.fillCircle(px - 1, py, 3);
  }
}
static void graph(Canvas& c, const View& v, int x, int y, int w, int h, int count, int lo, int hi, int thick, bool fill) {
  graphH(c, v, v.hist, 0, x, y, w, h, count, lo, hi, thick, fill);
}

static void histRangeH(const View& v, const uint16_t* hist, int bias, int count, int& mn, int& mx, long& sum, int& n) {
  mn = 99999; mx = 0; sum = 0; n = 0;
  for (int i = 0; i < count; ++i) {
    uint16_t raw = histAt(hist, v, i);
    if (!raw) continue;
    int val = (int)raw - bias;
    if (val < mn) mn = val;
    if (val > mx) mx = val;
    sum += val; ++n;
  }
}
static void histRange(const View& v, int count, int& mn, int& mx, long& sum, int& n) {
  mn = 99999; mx = 0; sum = 0; n = 0;
  for (int i = 0; i < count; ++i) {
    uint16_t val = histBack(v, i);
    if (!val) continue;
    if (val < mn) mn = val;
    if (val > mx) mx = val;
    sum += val; ++n;
  }
}

// ---- screens -----------------------------------------------------------------------
static void screenNow(Canvas& c, const View& v) {
  header(c, v, nullptr, true);

  // hero number
  char num[8];
  if (!v.now.co2) {
    for (int i = 0; i < 3; ++i) c.fillRoundRect(52 + i * 36, 62, 24, 9, 4);
  } else {
    snprintf(num, sizeof(num), "%u", v.now.co2 > 9999 ? 9999 : v.now.co2);
    const Font& f = v.now.co2 < 1000 ? FONT_NUM_XL : FONT_NUM_L;
    c.text(f, 100, v.now.co2 < 1000 ? 105 : 102, num, CENTER, true, v.now.co2 < 1000 ? 1 : 0);
  }

  // status pill + trend
  const char* word = qualityWord(v.now.co2);
  int pw = Canvas::textWidth(FONT_UI_B, word, 1) + 22;
  if (qualityLevel(v.now.co2) >= 3 && v.now.co2) {
    c.fillRoundRect(10, 116, pw, 24, 12);
    c.text(FONT_UI_B, 21, 135, word, LEFT, false, 1);
  } else {
    c.roundRect(10, 116, pw, 24, 12, 2);
    c.text(FONT_UI_B, 21, 135, word, LEFT, true, 1);
  }
  int tr = trendPerHour(v);
  if (histBack(v, 0) && histBack(v, 6)) {
    char t[16];
    int mag = tr < 0 ? -tr : tr;
    snprintf(t, sizeof(t), "%s%d/h", tr > 0 ? "+" : (tr < 0 ? "-" : ""), mag);
    int tw = Canvas::textWidth(FONT_UI_M, t);
    c.text(FONT_UI_M, 190, 134, t, RIGHT);
    arrow(c, 190 - tw - 19, 122, mag < 40 ? 0 : (tr > 0 ? 1 : -1));
  }

  // 3-hour sparkline
  int mn, mx, n; long sum;
  histRange(v, 36, mn, mx, sum, n);
  int lo = 400, hi = 1000;
  if (n) {
    if (mn < lo) lo = mn / 100 * 100;
    if (mx > hi) hi = (mx + 199) / 200 * 200;
  }
  if (n > 1) {
    if (hi > 1000) c.hdots(10, 148 + 25 - (long)(1000 - lo) * 25 / (hi - lo), 180, 3);
    graph(c, v, 10, 148, 180, 26, 36, lo, hi, 2, true);
  } else {
    c.hdots(10, 173, 180, 3);
  }

  // footer: temperature, humidity, time of this reading
  c.hline(10, 179, 180);
  char s[16];
  if (v.now.co2) {
    formatTemp(s, sizeof(s), v);
    c.text(FONT_UI_M, 10, 196, s);
    snprintf(s, sizeof(s), "%u%%", v.now.rh);
    c.text(FONT_UI_M, 104, 196, s, CENTER);
  }
  if (v.hour >= 0) {
    snprintf(s, sizeof(s), "%02d:%02d", v.hour, v.minute);
    c.text(FONT_UI_M, 190, 196, s, RIGHT);
  }
}

// ---- Plus: home. One verdict, then CO2 and particles side by side with their last three hours.
// ---- Home. One grid: verdict on top, the two readings as big numbers with a three-step level meter, small footer.
// The verdict gets heavier as the air gets worse: plain word, boxed word, a black bar across the top.
static int causeText(Canvas& c, int x, int y, bool co2, bool pm, bool ink) {
  if (co2 && pm) return c.text(FONT_UI_M, x, y, "both", LEFT, ink);
  if (co2) { x = c.text(FONT_UI_M, x, y, "CO", LEFT, ink); x = c.text(FONT_UI_S, x + 1, y + 3, "2", LEFT, ink); }
  if (pm) x = c.text(FONT_UI_M, x, y, "PM2.5", LEFT, ink);
  return x;
}
static void homeRow(Canvas& c, const View& v, int y, bool co2, int lev) {
  if (co2) { int x = c.text(FONT_UI_M, 10, y + 20, "CO"); c.text(FONT_UI_S, x + 1, y + 24, "2"); }
  else c.text(FONT_UI_M, 10, y + 20, "PM2.5");
  bool have = co2 ? v.now.co2 != 0 : v.now.pm_valid;
  char num[8] = "";
  if (have) snprintf(num, sizeof(num), "%u", co2 ? (v.now.co2 > 9999 ? 9999 : v.now.co2) : (v.now.pm25 > 999 ? 999 : v.now.pm25));
  bool wide = have && 191 - Canvas::textWidth(FONT_NUM_H, num) < 58;       // a very wide number needs the meter's place
  if (wide) {
  } else if (!co2 && v.pm_fan_secs) {                            // the particle sensor is getting ready
    char s[16]; snprintf(s, sizeof(s), "fan %u s", v.pm_fan_secs);
    c.text(FONT_UI_S, 10, y + 48, s);
  } else {
    for (int i = 0; i < 3; ++i) {                                // level meter: blocks get taller
      int x = 10 + i * 15, h = 6 + i * 4, yb = y + 50;
      if (have && i <= lev) c.fillRect(x, yb - h, 12, h + 1);
      else { c.fillRect(x, yb - h, 12, h + 1); c.fillRect(x + 1, yb - h + 1, 10, h - 1, false); }
    }
  }
  if (have) {
    c.text(FONT_NUM_H, 191, y + 51, num, RIGHT);
  } else {
    for (int i = 0; i < 3; ++i) c.fillRoundRect(136 + i * 19, y + 28, 13, 6, 3);
  }
}
static void screenAir(Canvas& c, const View& v) {
  int lvl = airLevel(v);
  bool any = v.now.co2 || v.now.pm_valid;
  int a = !v.now.co2 ? 0 : (v.now.co2 < 1000 ? 0 : (v.now.co2 < 1400 ? 1 : 2));
  int b = v.now.pm_valid ? pmLevel(v.now.pm25) : 0;
  if (!any) lvl = 0;
  const char* word = any ? AIR_WORDS[lvl] : "WAIT";
  bool ink = lvl < 2;                                            // colour of the top row's text and dots
  int x = 10;
  if (lvl == 2) { c.fillRect(0, 0, 200, 41); x = c.text(FONT_UI_B, 10, 28, word, LEFT, false, 1) + 10; }
  else if (lvl == 1) {
    int w = Canvas::textWidth(FONT_UI_B, word, 1) + 14;
    c.fillRect(10, 7, w, 28); c.text(FONT_UI_B, 17, 28, word, LEFT, false, 1); x = 10 + w + 8;
  } else c.text(FONT_UI_B, 10, 28, word, LEFT, true, 1);
  if (lvl) causeText(c, x, 28, a == lvl, b == lvl, ink);
  for (int i = 0; i < PAGES; ++i) {                              // page dots, right
    int cx = 190 - (PAGES - 1 - i) * 9 - 3;
    if (i == v.page) c.fillCircle(cx, 20, 3, ink);
    else { c.fillCircle(cx, 20, 2, ink); c.fillCircle(cx, 20, 1, !ink); }
  }
  if (lvl < 2) c.hline(10, 41, 180);
  homeRow(c, v, 44, true, a);
  homeRow(c, v, 103, false, b);
  // footer: temperature, humidity, time, battery
  c.hline(10, 163, 180);
  char s[16];
  if (v.now.co2) {
    formatTemp(s, sizeof(s), v);
    c.text(FONT_UI_M, 10, 190, s);
    snprintf(s, sizeof(s), "%u%%", v.now.rh);
    c.text(FONT_UI_M, 74, 190, s);
  }
  if (v.hour >= 0) {
    snprintf(s, sizeof(s), "%02d:%02d", v.hour, v.minute);
    c.text(FONT_UI_M, 160, 190, s, RIGHT);
  }
  battery(c, 167, 179, v);
}

// ---- Plus: particles. Same layout as the CO2 page so the two read alike.
static void screenPm(Canvas& c, const View& v) {
  int hx = c.text(FONT_UI_S, 10, 20, "PM2.5", LEFT, true, 1);
  unitUg(c, hx + 6, 20);
  battery(c, 167, 9, v);
  for (int i = 0; i < PAGES; ++i) {
    int cx = 114 + i * 9;
    if (i == v.page) c.fillCircle(cx, 15, 3); else { c.fillCircle(cx, 15, 2); c.fillCircle(cx, 15, 1, false); }
  }
  char num[8];
  if (!v.now.pm_valid) {
    for (int i = 0; i < 3; ++i) c.fillRoundRect(52 + i * 36, 62, 24, 9, 4);
  } else {
    snprintf(num, sizeof(num), "%u", v.now.pm25 > 999 ? 999 : v.now.pm25);
    c.text(FONT_NUM_XL, 100, 105, num, CENTER, true, 1);
  }
  int lvl = pmLevel(v.now.pm25);
  const char* word = v.now.pm_valid ? AIR_WORDS[lvl] : "WAIT";
  int pw = Canvas::textWidth(FONT_UI_B, word, 1) + 22;
  if (lvl >= 1 && v.now.pm_valid) { c.fillRoundRect(10, 116, pw, 24, 12); c.text(FONT_UI_B, 21, 135, word, LEFT, false, 1); }
  else { c.roundRect(10, 116, pw, 24, 12, 2); c.text(FONT_UI_B, 21, 135, word, LEFT, true, 1); }
  uint16_t a = histAt(v.hist_pm, v, 0), b = histAt(v.hist_pm, v, 6);
  if (a && b) {
    int tr = ((int)a - (int)b) * 2, mag = tr < 0 ? -tr : tr;
    char t[16]; snprintf(t, sizeof(t), "%s%d/h", tr > 0 ? "+" : (tr < 0 ? "-" : ""), mag);
    int tw = Canvas::textWidth(FONT_UI_M, t);
    c.text(FONT_UI_M, 190, 134, t, RIGHT);
    arrow(c, 190 - tw - 19, 122, mag < 4 ? 0 : (tr > 0 ? 1 : -1));
  }
  int mn, mx, n; long sum;
  histRangeH(v, v.hist_pm, 1, 36, mn, mx, sum, n);
  int lo = 0, hi = 25;
  if (n && mx > hi) hi = (mx + 9) / 10 * 10;
  if (n > 1) {
    if (hi > 12) c.hdots(10, 148 + 25 - (long)12 * 25 / hi, 180, 3);
    graphH(c, v, v.hist_pm, 1, 10, 148, 180, 26, 36, lo, hi, 2, true);
  } else c.hdots(10, 173, 180, 3);
  // footer: the other three sizes the sensor reports
  c.hline(10, 179, 180);
  static const char* const lab[] = {"PM1", "PM4", "PM10"};
  uint16_t vals[] = {v.now.pm1, v.now.pm4, v.now.pm10};
  for (int k = 0; k < 3; ++k) {
    int x = 10 + k * 58 + (k == 2 ? 4 : 0);
    int x1 = c.text(FONT_UI_S, x, 195, lab[k], LEFT, true, 1);
    char s[8]; if (v.now.pm_valid) snprintf(s, sizeof(s), "%u", vals[k]); else snprintf(s, sizeof(s), "-");
    c.text(FONT_UI_M, x1 + 4, 196, s);
  }
}

static void screenTrendPm(Canvas& c, const View& v) {
  header(c, v, "24 H PM2.5");
  int mn, mx, n; long sum;
  histRangeH(v, v.hist_pm, 1, HIST_BINS, mn, mx, sum, n);
  const int gx = 36, gy = 34, gw = 154, gh = 100;
  int lo = 0, hi = 40;
  if (n) while (hi < mx) hi += 40;
  int step = hi <= 80 ? 20 : (hi <= 160 ? 40 : 80);
  for (int val = lo; val <= hi; val += step) {
    int yy = gy + gh - 1 - (long)(val - lo) * (gh - 1) / (hi - lo);
    if (val == lo) c.hline(gx, yy, gw); else c.hdots(gx, yy, gw, 3);
    char s[12]; snprintf(s, sizeof(s), "%d", val);
    c.text(FONT_UI_S, gx - 5, yy + 5, s, RIGHT);
  }
  for (int k = 0; k <= 4; ++k) c.vline(gx + (long)k * (gw - 1) / 4, gy + gh, 4);
  if (n > 1) graphH(c, v, v.hist_pm, 1, gx, gy, gw, gh, HIST_BINS, lo, hi, 2, true);
  else c.text(FONT_UI_M, gx + gw / 2, gy + gh / 2, "collecting data", CENTER);
  c.text(FONT_UI_S, gx, 152, "-24h");
  c.text(FONT_UI_S, gx + gw / 2, 152, "-12h", CENTER);
  c.text(FONT_UI_S, gx + gw, 152, "now", RIGHT);
  c.hline(10, 160, 180);
  static const char* const labels[] = {"MIN", "AVG", "MAX"};
  int vals[] = {n ? mn : 0, n ? (int)(sum / n) : 0, mx};
  for (int k = 0; k < 3; ++k) {
    int cx = 10 + k * 66;
    c.text(FONT_UI_S, cx, 175, labels[k], LEFT, true, 1);
    char s[12];
    if (n) snprintf(s, sizeof(s), "%d", vals[k]); else snprintf(s, sizeof(s), "-");
    c.text(FONT_UI_B, cx, 195, s);
  }
}

static void screenTrend(Canvas& c, const View& v) {
  header(c, v, "24 H CO2");
  int mn, mx, n; long sum;
  histRange(v, HIST_BINS, mn, mx, sum, n);
  const int gx = 36, gy = 34, gw = 154, gh = 100;
  int lo = 400, hi = 1200;
  if (n) {
    if (mn < lo) lo = mn / 200 * 200;
    while (hi < mx) hi += 400;
  }
  // grid + y labels
  int step = (hi - lo) <= 1200 ? 400 : ((hi - lo) <= 2400 ? 800 : 1600);
  for (int val = lo; val <= hi; val += step) {
    int yy = gy + gh - 1 - (long)(val - lo) * (gh - 1) / (hi - lo);
    if (val == lo) c.hline(gx, yy, gw); else c.hdots(gx, yy, gw, 3);
    char s[12]; snprintf(s, sizeof(s), "%d", val);
    c.text(FONT_UI_S, gx - 5, yy + 5, s, RIGHT);
  }
  for (int k = 0; k <= 4; ++k) c.vline(gx + (long)k * (gw - 1) / 4, gy + gh, 4);
  if (n > 1) graph(c, v, gx, gy, gw, gh, HIST_BINS, lo, hi, 2, true);
  else c.text(FONT_UI_M, gx + gw / 2, gy + gh / 2, "collecting data", CENTER);
  c.text(FONT_UI_S, gx, 152, "-24h");
  c.text(FONT_UI_S, gx + gw / 2, 152, "-12h", CENTER);
  c.text(FONT_UI_S, gx + gw, 152, "now", RIGHT);

  // stats
  c.hline(10, 160, 180);
  static const char* const labels[] = {"MIN", "AVG", "MAX"};
  int vals[] = {n ? mn : 0, n ? (int)(sum / n) : 0, mx};
  for (int k = 0; k < 3; ++k) {
    int cx = 10 + k * 66;
    c.text(FONT_UI_S, cx, 175, labels[k], LEFT, true, 1);
    char s[12];
    if (n) snprintf(s, sizeof(s), "%d", vals[k]); else snprintf(s, sizeof(s), "-");
    c.text(FONT_UI_B, cx, 195, s);
  }
}

static void menuValue(char* out, size_t n, const View& v, int item) {
  out[0] = 0;
  switch (item) {
    case MI_INTERVAL: snprintf(out, n, "%u min", v.cfg.interval_s / 60); break;
    case MI_LIGHT: snprintf(out, n, "%s", v.cfg.light_mode == 0 ? "off" : (v.cfg.light_mode == 1 ? "on cable" : "always")); break;
    case MI_ALERT: if (v.cfg.alert_ppm) snprintf(out, n, "%u", v.cfg.alert_ppm); else snprintf(out, n, "off"); break;
    case MI_SOUND: snprintf(out, n, "%s", v.cfg.sound ? "on" : "off"); break;
    case MI_ONLINE: snprintf(out, n, "%s", v.online_on ? "on" : "off"); break;
    case MI_UNITS: snprintf(out, n, DEG "%c", v.cfg.fahrenheit ? 'F' : 'C'); break;
    case MI_FAN_CLEAN: if (v.fan_cleaning) snprintf(out, n, "busy"); else if (!v.pm_present) snprintf(out, n, "n/a"); break;
    default: break;
  }
}

static void screenMenu(Canvas& c, const View& v) {
  header(c, v, "SETTINGS");
  static const char* const names[MI_COUNT] = {"Back", "Measure every", "Light", "Alert above", "Beeper", "Units", "Adjust temp.", "Calibrate CO2", "Clean fan now", "Set clock", "Online", "About"};
  const int ROWS = 9;                       // twelve items, nine fit: the list scrolls with the selection
  int top = v.menu_sel - (ROWS - 2); if (top < 0) top = 0; if (top > MI_COUNT - ROWS) top = MI_COUNT - ROWS;
  if (top > 0) c.fillTriangle(100, 23, 95, 27, 105, 27);
  for (int i = top; i < top + ROWS; ++i) {
    int y = 28 + (i - top) * 19;
    bool sel = i == v.menu_sel;
    if (sel) c.fillRoundRect(4, y, 192, 19, 6);
    c.text(FONT_UI_M, 12, y + 15, names[i], LEFT, !sel);
    char val[12];
    menuValue(val, sizeof(val), v, i);
    if (val[0]) c.text(FONT_UI_M, 188, y + 15, val, RIGHT, !sel);
    else if (i != MI_BACK) {  // chevron
      c.line(181, y + 5, 185, y + 9, 2, !sel);
      c.line(185, y + 9, 181, y + 13, 2, !sel);
    } else {
      c.line(187, y + 5, 183, y + 9, 2, !sel);
      c.line(183, y + 9, 187, y + 13, 2, !sel);
    }
  }
}

static void hint(Canvas& c, const char* a, const char* b);

// ---- Plus: light settings. A picture of the recess on top, three settings below.
static void screenLight(Canvas& c, const View& v) {
  header(c, v, "LIGHT");
  // the recess, filled as bright as it is set
  c.roundRect(22, 32, 156, 16, 8, 2);
  if (v.cfg.light_mode) {
    for (int k = 0; k < 7; ++k) {
      int cx = 37 + k * 21;
      int r = 1 + v.cfg.light_level;             // brighter = bigger dots
      c.fillCircle(cx, 40, r > 5 ? 5 : r);
    }
  } else c.hdots(34, 40, 132, 4);
  static const char* const rows[] = {"Mode", "Brightness", "At night"};
  for (int i = 0; i < 3; ++i) {
    int y = 62 + i * 30;
    bool sel = i == v.light_field;
    if (sel) c.fillRoundRect(4, y, 192, 26, 8);
    c.text(FONT_UI_M, 12, y + 19, rows[i], LEFT, !sel);
    if (i == 0) c.text(FONT_UI_B, 188, y + 19, v.cfg.light_mode == 0 ? "off" : (v.cfg.light_mode == 1 ? "on cable" : "always"), RIGHT, !sel);
    else if (i == 1) {
      for (int k = 0; k < 5; ++k) {
        int x = 118 + k * 14;
        if (k < v.cfg.light_level) c.fillRoundRect(x, y + 7, 10, 13, 3, !sel);
        else { c.fillRoundRect(x, y + 7, 10, 13, 3, !sel); c.fillRoundRect(x + 2, y + 9, 6, 9, 2, sel); }
      }
    } else c.text(FONT_UI_B, 188, y + 19, v.cfg.light_night ? "dark 23-07" : "stays on", RIGHT, !sel);
  }
  hint(c, "TURN  change     PRESS  next", v.cfg.light_mode == 2 ? "Always on costs battery" : "Colour follows the AIR verdict");
}

static void hint(Canvas& c, const char* a, const char* b) {
  c.hline(10, 160, 180);
  c.text(FONT_UI_S, 10, 177, a);
  if (b) c.text(FONT_UI_S, 10, 194, b);
}

// ---- Plus: online. Status on top, four rows; while the set-up page is open, the three steps to follow on a phone.
static void screenOnline(Canvas& c, const View& v) {
  if (v.online_stage == 1) {
    header(c, v, "ONLINE SET-UP");
    c.text(FONT_UI_S, 10, 40, "1  On your phone, join Wi-Fi");
    c.text(FONT_UI_B, 24, 60, v.online_ap);
    c.text(FONT_UI_S, 24, 77, "password");
    c.text(FONT_UI_B, 92, 78, v.online_ap_pw);
    c.text(FONT_UI_S, 10, 100, "2  Open this address");
    c.text(FONT_UI_B, 24, 120, "192.168.4.1");
    c.text(FONT_UI_S, 10, 142, "3  Enter your Wi-Fi and key");
    hint(c, "PRESS  cancel", "Closes itself after 5 min");
    return;
  }
  header(c, v, "ONLINE");
  char s[40];
  if (v.online_stage == 2) {
    c.text(FONT_UI_B, 100, 84, "Testing", CENTER);
    char nm[20]; snprintf(nm, sizeof(nm), "%.16s%s", v.online_ssid, strlen(v.online_ssid) > 16 ? ".." : "");
    c.text(FONT_UI_M, 100, 108, nm, CENTER);
    hint(c, "Joining Wi-Fi, sending a test", "Takes up to 20 seconds");
    return;
  }
  if (v.online_ready) snprintf(s, sizeof(s), "Wi-Fi  %.16s%s", v.online_ssid, strlen(v.online_ssid) > 16 ? ".." : "");
  else snprintf(s, sizeof(s), "Not set up yet");
  c.text(FONT_UI_M, 10, 41, s);
  static const char* const last[] = {"nothing sent yet", "sent", "Wi-Fi not found", "server not reached", "key refused"};
  snprintf(s, sizeof(s), "Last upload: %s", last[v.online_last < 5 ? v.online_last : 0]);
  c.text(FONT_UI_S, 10, 57, s);
  static const char* const rows[] = {"Upload", "Set up Wi-Fi", "Send a test", "Back"};
  for (int i = 0; i < 4; ++i) {
    int y = 64 + i * 24;
    bool sel = i == v.online_field;
    if (sel) c.fillRoundRect(4, y, 192, 22, 7);
    c.text(FONT_UI_M, 12, y + 16, rows[i], LEFT, !sel);
    if (i == 0) c.text(FONT_UI_B, 188, y + 16, v.online_on ? "on" : "off", RIGHT, !sel);
  }
  hint(c, "TURN  choose   PRESS  select", v.online_on ? "Sends every reading" : "ThingSpeak chart, over Wi-Fi");
}

static void screenCalibrate(Canvas& c, const View& v) {
  header(c, v, "CALIBRATE");
  char s[32];
  if (v.cal_stage == 0) {
    c.text(FONT_UI_B, 10, 52, "Fresh-air reference");
    c.text(FONT_UI_M, 10, 78, "Put me outdoors, in the");
    c.text(FONT_UI_M, 10, 99, "shade and away from");
    c.text(FONT_UI_M, 10, 120, "your breath. It takes");
    c.text(FONT_UI_M, 10, 141, "3 minutes.");
    hint(c, "PRESS  start", "TURN  cancel");
  } else if (v.cal_stage == 1) {
    snprintf(s, sizeof(s), "%u:%02u", v.cal_secs_left / 60, v.cal_secs_left % 60);
    c.text(FONT_NUM_M, 100, 92, s, CENTER);
    c.text(FONT_UI_M, 100, 122, "settling in fresh air", CENTER);
    if (v.now.co2) {
      snprintf(s, sizeof(s), "reading %u ppm", v.now.co2);
      c.text(FONT_UI_M, 100, 144, s, CENTER);
    }
    hint(c, "Keep me still.", "TURN  cancel");
  } else if (v.cal_stage == 2) {
    c.text(FONT_UI_B, 10, 60, "Calibrated");
    snprintf(s, sizeof(s), "Reference %u ppm", v.cfg.frc_target);
    c.text(FONT_UI_M, 10, 90, s);
    snprintf(s, sizeof(s), "Correction %+d ppm", v.cal_correction);
    c.text(FONT_UI_M, 10, 112, s);
    hint(c, "PRESS  done", nullptr);
  } else {
    c.text(FONT_UI_B, 10, 60, "Not calibrated");
    c.text(FONT_UI_M, 10, 90, "The sensor refused the");
    c.text(FONT_UI_M, 10, 112, "reference. Try again.");
    hint(c, "PRESS  back", nullptr);
  }
}

static void screenClock(Canvas& c, const View& v) {
  header(c, v, "SET CLOCK");
  char h[8], m[8];
  snprintf(h, sizeof(h), "%02d", v.edit_hour);
  snprintf(m, sizeof(m), "%02d", v.edit_minute);
  int wh = Canvas::textWidth(FONT_NUM_M, h), wc = Canvas::textWidth(FONT_NUM_M, ":"), wm = Canvas::textWidth(FONT_NUM_M, m);
  int x = 100 - (wh + wc + wm + 12) / 2;
  c.text(FONT_NUM_M, x, 104, h);
  c.text(FONT_NUM_M, x + wh + 6, 104, ":");
  c.text(FONT_NUM_M, x + wh + wc + 12, 104, m);
  int ux = v.clock_field == 0 ? x : x + wh + wc + 12, uw = v.clock_field == 0 ? wh : wm;
  c.fillRect(ux, 112, uw, 4);
  hint(c, "TURN  change", v.clock_field == 0 ? "PRESS  minutes" : "PRESS  save");
}

// "Adjust temp.": dial in the temperature a trusted thermometer shows; the firmware turns the difference
// into the sensor's self-heating offset for the way it is running right now (USB or battery).
static void screenTemp(Canvas& c, const View& v) {
  header(c, v, "TEMPERATURE");
  c.text(FONT_UI_M, 10, 47, "Turn until it matches a");
  c.text(FONT_UI_M, 10, 66, "thermometer you trust.");
  int t = tempUnits(v, v.edit_temp_c10), a = t < 0 ? -t : t;
  char whole[12], tenth[12], unit[4];
  snprintf(whole, sizeof(whole), "%d", a / 10);
  snprintf(tenth, sizeof(tenth), "%d", a % 10);
  snprintf(unit, sizeof(unit), DEG "%c", v.cfg.fahrenheit ? 'F' : 'C');
  int ww = Canvas::textWidth(FONT_NUM_M, whole), wt = Canvas::textWidth(FONT_NUM_M, tenth), wu = Canvas::textWidth(FONT_UI_B, unit);
  int total = (t < 0 ? 16 : 0) + ww + 13 + wt + 6 + wu, x = 100 - total / 2;
  if (t < 0) { c.fillRect(x, 101, 11, 4); x += 16; }
  c.text(FONT_NUM_M, x, 118, whole);
  c.fillRect(x + ww + 4, 113, 5, 5);                       // decimal point (the number font has digits only)
  c.text(FONT_NUM_M, x + ww + 13, 118, tenth);
  c.text(FONT_UI_B, x + ww + 13 + wt + 6, 100, unit);
  char now[20], s[40];
  View w = v; w.cfg.temp_trim_c10 = 0;
  formatTemp(now, sizeof(now), w);
  snprintf(s, sizeof(s), "Sensor reads %s", now);
  c.text(FONT_UI_M, 100, 147, s, CENTER);
  hint(c, "TURN  change", "PRESS  save");
}

// ---- Coffee Loop mark and wordmark. Both are pixel drawings (9 x 7 and 63 x 7 cells), taken cell for cell
// from the channel's SVG files, so they scale by whole pixels.
static const uint16_t BRAND_MARK[7] = {0xF8, 0x104, 0x117, 0x125, 0x147, 0x104, 0xF8};
static const uint64_t BRAND_WORD[7] = {0x38E7DF7DF040E39EULL, 0x4514104100411451ULL, 0x4114104100411451ULL, 0x41179E79E041145EULL, 0x4114104100411450ULL, 0x4514104100411450ULL, 0x38E4107DF07CE390ULL};
static void brandMark(Canvas& c, int x, int y, int cell) {
  for (int r = 0; r < 7; ++r) for (int k = 0; k < 9; ++k) if (BRAND_MARK[r] >> (8 - k) & 1) c.fillRect(x + k * cell, y + r * cell, cell, cell);
}
static void brandWord(Canvas& c, int x, int y, int cell) {
  for (int r = 0; r < 7; ++r) for (int k = 0; k < 63; ++k) if (BRAND_WORD[r] >> (62 - k) & 1) c.fillRect(x + k * cell, y + r * cell, cell, cell);
}

static void screenAbout(Canvas& c, const View& v) {
  header(c, v, "ABOUT");
  char s[40];
  c.text(FONT_UI_B, 10, 48, "Ink Air Plus  " FW_VERSION);
  brandWord(c, 10, 57, 2);
  brandMark(c, 163, 35, 3);
  static const char* const kept[] = {"Battery", "USB power", "On: RTC line", "On: power key"};
  snprintf(s, sizeof(s), "%s  %u.%02u V  %u%%", kept[v.kept_on & 3], v.batt_mv / 1000, (v.batt_mv % 1000) / 10, v.batt_pct);
  c.text(FONT_UI_M, 10, 92, s);
  snprintf(s, sizeof(s), "SCD40  temp. offset %u.%u", v.temp_off_now_c10 / 10, v.temp_off_now_c10 % 10);
  c.text(FONT_UI_M, 10, 111, s);
  if (v.pm_present || v.fan_hours) snprintf(s, sizeof(s), "SPS30  fan %u h", v.fan_hours);
  else snprintf(s, sizeof(s), "SPS30  not found");
  c.text(FONT_UI_M, 10, 130, s);
  snprintf(s, sizeof(s), "Readings  %lu", (unsigned long)v.cycles);
  c.text(FONT_UI_M, 10, 149, s);
  hint(c, "PRESS  back", "Hold dial at power-on: reset");
}

// Start-up frame, shown for a moment when the power button wakes the device.
static void screenSplash(Canvas& c, const View&) {
  brandMark(c, 46, 38, 12);                       // 108 x 84
  brandWord(c, 37, 142, 2);                       // 126 x 14
  c.text(FONT_UI_S, 100, 184, "Ink Air Plus", CENTER);
}

static void bigBattery(Canvas& c, int x, int y) {
  c.roundRect(x, y, 84, 44, 8, 4);
  c.fillRoundRect(x + 84, y + 13, 7, 18, 3);
  c.fillRect(x + 9, y + 9, 8, 26);
}

static void screenMessage(Canvas& c, const View& v) {
  if (v.screen == SCR_LOW_BATT) {
    bigBattery(c, 54, 52);
    c.text(FONT_UI_B, 100, 128, "Battery empty", CENTER);
    c.text(FONT_UI_M, 100, 152, "Plug in USB-C to charge", CENTER);
  } else {
    c.roundRect(72, 44, 56, 56, 10, 4);
    c.line(86, 58, 113, 85, 4);
    c.line(113, 58, 86, 85, 4);
    c.text(FONT_UI_B, 100, 128, "No sensor found", CENTER);
    c.text(FONT_UI_M, 100, 152, "Check the Grove cable", CENTER);
  }
}

void drawScreen(Canvas& c, const View& v) {
  c.clear();
  switch (v.screen) {
    case SCR_NOW: screenNow(c, v); break;
    case SCR_TREND: screenTrend(c, v); break;
    case SCR_MENU: screenMenu(c, v); break;
    case SCR_CALIBRATE: screenCalibrate(c, v); break;
    case SCR_CLOCK: screenClock(c, v); break;
    case SCR_ABOUT: screenAbout(c, v); break;
    case SCR_TEMP: screenTemp(c, v); break;
    case SCR_AIR: screenAir(c, v); break;
    case SCR_PM: screenPm(c, v); break;
    case SCR_TREND_PM: screenTrendPm(c, v); break;
    case SCR_LIGHT: screenLight(c, v); break;
    case SCR_ONLINE: screenOnline(c, v); break;
    case SCR_SPLASH: screenSplash(c, v); break;
    default: screenMessage(c, v); break;
  }
}
