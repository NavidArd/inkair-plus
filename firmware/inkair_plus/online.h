// Online: sends each scheduled reading to a ThingSpeak channel over Wi-Fi, and a set-up page served by the device itself.
// Wi-Fi is off except for the few seconds of an upload or while the set-up page is open.
#pragma once
#include <stdint.h>
#include <string.h>
#include "model.h"

struct OnlineCfg { char ssid[33] = ""; char pass[65] = ""; char key[24] = ""; };
enum OnlineResult : uint8_t { ON_NONE = 0, ON_OK, ON_NO_WIFI, ON_NO_SERVER, ON_REFUSED };

#define ONLINE_HOST "api.thingspeak.com"
#define ONLINE_WIFI_TIMEOUT_MS 12000
#define ONLINE_HTTP_TIMEOUT_MS 8000

static inline bool onlineReady(const OnlineCfg& c) { return c.ssid[0] && c.key[0]; }

#ifdef INKAIR_SIM
// ---------------------------------------------------------------- simulator: no radio
static inline OnlineResult onlineUpload(const OnlineCfg&, const Sample& s, uint16_t) { LOG("online: (sim) sent co2 %u", s.co2); return ON_OK; }
static inline void portalStart(char* ap, size_t an, char* pw, size_t pn) { snprintf(ap, an, "InkAir-Setup"); snprintf(pw, pn, "air-0000"); }
static inline bool portalLoop(OnlineCfg&) { return false; }
static inline void portalStop() {}
#else
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

static void onlineRadioOff() {
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
}

// Field 1 CO2 ppm, 2 temperature C, 3 humidity %, 4 PM1, 5 PM2.5, 6 PM4, 7 PM10 (ug/m3), 8 battery V.
static OnlineResult onlineUpload(const OnlineCfg& c, const Sample& s, uint16_t batt_mv) {
  if (!onlineReady(c)) return ON_NONE;
  uint32_t t0 = millis();
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(c.ssid, c.pass[0] ? c.pass : nullptr);
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < ONLINE_WIFI_TIMEOUT_MS) delay(50);
  if (WiFi.status() != WL_CONNECTED) { LOG("online: no Wi-Fi after %lu ms", (unsigned long)(millis() - t0)); onlineRadioOff(); return ON_NO_WIFI; }
  uint32_t t1 = millis();
  static char req[320];
  int n = snprintf(req, sizeof(req), "GET /update?api_key=%s", c.key);
  if (s.co2) n += snprintf(req + n, sizeof(req) - n, "&field1=%u&field2=%s%d.%d&field3=%u", s.co2, s.temp_c10 < 0 ? "-" : "", abs(s.temp_c10) / 10, abs(s.temp_c10) % 10, s.rh);
  if (s.pm_valid) n += snprintf(req + n, sizeof(req) - n, "&field4=%u&field5=%u&field6=%u&field7=%u", s.pm1, s.pm25, s.pm4, s.pm10);
  n += snprintf(req + n, sizeof(req) - n, "&field8=%u.%02u HTTP/1.0\r\nHost: " ONLINE_HOST "\r\nConnection: close\r\n\r\n", batt_mv / 1000, (batt_mv % 1000) / 10);
  OnlineResult res = ON_NO_SERVER;
  {
    WiFiClientSecure client;
    client.setInsecure();                              // the link is encrypted; the server's certificate is not checked
    client.setTimeout(ONLINE_HTTP_TIMEOUT_MS / 1000);
    if (client.connect(ONLINE_HOST, 443)) {
      client.print(req);
      static char buf[700]; size_t got = 0;
      uint32_t t2 = millis();
      while (millis() - t2 < ONLINE_HTTP_TIMEOUT_MS && got < sizeof(buf) - 1) {
        int a = client.available();
        if (a > 0) { int r = client.read((uint8_t*)buf + got, sizeof(buf) - 1 - got); if (r > 0) got += (size_t)r; }
        else if (!client.connected()) break;
        else delay(20);
      }
      buf[got] = 0;
      const char* body = strstr(buf, "\r\n\r\n");
      bool ok200 = strncmp(buf, "HTTP/1.", 7) == 0 && strstr(buf, " 200") == buf + 8;
      if (got) res = (ok200 && body && atol(body + 4) > 0) ? ON_OK : ON_REFUSED;   // the body is the entry number; 0 means not stored
      client.stop();
    }
  }
  LOG("online: %s (Wi-Fi %lu ms, request %lu ms)", res == ON_OK ? "sent" : (res == ON_REFUSED ? "refused by the server" : "server not reached"),
      (unsigned long)(t1 - t0), (unsigned long)(millis() - t1));
  onlineRadioOff();
  return res;
}

// ---------------------------------------------------------------- set-up page
static WebServer* portal_web = nullptr;
static DNSServer* portal_dns = nullptr;
static String portal_nets;
static OnlineCfg portal_cfg;
static bool portal_saved = false;

static String htmlEscape(const String& in) {
  String o;
  for (size_t i = 0; i < in.length(); ++i) {
    char ch = in[i];
    if (ch == '&') o += "&amp;"; else if (ch == '<') o += "&lt;"; else if (ch == '>') o += "&gt;"; else if (ch == '"') o += "&quot;"; else o += ch;
  }
  return o;
}

static void portalPage() {
  String h = F("<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Ink Air</title>"
               "<style>body{font:17px system-ui,sans-serif;background:#efe9dc;color:#17181b;margin:0;padding:22px;max-width:440px}h1{font-size:26px;margin:0 0 4px}"
               "label{display:block;margin:16px 0 5px;font-weight:600}input,select{width:100%;box-sizing:border-box;font:inherit;padding:11px;border:2px solid #17181b;border-radius:9px;background:#fff}"
               "button{margin-top:22px;width:100%;font:inherit;font-weight:700;padding:13px;border:0;border-radius:9px;background:#e8791a;color:#fff}p{color:#6d6a62;font-size:14px;margin:6px 0 0}</style></head><body>"
               "<h1>Ink Air online</h1><p>Sends each reading to your ThingSpeak channel.</p><form method=post action=/save>"
               "<label>Wi-Fi network</label><select name=n><option value=''>(type the name below)</option>");
  h += portal_nets;
  h += F("</select><label>or its name</label><input name=s maxlength=32 autocapitalize=off autocorrect=off>"
         "<label>Wi-Fi password</label><input name=p type=password maxlength=64>"
         "<label>ThingSpeak Write API Key</label><input name=k maxlength=20 autocapitalize=characters autocorrect=off>"
         "<p>ThingSpeak &gt; your channel &gt; API Keys. 2.4 GHz Wi-Fi only.</p><button>Save and test</button></form></body></html>");
  portal_web->send(200, "text/html", h);
}

static void portalSave() {
  String ssid = portal_web->arg("s"); ssid.trim();
  if (!ssid.length()) ssid = portal_web->arg("n");
  String key = portal_web->arg("k"), clean;
  for (size_t i = 0; i < key.length(); ++i) if (isalnum((unsigned char)key[i])) clean += key[i];
  if (!ssid.length() || !clean.length()) { portal_web->send(200, "text/html", F("<meta name=viewport content='width=device-width'><body style='font:17px system-ui;padding:22px'>The network name and the key are both needed. <a href=/>Back</a>")); return; }
  strlcpy(portal_cfg.ssid, ssid.c_str(), sizeof(portal_cfg.ssid));
  strlcpy(portal_cfg.pass, portal_web->arg("p").c_str(), sizeof(portal_cfg.pass));
  strlcpy(portal_cfg.key, clean.c_str(), sizeof(portal_cfg.key));
  portal_web->send(200, "text/html", F("<meta name=viewport content='width=device-width'><body style='font:17px system-ui;padding:22px;background:#efe9dc'><h2>Saved</h2>The device now tests the connection. Look at its screen."));
  portal_saved = true;
}

// Opens an access point with a small page. ap and pw receive its name and password for the screen.
static void portalStart(char* ap, size_t an, char* pw, size_t pn) {
  uint8_t mac[6]; WiFi.macAddress(mac);
  snprintf(ap, an, "InkAir-Setup");
  snprintf(pw, pn, "air-%02x%02x", mac[4], mac[5]);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  portal_nets = "";
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n && i < 15; ++i) {
    String s = htmlEscape(WiFi.SSID(i));
    if (s.length() && portal_nets.indexOf("'" + s + "'") < 0) portal_nets += "<option value='" + s + "'>" + s + "</option>";
  }
  WiFi.scanDelete();
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ap, pw);
  delay(150);
  portal_saved = false;
  portal_dns = new DNSServer(); portal_dns->start(53, "*", WiFi.softAPIP());
  portal_web = new WebServer(80);
  portal_web->on("/", HTTP_GET, portalPage);
  portal_web->on("/save", HTTP_POST, portalSave);
  portal_web->onNotFound([]() { portal_web->sendHeader("Location", "http://192.168.4.1/"); portal_web->send(302, "text/plain", ""); });
  portal_web->begin();
  LOG("online: set-up page open on access point %s", ap);
}
static bool portalLoop(OnlineCfg& out) {       // true once the form was saved
  if (!portal_web) return false;
  portal_dns->processNextRequest();
  portal_web->handleClient();
  if (portal_saved) { out = portal_cfg; return true; }
  return false;
}
static void portalStop() {
  if (!portal_web) return;
  delay(400);                                   // let the answer reach the phone
  portal_web->stop(); delete portal_web; portal_web = nullptr;
  portal_dns->stop(); delete portal_dns; portal_dns = nullptr;
  portal_nets = "";
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
}
#endif
