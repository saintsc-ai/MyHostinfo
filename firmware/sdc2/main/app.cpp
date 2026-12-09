// hostinfo 화면(SDC2 = JUZIPi SD PRO, ESP32-C2) — ../display8266/src/main.cpp 의 SmallTV 판을 옮긴 것.
//
// 같은 것: 서버들이 UDP 4210 으로 뿌리는 HOST·LIST·GEO 줄, 5초마다 'DISPLAY <id>' 를 UDP 4211 로 알림, 서버 정보 8초 →
//   목록 쪽 6초 → 날씨·큰 시계 5초, Open-Meteo 날씨(키 없음, 평문 HTTP), 화면 뒤집기·본문 글자색·단색 배경, 설정 웹 양식.
// 다른 것(이 시계 사정):
//   - USB 가 전원 전용이라 시리얼 명령 없음 — 설정은 웹 양식 하나.
//   - Wi-Fi 는 순정 펌웨어가 저장한 것을 그대로 쓴다(양식에서 SSID 목록을 넣으면 그것을 돌아가며).
//   - 펌웨어 올리기는 순정으로 돌아간 뒤 순정 업데이트 화면에서(이 펌웨어엔 OTA 없음). 이미지 배경·mDNS 없음.
//   - 화면은 1.54" 240x240 하나뿐(화면 종류 고르기 없음).
#include <time.h>
#include <sys/socket.h>
#include <netdb.h>
#include <fcntl.h>
#include <errno.h>
#include "Arduino.h"
#include "lwip/sockets.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "main_api.h"
#include "tft.h"
#include "app.h"

#ifndef HOSTINFO_SERVERS
#define HOSTINFO_SERVERS ""   // 알림 보낼 서버 기본 목록(비움 = 브로드캐스트·배운 주소만)
#endif
static const char *DEFAULT_SERVERS = HOSTINFO_SERVERS;

static SemaphoreHandle_t hi_lock;
static volatile bool appReady;
bool hi_app_ready() { return appReady; }
struct Lock {
  Lock() { xSemaphoreTakeRecursive(hi_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGiveRecursive(hi_lock); }
};

static Tft tft;
static const int LINES = 9;
static const uint32_t STALE_MS = 20000, DARK_MS = 300000;
static int textSize = 2, lineH = 26, topY = 10, padX = 4, cornerX = 4;
static String field[LINES], shown[LINES];
static String clockStr, clockShown;
static int nFields = 0;
static uint32_t lastHost = 0;
static bool lit = false;

static void backlight(bool on) {
  lit = on;
  tft.backlight(on);
}

// --- 설정(NVS 이름공간 "hostinfo", 안전장치 값과 같은 곳) ---------------------------------
static uint8_t flip = 0;                 // 1 = 좌우, 2 = 상하, 3 = 둘 다
static bool fgSet = false;
static uint8_t bgMode = 0;               // 0 검정 · 1 단색
static uint16_t bgColor = 0x0000;
static uint16_t C_TEXT = ST77XX_WHITE;
static String cfgSsid, cfgShow, cfgServers, cfgGeo, cfgTz, cfgAuth, devId;
static bool passSet = false;

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
static bool parseHex6(String v, uint8_t &r, uint8_t &g, uint8_t &b) {
  v.trim();
  if (v.startsWith("#")) v = v.substring(1);
  if (v.length() != 6) return false;
  for (uint8_t i = 0; i < 6; i++) if (!isxdigit((uint8_t)v[i])) return false;
  long n = strtol(v.c_str(), nullptr, 16);
  r = n >> 16; g = (n >> 8) & 0xFF; b = n & 0xFF;
  return true;
}

static String nvStr(const char *k) {
  if (!hi_nvs_ok()) return String();
  char b[130];
  size_t n = sizeof b;
  return nvs_get_str(hi_nvs(), k, b, &n) == ESP_OK ? String(b) : String();
}
static void nvSetStr(const char *k, const String &v) {
  if (!hi_nvs_ok()) return;
  if (v.length()) nvs_set_str(hi_nvs(), k, v.c_str());
  else nvs_erase_key(hi_nvs(), k);
}
static uint32_t nvU32(const char *k, uint32_t def) {
  uint32_t v = def;
  if (hi_nvs_ok()) nvs_get_u32(hi_nvs(), k, &v);
  return v;
}

static void loadSettings() {
  cfgSsid = nvStr("ssid");
  passSet = nvStr("pass").length() > 0;
  cfgAuth = nvStr("auth");
  cfgShow = nvStr("show");
  if (!cfgShow.length()) cfgShow = "all";
  cfgServers = nvStr("servers");
  if (!cfgServers.length()) cfgServers = DEFAULT_SERVERS;   // 한 번도 저장 안 함 = 빌드 기본
  else if (cfgServers == "-") cfgServers = "";              // 저장했는데 비움 = 없음
  cfgGeo = nvStr("geo");
  cfgTz = nvStr("tz");
  if (!cfgTz.length()) cfgTz = "KST-9";
  flip = nvU32("flip", 0);
  if (flip > 3) flip = 0;
  uint32_t fg = nvU32("fg", 0);
  if (fg >> 24 == 1) { fgSet = true; C_TEXT = rgb565(fg >> 16, fg >> 8, fg); }
  uint32_t bg = nvU32("bg", 0);
  bgMode = (bg >> 24) == 1 ? 1 : 0;
  if (bgMode == 1) bgColor = rgb565(bg >> 16, bg >> 8, bg);
}

static void fillBg(int x, int y, int w, int h) { tft.fillRect(x, y, w, h, bgMode == 1 ? bgColor : ST77XX_BLACK); }

static void setupScreen() {
  tft.begin();
  tft.orient(2, flip & 1, flip & 2);   // 케이스에 화면이 거꾸로 붙어 있다(SmallTV 와 같음, sdc2-desk-clock: MADCTL 0)
  fillBg(0, 0, tft.width(), tft.height());
  tft.setTextWrap(false);
  for (auto &s : shown) s = "";
}

// --- 색깔 있게 그리기 (display8266 과 같음) -----------------------------------------------
static const uint16_t C_GREEN = 0x07E8, C_YELLOW = 0xFFE0, C_RED = 0xF8A2, C_GRAY = 0x8410,
                      C_DIM = 0x2104, C_SKY = 0x5D9F, C_HEAD = 0x1A6F, C_ORANGE = 0xFC60;

static uint16_t levelColor(int pct) { return pct < 60 ? C_GREEN : pct < 85 ? C_YELLOW : C_RED; }

static int pctOf(const String &s) {
  if (s.startsWith("RAM ")) {
    int sl = s.indexOf('/');
    float u = s.substring(4, sl).toFloat(), t = s.substring(sl + 1).toFloat();
    return t > 0 ? (int)(100 * u / t + 0.5) : -1;
  }
  int sp = s.indexOf(' '), pc = s.indexOf('%');
  return (sp > 0 && pc > sp) ? s.substring(sp + 1, pc).toInt() : -1;
}

static void text(int x, int y, const String &s, uint16_t color) {
  tft.setTextColor(color);
  tft.setCursor(x, y);
  tft.print(s);
}

static void fancy(int i, const String &s, bool stale) {
  if (shown[i] == s + (stale ? "~" : "")) return;
  shown[i] = s + (stale ? "~" : "");
  int y = topY + i * lineH, x = padX, w = tft.width();
  fillBg(0, y - 3, w, lineH);
  tft.setTextSize(textSize);
  int cw = 6 * textSize;
  if (!s.length()) return;
  if (i == 0) {
    tft.fillRoundRect(cornerX - 6, y - 3, w - 2 * (cornerX - 6), textSize * 8 + 6, 6, stale ? C_DIM : C_HEAD);
    int tab = s.indexOf('\t');
    text(cornerX, y, tab < 0 ? s : s.substring(0, tab), stale ? C_GRAY : C_TEXT);
    if (tab >= 0) {
      String r = s.substring(tab + 1);
      text(w - cornerX - cw * r.length(), y, r, stale ? C_GRAY : r.startsWith("!") ? C_RED : C_GREEN);
    }
    return;
  }
  if (stale) { text(x, y, s, C_GRAY); return; }
  bool cpu = s.startsWith("CPU ") || s.startsWith("GPU "), ram = s.startsWith("RAM "), disk = s.startsWith("DISK ");
  if (cpu || ram || disk) {
    int pct = pctOf(s);
    int sp = s.indexOf(' ');
    String label = s.substring(0, sp), rest = s.substring(sp), cnt;
    text(x, y, label, C_SKY);
    if (s.startsWith("CPU ") && rest.endsWith("t")) {
      int b = rest.lastIndexOf(' '), a = rest.lastIndexOf(' ', b - 1);
      if (a > 0 && rest.charAt(b - 1) == 'c') { cnt = rest.substring(a); rest = rest.substring(0, a); }
    }
    if (cnt.length()) text(x + (label.length() + rest.length()) * cw, y, cnt, C_GRAY);
    if (cpu && rest.indexOf("C") > 0) {
      int t = rest.indexOf(' ', rest.indexOf('%'));
      String load = rest.substring(0, t), tc = rest.substring(t);
      int deg = tc.toInt();
      text(x + label.length() * cw, y, load, levelColor(pct));
      text(x + (label.length() + load.length()) * cw, y, tc, deg < 60 ? C_GREEN : deg < 75 ? C_YELLOW : C_RED);
    } else {
      text(x + label.length() * cw, y, rest, C_TEXT);
    }
    if (pct >= 0) {
      int by = y + textSize * 8 + 2, bh = textSize == 2 ? 5 : 3, bw = w - 2 * x;
      tft.fillRect(x, by, bw, bh, C_DIM);
      tft.fillRect(x, by, bw * min(pct, 100) / 100, bh, levelColor(pct));
    }
    return;
  }
  if (s.startsWith("VM ")) {
    int sl = s.indexOf('/');
    int run = s.substring(3, sl).toInt(), all = s.substring(sl + 1).toInt();
    text(x, y, "VM", C_SKY);
    text(x + 2 * cw, y, s.substring(2), run == all ? C_GREEN : run ? C_YELLOW : C_RED);
    return;
  }
  if (s.startsWith("up ")) { text(x, y, s, C_GRAY); return; }
  if (i == 1) { text(x, y, s, C_ORANGE); return; }
  text(x, y, s, C_TEXT);
}

static bool ntpOk() { return time(nullptr) > 1700000000; }

static String nowClock(bool stale) {
  if (!stale && clockStr.length()) return clockStr;
  if (!ntpOk()) return "";
  time_t t = time(nullptr);
  struct tm tmv;
  localtime_r(&t, &tmv);
  char b[24];
  strftime(b, sizeof b, "%Y-%m-%d %a %H:%M", &tmv);
  return b;
}

static String ago(uint32_t s) {
  return s < 60 ? String(s) + "s" : s < 3600 ? String(s / 60) + "m" : String(s / 3600) + "h";
}

static void drawClock(int top, bool stale) {
  String clk = nowClock(stale);
  String gone = lastHost ? ago((millis() - lastHost) / 1000) : String("");
  String key = clk + (stale ? "~" + gone : "");
  if (key == clockShown) return;
  clockShown = key;
  int w = tft.width(), h = tft.height(), free = h - top - 6;
  fillBg(0, top, w, h - top);
  if (free < 20) return;
  tft.drawFastHLine(cornerX, top + 2, w - 2 * cornerX, C_DIM);
  String nodata = "no data " + gone;
  if (!clk.length()) {
    if (stale) {
      tft.setTextSize(2);
      text((w - 12 * nodata.length()) / 2, top + free / 2 - 4, nodata, C_RED);
    }
    return;
  }
  int sp = clk.lastIndexOf(' ');
  String hm = clk.substring(sp + 1), date = clk.substring(0, sp);
  int big = free >= 70 ? 5 : free >= 50 ? 4 : 3, small = free >= 50 ? 2 : 1;
  int bh = 8 * big, gap = 6, sh = 8 * small;
  int y0 = top + 4 + (free - bh - gap - sh) / 2;
  tft.setTextSize(big);
  text((w - 6 * big * hm.length()) / 2, y0, hm, C_YELLOW);
  tft.setTextSize(small);
  if (stale && lastHost) date = nodata;
  text((w - 6 * small * date.length()) / 2, y0 + bh + gap, date, stale && lastHost ? C_RED : C_SKY);
}

// --- 평문 HTTP GET(소켓 직접, HTTP/1.0 이라 chunked 없음) -----------------------------------
static String httpGet(const char *host, const String &path) {
  String body;
  struct addrinfo hints = {}, *res = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) return body;
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) { freeaddrinfo(res); return body; }
  struct timeval tv = {5, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
  int fl = fcntl(s, F_GETFL, 0);   // 연결은 5초 제한(블로킹 connect 는 훨씬 오래 걸릴 수 있다)
  fcntl(s, F_SETFL, fl | O_NONBLOCK);
  int rc = connect(s, res->ai_addr, res->ai_addrlen);
  freeaddrinfo(res);
  if (rc != 0 && errno == EINPROGRESS) {
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    int err = 0;
    socklen_t el = sizeof err;
    rc = (select(s + 1, nullptr, &w, nullptr, &tv) == 1 && getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && !err) ? 0 : -1;
  }
  fcntl(s, F_SETFL, fl);
  if (rc != 0) { close(s); return body; }
  String req = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\nUser-Agent: hostinfo\r\nConnection: close\r\n\r\n";
  if (send(s, req.c_str(), req.length(), 0) != (int)req.length()) { close(s); return body; }
  static char b[512];
  std::string all;
  int n;
  uint32_t t0 = millis();   // 조금씩 흘려 보내는 서버가 붙잡지 않게 전체 10초
  all.reserve(2048);
  while ((n = recv(s, b, sizeof b, 0)) > 0 && all.size() < 4096 && millis() - t0 < 10000) all.append(b, n);
  close(s);
  size_t hdr = all.find("\r\n\r\n");
  if (hdr == std::string::npos || (all.compare(0, 9, "HTTP/1.1 ") != 0 && all.compare(0, 9, "HTTP/1.0 ") != 0) ||
      all.compare(9, 3, "200") != 0) return body;
  return String(all.substr(hdr + 4));
}

// --- 날씨 ---------------------------------------------------------------------------------
struct Wx { float t = 0, tmin = 0, tmax = 0; int rh = -1, code = -1; bool day = true; uint32_t at = 0; };
static Wx wx;
static String wxLat, wxLon, wxCity, wxShown, hostGeo;
static uint32_t wxNext = 0;
static const uint32_t WX_EVERY = 600000, WX_RETRY = 60000, WX_MAX_AGE = 3 * 3600000UL;

static bool wxOk() { return wx.at && millis() - wx.at < WX_MAX_AGE; }

// 위도·경도는 서버(GEO 줄)·양식에서 온다 — 숫자로 읽어 다시 써서 요청 줄에 다른 글자(줄바꿈 등)가 못 들어가게.
static bool coord(String &v, float lim) {
  v.trim();
  if (!v.length() || v.length() > 12) return false;
  for (size_t i = 0; i < v.length(); i++)
    if (!(isDigit(v[i]) || v[i] == '.' || (i == 0 && v[i] == '-'))) return false;
  float f = v.toFloat();
  if (f < -lim || f > lim) return false;
  v = String(f, 3);
  return true;
}

static bool jnum(const String &s, int from, const char *key, float &out) {
  String k = String("\"") + key + "\":";
  int i = s.indexOf(k, from);
  if (i < 0) return false;
  i += k.length();
  if (s[i] == '[') i++;
  String v = s.substring(i, i + 12);
  if (!v.length() || !(isDigit(v[0]) || v[0] == '-')) return false;
  out = v.toFloat();
  return true;
}

// 잠금 없이 부른다(네트워크가 몇 초 걸린다) — 받은 값만 잠금 안에서 넣는다.
static void weatherTick() {
  String geo, lat, lon;
  {
    Lock l;
    if (cfgGeo == "off" || !hi_sta_ip()) return;
    if (wxNext && (int32_t)(millis() - wxNext) < 0) return;
    wxNext = millis() + WX_RETRY;
    geo = cfgGeo.length() ? cfgGeo : hostGeo;
    lat = wxLat;
    lon = wxLon;
  }
  String city;
  bool newLoc = !lat.length();
  if (newLoc) {
    if (geo.length()) {
      int a = geo.indexOf(','), b = geo.indexOf(',', a + 1);
      if (a < 0) return;
      lat = geo.substring(0, a);
      lon = b < 0 ? geo.substring(a + 1) : geo.substring(a + 1, b);
      city = b < 0 ? String("") : geo.substring(b + 1);
    } else {
      String r = httpGet("ip-api.com", "/json/?fields=status,lat,lon,city");
      float la, lo;
      if (r.indexOf("success") < 0 || !jnum(r, 0, "lat", la) || !jnum(r, 0, "lon", lo)) return;
      lat = String(la, 3);
      lon = String(lo, 3);
      int c = r.indexOf("\"city\":\"");
      if (c >= 0) { c += 8; city = r.substring(c, r.indexOf('"', c)); }
    }
    if (!coord(lat, 90) || !coord(lon, 180)) return;
    String c;   // 이름은 화면에만 — 보이는 글자만
    for (size_t i = 0; i < city.length() && c.length() < 24; i++) if ((uint8_t)city[i] >= 0x20 && city[i] != 0x7f) c += city[i];
    city = c;
    city.trim();
  }
  String r = httpGet("api.open-meteo.com", "/v1/forecast?latitude=" + lat + "&longitude=" + lon +
                     "&current=temperature_2m,relative_humidity_2m,weather_code,is_day"
                     "&daily=temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=1");
  int cur = r.indexOf("\"current\":{"), day = r.indexOf("\"daily\":{");
  float t, rh, code, isday, mx, mn;
  bool ok = cur >= 0 && day >= 0 && jnum(r, cur, "temperature_2m", t) && jnum(r, cur, "relative_humidity_2m", rh) &&
            jnum(r, cur, "weather_code", code) && jnum(r, cur, "is_day", isday) &&
            jnum(r, day, "temperature_2m_max", mx) && jnum(r, day, "temperature_2m_min", mn);
  Lock l;
  if (newLoc) { wxLat = lat; wxLon = lon; wxCity = city; }
  if (!ok) return;
  wx.t = t; wx.rh = (int)rh; wx.code = (int)code; wx.day = isday > 0.5; wx.tmax = mx; wx.tmin = mn;
  wx.at = millis();
  wxNext = millis() + WX_EVERY;
}

static int wxKind(int c) {
  if (c <= 0) return 0;
  if (c <= 2) return 1;
  if (c == 3) return 2;
  if (c == 45 || c == 48) return 3;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return 5;
  if (c >= 95) return 6;
  if (c >= 51) return 4;
  return 2;
}
static const char *WX_NAME[] = {"Clear", "Partly", "Cloudy", "Fog", "Rain", "Snow", "Storm"};

static void sun(int cx, int cy, int r) {
  for (int a = 0; a < 8; a++) {
    float an = a * PI / 4, c = cosf(an), s = sinf(an);
    for (int d = -1; d <= 1; d++)
      tft.drawLine(cx + c * (r + 4) + d * s, cy + s * (r + 4) - d * c, cx + c * (r + 9) + d * s, cy + s * (r + 9) - d * c, C_YELLOW);
  }
  tft.fillCircle(cx, cy, r, C_YELLOW);
}

static void moon(int cx, int cy, int r) {
  tft.fillCircle(cx, cy, r, C_YELLOW);
  tft.fillCircle(cx + r / 2, cy - r / 3, r - 1, bgMode == 1 ? bgColor : ST77XX_BLACK);
}

static void cloud(int x, int y, uint16_t c) {
  tft.fillCircle(x + 16, y + 18, 12, c);
  tft.fillCircle(x + 32, y + 13, 13, c);
  tft.fillCircle(x + 45, y + 21, 10, c);
  tft.fillRoundRect(x + 4, y + 18, 52, 14, 7, c);
}

static void wxIcon(int x, int y, int k, bool day) {
  const uint16_t LIGHT = 0xC618;
  switch (k) {
    case 0: if (day) sun(x + 32, y + 32, 14); else moon(x + 32, y + 32, 17); break;
    case 1:
      if (day) sun(x + 42, y + 20, 10); else moon(x + 44, y + 18, 12);
      cloud(x + 2, y + 26, ST77XX_WHITE);
      break;
    case 2: cloud(x + 12, y + 8, C_GRAY); cloud(x + 2, y + 22, LIGHT); break;
    case 3:
      for (int i = 0; i < 5; i++) tft.fillRoundRect(x + 4 + (i % 2) * 8, y + 10 + i * 10, 48, 5, 2, LIGHT);
      break;
    case 4:
      cloud(x + 4, y + 6, LIGHT);
      for (int i = 0; i < 4; i++)
        for (int d = 0; d < 2; d++) tft.drawLine(x + 16 + i * 11 + d, y + 44, x + 11 + i * 11 + d, y + 58, C_SKY);
      break;
    case 5:
      cloud(x + 4, y + 6, LIGHT);
      for (int i = 0; i < 4; i++) tft.fillCircle(x + 14 + i * 11, y + 47 + (i % 2) * 7, 3, ST77XX_WHITE);
      break;
    default:
      cloud(x + 4, y + 6, C_GRAY);
      tft.fillTriangle(x + 34, y + 36, x + 22, y + 52, x + 32, y + 52, C_YELLOW);
      tft.fillTriangle(x + 30, y + 50, x + 40, y + 50, x + 26, y + 64, C_YELLOW);
      break;
  }
}

static void drawWeather(bool stale) {
  String clk = nowClock(stale);
  bool ok = wxOk();
  String key = clk + "|" + String(ok ? wx.at : 0UL);
  if (key == wxShown) return;
  wxShown = key;
  int w = tft.width(), oy = (tft.height() - 240) / 2;
  fillBg(0, 0, tft.width(), tft.height());
  if (!ok) {
    if (!clk.length()) return;
    int sp = clk.lastIndexOf(' ');
    String hm = clk.substring(sp + 1), date = clk.substring(0, sp);
    tft.setTextSize(7);
    text((w - 42 * hm.length()) / 2, oy + 72, hm, C_YELLOW);
    tft.setTextSize(2);
    text((w - 12 * date.length()) / 2, oy + 146, date, C_TEXT);
    return;
  }
  tft.setTextSize(2);
  String city = wxCity.length() ? wxCity : String("Weather");
  if (city.length() > 19) city = city.substring(0, 19);
  text((w - 12 * city.length()) / 2, oy + 8, city, C_SKY);
  if (clk.length()) {
    int sp = clk.lastIndexOf(' ');
    String hm = clk.substring(sp + 1), date = clk.substring(0, sp);
    tft.setTextSize(6);
    text((w - 36 * hm.length()) / 2, oy + 34, hm, C_YELLOW);
    tft.setTextSize(2);
    text((w - 12 * date.length()) / 2, oy + 90, date, C_TEXT);
  }
  tft.drawFastHLine(8, oy + 116, w - 16, C_DIM);
  int k = wxKind(wx.code);
  wxIcon(8, oy + 126, k, wx.day);
  tft.setTextSize(2);
  int nx = 8 + (64 - 12 * (int)strlen(WX_NAME[k])) / 2;
  text(nx < 2 ? 2 : nx, oy + 198, WX_NAME[k], C_TEXT);
  String t = String(wx.t, 1);
  if (t.length() > 4) t = String(lroundf(wx.t));
  uint16_t tc = wx.t < 0 ? C_SKY : wx.t < 25 ? ST77XX_WHITE : wx.t < 30 ? C_ORANGE : C_RED;
  int rx = 92;
  tft.setTextSize(4);
  text(rx, oy + 128, t, tc);
  int ex = rx + 24 * t.length();
  tft.drawCircle(ex + 5, oy + 132, 4, tc);
  tft.drawCircle(ex + 5, oy + 132, 3, tc);
  text(ex + 12, oy + 128, "C", tc);
  tft.setTextSize(2);
  text(rx, oy + 172, "RH", C_SKY);
  text(rx + 36, oy + 172, String(wx.rh) + "%", C_TEXT);
  text(rx, oy + 198, String(lroundf(wx.tmin)) + "~" + String(lroundf(wx.tmax)) + "C", C_GRAY);
}

// --- 서버 목록 ------------------------------------------------------------------------------
static const int NET_MAX = 8, SLOTS = NET_MAX, MAX_PAGES = 4, UDP_PORT = 4210;
static const uint32_t HOST_MS = 8000, LIST_MS = 6000, WX_MS = 5000, LIST_TTL = 60000;
struct Host { String name, line, page[MAX_PAGES]; uint32_t at = 0, seq = 0, listAt = 0; uint8_t pages = 0; };
static Host hosts[SLOTS];

static String listShown;
static void drawList(int slot, int pg) {
  Host &h = hosts[slot];
  const String &p = h.page[pg];
  String key = String(slot) + ":" + String(pg) + ":" + p;
  if (key == listShown) return;
  listShown = key;
  int w = tft.width(), H = tft.height();
  fillBg(0, 0, tft.width(), tft.height());
  String part[3];
  int at = 0;
  for (int i = 0; i < 3; i++) {
    int b = p.indexOf('|', at);
    part[i] = b < 0 ? p.substring(at) : p.substring(at, b);
    at = b < 0 ? p.length() : b + 1;
  }
  String title = part[0];
  if (h.pages > 1) title += " " + String(pg + 1) + "/" + String((int)h.pages);
  shown[0] = "";
  tft.setTextSize(2);
  fancy(0, title + (part[1].length() ? "\t" + part[1] : String("")), false);
  int y = topY + 30;
  while (at < (int)p.length() && y + 22 <= H) {
    int b = p.indexOf('|', at);
    String row = b < 0 ? p.substring(at) : p.substring(at, b);
    at = b < 0 ? p.length() : b + 1;
    if (!row.length()) continue;
    if (row[0] == '#') {
      String g = row.substring(1);
      tft.setTextSize(1);
      text(8, y + 4, g, C_GRAY);
      tft.drawFastHLine(8 + 6 * g.length() + 4, y + 7, w - 6 - (8 + 6 * g.length() + 4), C_DIM);
      tft.setTextSize(2);
      y += 14;
      continue;
    }
    char st = row[0];
    int t1 = row.indexOf('~'), t2 = row.indexOf('~', t1 + 1);
    String name = row.substring(1, t1 < 0 ? row.length() : t1);
    String val = t1 < 0 ? String("") : row.substring(t1 + 1, t2 < 0 ? row.length() : t2);
    int mem = t2 < 0 || t2 + 1 >= (int)row.length() ? -1 : row.substring(t2 + 1).toInt();
    uint16_t col = st == 'g' ? C_GREEN : st == 'y' ? C_YELLOW : st == 'r' ? C_RED : C_GRAY;
    tft.fillCircle(10, y + 7, 4, col);
    int room = (w - 6 - 12 * (int)val.length() - 6 - 20) / 12;
    if ((int)name.length() > room) name = name.substring(0, room);
    text(20, y, name, st == 'o' ? C_GRAY : C_TEXT);
    text(w - 6 - 12 * val.length(), y, val, st == 'r' ? C_RED : val.endsWith("%") ? levelColor(val.toInt()) : C_GRAY);
    if (mem >= 0) {
      int bw = w - 26;
      tft.fillRect(20, y + 18, bw, 3, C_DIM);
      tft.fillRect(20, y + 18, bw * min(mem, 100) / 100, 3, C_SKY);
    }
    y += 26;
  }
}

static void draw(bool stale) {
  int rows = nFields ? nFields : 3;
  static int lastRows = -1;
  if (rows != lastRows) {
    lastRows = rows;
    fillBg(0, 0, tft.width(), tft.height());
    for (auto &x : shown) x = "";
    clockShown = "";
  }
  for (int i = 0; i < rows; i++) fancy(i, field[i], stale);
  drawClock(topY + rows * lineH, stale);
}

static String hostName(const String &s) {
  int bar = s.indexOf('|');
  return s.substring(5, bar < 0 ? s.length() : bar);
}

static int slotFor(const String &name, bool create) {
  int slot = -1, old = 0;
  for (int i = 0; i < NET_MAX; i++) {
    if (hosts[i].at && hosts[i].name == name) return i;
    if (!hosts[i].at && slot < 0) slot = i;
  }
  if (!create) return -1;
  if (slot < 0) {
    for (int i = 1; i < NET_MAX; i++) if (hosts[i].at < hosts[old].at) old = i;
    slot = old;
    hosts[slot].pages = 0;
  }
  return slot;
}

static bool heapOk() { return esp_get_free_heap_size() > 24000; }   // 모자라면 새 값을 버린다(abort 로 다시 켜지지 않게)

static void storeHost(int slot, const String &s) {
  if (!heapOk() && hosts[slot].name != hostName(s)) return;
  Host &h = hosts[slot];
  String name = hostName(s);
  if (h.name != name) h.pages = 0;
  h.name = name;
  h.line = s;
  h.at = millis();
  h.seq++;
  lastHost = millis();
  if (!lit) backlight(true);
}

static void storeList(int slot, const String &s) {
  if (slot < 0) return;
  Host &h = hosts[slot];
  int a = s.indexOf('|'), sl = s.indexOf('/', a), b = s.indexOf('|', a + 1);
  if (a < 0 || sl < 0 || b < 0) return;
  int k = s.substring(a + 1, sl).toInt(), n = s.substring(sl + 1, b).toInt();
  if (k < 1 || n < 1 || k > MAX_PAGES) return;
  if (n > MAX_PAGES) n = MAX_PAGES;
  if (!heapOk() && h.page[k - 1].length() < s.length()) return;
  h.pages = n;
  h.page[k - 1] = s.substring(b + 1);
  h.listAt = millis();
}

static void parseHost(const Host &h) {
  String rest = h.line.substring(5);
  int n = 0;
  clockStr = "";
  while (rest.length()) {
    int bar = rest.indexOf('|');
    String f = bar < 0 ? rest : rest.substring(0, bar);
    if (f.startsWith("@")) clockStr = f.substring(1);
    else if (n < LINES) field[n++] = f;
    if (bar < 0) break;
    rest = rest.substring(bar + 1);
  }
  nFields = n;
  for (int i = n; i < LINES; i++) field[i] = "";
  if (h.pages && h.page[0].length() && millis() - h.listAt < LIST_TTL) {
    const String &p = h.page[0];
    int b1 = p.indexOf('|'), b2 = p.indexOf('|', b1 + 1), b3 = p.indexOf('|', b2 + 1);
    String sum = (b2 >= 0) ? p.substring(b2 + 1, b3 < 0 ? p.length() : b3) : String("");
    if (sum.length() && n) field[0] += "\t" + sum;
  }
}

static void setHostGeo(String g) {
  g.trim();
  if (g.length() > 40 || g.indexOf(',') < 0 || g == hostGeo) return;
  hostGeo = g;
  if (!cfgGeo.length()) { wxLat = ""; wx.at = 0; wxNext = 0; }
}

// --- UDP(4210 받기, 4211 로 알리기) -----------------------------------------------------------
static int udpSock = -1;
static uint32_t learned[NET_MAX];   // 한 번 들은 서버 주소(브로드캐스트가 한 번만 닿아도 그 뒤 직접)
static uint8_t learnedN = 0;
static uint32_t rxCount = 0, rxAt = 0, annCount = 0, lastFrom = 0;
static String annTo;

static String ipStr(uint32_t a) {   // 첫 바이트가 아래 바이트(lwIP 순서)
  return String((unsigned)(a & 0xFF)) + "." + String((unsigned)((a >> 8) & 0xFF)) + "." +
         String((unsigned)((a >> 16) & 0xFF)) + "." + String((unsigned)(a >> 24));
}

static void learnFrom(uint32_t ip) {
  for (uint8_t i = 0; i < learnedN; i++) if (learned[i] == ip) return;
  if (learnedN < NET_MAX) { learned[learnedN++] = ip; return; }
  for (uint8_t i = 1; i < NET_MAX; i++) learned[i - 1] = learned[i];
  learned[NET_MAX - 1] = ip;
}

static void sendTo(uint32_t ip, const String &msg) {
  sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(4211);
  a.sin_addr.s_addr = ip;
  sendto(udpSock, msg.c_str(), msg.length(), 0, (sockaddr *)&a, sizeof a);
}

static void netReceive() {
  if (!hi_sta_ip()) return;
  if (udpSock < 0) {
    udpSock = socket(AF_INET, SOCK_DGRAM, 0);
    if (udpSock < 0) return;
    int one = 1;
    setsockopt(udpSock, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    fcntl(udpSock, F_SETFL, fcntl(udpSock, F_GETFL, 0) | O_NONBLOCK);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(UDP_PORT);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(udpSock, (sockaddr *)&a, sizeof a) != 0) { close(udpSock); udpSock = -1; return; }
  }
  static uint32_t lastAnn = 0;
  if (!lastAnn || millis() - lastAnn > 5000) {
    lastAnn = millis();
    annCount++;
    String msg = "DISPLAY " + devId + "\n", to;
    String l = cfgServers;
    while (l.length()) {
      int c = l.indexOf(',');
      String one = c < 0 ? l : l.substring(0, c);
      one.trim();
      in_addr ia;
      if (one.length() && inet_aton(one.c_str(), &ia)) { sendTo(ia.s_addr, msg); to += one + ","; }
      if (c < 0) break;
      l = l.substring(c + 1);
    }
    uint32_t bc = hi_ip() | ~hi_netmask();
    sendTo(bc, msg);
    sendTo(0xFFFFFFFFu, msg);
    to += ipStr(bc) + ",255.255.255.255";
    for (uint8_t i = 0; i < learnedN; i++) { sendTo(learned[i], msg); to += "," + ipStr(learned[i]); }
    annTo = to;
  }
  static char b[700];
  for (int k = 0; k < 6; k++) {
    sockaddr_in from = {};
    socklen_t fl = sizeof from;
    int len = recvfrom(udpSock, b, sizeof b - 1, 0, (sockaddr *)&from, &fl);
    if (len <= 0) return;
    b[len] = 0;
    String s(b);
    s.trim();
    if (s.startsWith("HOST ") || s.startsWith("LIST ")) {
      lastFrom = from.sin_addr.s_addr;
      learnFrom(lastFrom);
      rxCount++;
      rxAt = millis();
      hi_http_seen();   // 서버 값을 받았다 = 일을 한다('살아남음' 조건)
    }
    if (s.startsWith("HOST ")) storeHost(slotFor(hostName(s), true), s);
    else if (s.startsWith("LIST ")) storeList(slotFor(hostName(s), false), s);
    else if (s.startsWith("GEO ")) setHostGeo(s.substring(4));
  }
}

// --- 화면 순서 -------------------------------------------------------------------------------
enum { V_NONE, V_HOST, V_LIST, V_WX };
static int vKind = V_NONE, vSlot = -1, vPage = 0;
static uint32_t vSince = 0, vSeq = 0xFFFFFFFF;

static bool alive(int i) { return hosts[i].at && millis() - hosts[i].at < STALE_MS; }
static bool candidate(int i) { return alive(i) && (cfgShow == "all" || hosts[i].name == cfgShow); }
static int listPages(int i) { return (hosts[i].pages && millis() - hosts[i].listAt < LIST_TTL) ? hosts[i].pages : 0; }

static void setView(int k, int slot, int page) {
  vSince = millis();
  if (k == vKind && slot == vSlot && page == vPage) return;
  vKind = k; vSlot = slot; vPage = page;
  vSeq = 0xFFFFFFFF;
  fillBg(0, 0, tft.width(), tft.height());
  for (auto &x : shown) x = "";
  clockShown = wxShown = listShown = "";
}

static uint32_t ipHoldUntil = 0;
static void showIp() {
  String ip = ipStr(hi_ip());
  char ss[33];
  hi_ssid(ss, sizeof ss);
  backlight(true);
  fillBg(0, 0, tft.width(), tft.height());
  int y = topY;
  tft.setTextSize(textSize);
  text(padX, y, "Wi-Fi " + String(ss), C_GREEN); y += lineH * 3 / 2;
  int big = ip.length() * 18 <= tft.width() - 2 * padX ? 3 : textSize;
  tft.setTextSize(big);
  text(padX, y, ip, C_YELLOW); y += 8 * big + lineH / 2;
  tft.setTextSize(textSize);
  text(padX, y, "http://" + ip, C_TEXT); y += lineH;
  text(padX, y, devId, C_GRAY);
  ipHoldUntil = (millis() + 15000) | 1;
}
static void endIpHold() {
  ipHoldUntil = 0;
  fillBg(0, 0, tft.width(), tft.height());
  for (auto &x : shown) x = "";
  clockShown = wxShown = listShown = "";
  vSeq = 0xFFFFFFFF;
  if (vKind == V_NONE) draw(false);
}

static bool anyCandidate() {
  for (int i = 0; i < SLOTS; i++) if (candidate(i)) return true;
  return false;
}

static void schedule() {
  uint32_t now = millis();
  if (!anyCandidate()) {
    if (nowClock(true).length()) { if (vKind != V_WX) setView(V_WX, -1, 0); }
    else if (vSlot >= 0 && vKind != V_HOST) setView(V_HOST, vSlot, 0);
    return;
  }
  bool valid = (vKind == V_HOST && candidate(vSlot)) || (vKind == V_LIST && candidate(vSlot) && vPage < listPages(vSlot)) ||
               (vKind == V_WX && wxOk());
  uint32_t dur = vKind == V_HOST ? HOST_MS : vKind == V_LIST ? LIST_MS : WX_MS;
  if (valid && now - vSince < dur) return;
  if (valid && vKind == V_HOST && listPages(vSlot)) { setView(V_LIST, vSlot, 0); return; }
  if (valid && vKind == V_LIST && vPage + 1 < listPages(vSlot)) { setView(V_LIST, vSlot, vPage + 1); return; }
  int from = (vKind == V_HOST || vKind == V_LIST) ? vSlot : SLOTS;
  for (int i = from + 1; i < SLOTS; i++)
    if (candidate(i)) { setView(V_HOST, i, 0); return; }
  if (vKind != V_WX && wxOk() && nowClock(false).length()) { setView(V_WX, -1, 0); return; }
  for (int i = 0; i < SLOTS; i++)
    if (candidate(i)) { setView(V_HOST, i, 0); return; }
}

static void render() {
  bool stale = !anyCandidate();
  if (vKind == V_WX) { drawWeather(stale); return; }
  if (vKind == V_LIST && vSlot >= 0 && vPage < hosts[vSlot].pages) { drawList(vSlot, vPage); return; }
  if (vKind == V_HOST && vSlot >= 0) {
    if (hosts[vSlot].seq != vSeq) { vSeq = hosts[vSlot].seq; parseHost(hosts[vSlot]); }
    draw(stale);
  }
}

// --- 설정 웹 양식(web.cpp 가 부른다) ---------------------------------------------------------
static String esc(const String &v) {
  String r;
  for (size_t i = 0; i < v.length(); i++) {
    char c = v[i];
    if (c == '&') r += "&amp;"; else if (c == '<') r += "&lt;"; else if (c == '>') r += "&gt;";
    else if (c == '"') r += "&quot;"; else if (c == '\'') r += "&#39;"; else r += c;
  }
  return r;
}

static const char *PAGE_HEAD =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>hostinfo</title><style>body{font:16px sans-serif;margin:16px;max-width:420px}"
    "input,select{width:100%;padding:6px;margin:2px 0 10px;box-sizing:border-box}"
    ".h{font-size:13px;color:#666;margin:-4px 0 10px}</style>";
static const char *REVERT_FORM =
    "<hr><h4>순정 펌웨어로 돌아가기</h4><p class=h>시계에 원래 있던 펌웨어로 다시 켭니다(이 펌웨어는 지워지지 않음). "
    "펌웨어를 새로 올릴 때도 먼저 순정으로 돌아간 뒤 순정 업데이트 화면에서 올립니다. "
    "네트워크가 안 되면 전원을 꽂고 10초 안에 뽑기를 3번 하면 순정으로 돌아갑니다.</p>"
    "<form method=post action=/safety/revert onsubmit=\"return confirm('순정 펌웨어로 다시 켤까요?')\">";

String hi_page(bool fromAp) {
  Lock l;
  String h = PAGE_HEAD;
  h += "<h3>" + devId + "</h3>";
  if (fromAp) {   // 구조 AP 손님: 되돌리기만
    h += "<p>Wi-Fi 에 붙지 못해 구조 AP 가 떴습니다. 순정 펌웨어로 돌아가 거기서 Wi-Fi 를 다시 설정하세요.</p>";
    h += REVERT_FORM;
    if (cfgAuth.length()) h += "관리 비밀번호<input name=auth type=password>";
    h += "<button>순정으로 돌아가기</button></form>";
    return h;
  }
  char ss[33];
  hi_ssid(ss, sizeof ss);
  h += "<p>";
  h += hi_sta_ip() ? "Wi-Fi " + esc(ss) + " " + ipStr(hi_ip()) + " (" + String(hi_rssi()) + "dBm)" : String("Wi-Fi -");
  h += wxOk() ? "<br>weather " + String(wx.t, 1) + "C " + String(wx.rh) + "% " + esc(wxCity) : String("<br>weather -");
  h += "<br>net: 받은 줄 " + String(rxCount) +
       (lastFrom ? " · 마지막 " + ipStr(lastFrom) + " (" + ago((millis() - rxAt) / 1000) + " 전)" : String("")) +
       " · 알림 " + String(annCount) + "회 → " + esc(annTo);
  h += "<br>펌웨어: " + String(hi_kept() ? "자리 잡음" : "시험 중(남은 " + String(hi_trial_left_s()) + "초, 그 안에 일을 못 하면 순정으로)");
  h += "</p><form method=post action=/save autocomplete=off>";
  h += "SSID (쉼표로 최대 4개, 비우면 순정 펌웨어의 Wi-Fi)<input name=ssid value='" + esc(cfgSsid) + "'>";
  h += String("Wi-Fi 비밀번호 (비우면 그대로") + (passSet ? ", 저장돼 있음" : "") + ")<input name=pass type=password autocomplete=new-password>";
  h += "날씨 위치: 위도,경도[,이름] · 비우면 서버가 알려 준 곳 또는 IP 로 · off<input name=geo value='" + esc(cfgGeo) + "'>";
  h += "시간대 (POSIX, 예 KST-9 · CET-1CEST,M3.5.0,M10.5.0/3)<input name=tz value='" + esc(cfgTz) + "'>";
  h += "보일 서버 (all 또는 호스트 이름)<input name=show value='" + esc(cfgShow) + "'>";
  h += "알림 보낼 서버 주소 (쉼표, 비우면 브로드캐스트만)<input name=servers value='" +
       esc(cfgServers) + "'>";
  h += "화면 뒤집기 (투명·거울 케이스면 좌우)<select name=flip>";
  static const char *const fv[4] = {"-", "h", "v", "hv"}, *const fn[4] = {"안 함", "좌우", "상하", "좌우+상하"};
  for (int i = 0; i < 4; i++) h += String("<option value=") + fv[i] + (flip == i ? " selected>" : ">") + fn[i] + "</option>";
  h += "</select>";
  char fgHex[8], bgHex[8];
  snprintf(fgHex, sizeof fgHex, "#%02X%02X%02X", (C_TEXT >> 8) & 0xF8, (C_TEXT >> 3) & 0xFC, (C_TEXT << 3) & 0xF8);
  snprintf(bgHex, sizeof bgHex, "#%02X%02X%02X", (bgColor >> 8) & 0xF8, (bgColor >> 3) & 0xFC, (bgColor << 3) & 0xF8);
  h += String("<label><input type=checkbox name=fgon value=1 style='width:auto'") + (fgSet ? " checked" : "") +
       "> 본문 글자색 직접 고르기</label><input type=color name=fg value='" + fgHex + "' style='width:60px;height:34px'>"
       "<p class=h>흰색 본문만 바뀝니다. 사용률·온도·IP 색은 그대로.</p>";
  h += String("배경<select name=bgmode><option value=0") + (bgMode == 0 ? " selected" : "") + ">검정</option><option value=1" +
       (bgMode == 1 ? " selected" : "") + ">단색</option></select><input type=color name=bgcolor value='" + bgHex +
       "' style='width:60px;height:34px'><p class=h>글자가 밝으니 어두운 색을 권합니다.</p>";
  h += String("관리 비밀번호 (저장·되돌리기 때 필요. 비우면 그대로, - 는 지움)") +
       "<input name=newauth type=password autocomplete=new-password>";
  if (cfgAuth.length()) h += "지금 관리 비밀번호 (저장하려면 필요)<input name=auth type=password>";
  h += "<button>저장하고 다시 켜기</button></form>";
  h += REVERT_FORM;
  if (cfgAuth.length()) h += "관리 비밀번호<input name=auth type=password>";
  h += "<button>순정으로 돌아가기</button></form><p class=h><a href=/safety/status>/safety/status</a></p>";
  return h;
}

bool hi_auth_ok(const String &given) {
  Lock l;
  if (!cfgAuth.length()) return true;
  if (given.length() != cfgAuth.length()) return false;
  uint8_t d = 0;   // 같은 시간으로 비교
  for (size_t i = 0; i < given.length(); i++) d |= uint8_t(given[i] ^ cfgAuth[i]);
  return d == 0;
}

String hi_save(const String (&k)[16], const String (&v)[16], int n) {
  auto get = [&](const char *name) {
    for (int i = 0; i < n; i++) if (k[i] == name) return v[i];
    return String();
  };
  if (!hi_auth_ok(get("auth"))) return "wrong password";
  String ssid = get("ssid"), pass = get("pass"), geo = get("geo"), tz = get("tz"), show = get("show"),
         srv = get("servers"), na = get("newauth");
  ssid.trim(); geo.trim(); tz.trim(); show.trim(); srv.trim();
  if (ssid.length() > 95 || pass.length() > 63 || geo.length() > 40 || tz.length() > 60 || show.length() > 31 ||
      srv.length() > 127 || na.length() > 63) return "too long";
  if (pass.length() && pass.length() < 8) return "Wi-Fi password: 8+ characters";
  Lock l;
  if (!hi_nvs_ok()) return "no storage";
  nvSetStr("ssid", ssid);
  if (pass.length()) nvSetStr("pass", pass);
  if (!ssid.length()) nvSetStr("pass", "");   // 순정 Wi-Fi 로 돌아가면 우리 비밀번호도 지운다
  nvSetStr("geo", geo);
  nvSetStr("tz", tz == "KST-9" ? String("") : tz);
  nvSetStr("show", show == "all" ? String("") : show);
  nvSetStr("servers", srv.length() ? srv : String("-"));
  if (na.length()) nvSetStr("auth", na == "-" ? String("") : na);
  String fl = get("flip");
  nvs_set_u32(hi_nvs(), "flip", fl == "h" ? 1 : fl == "v" ? 2 : fl == "hv" ? 3 : 0);
  uint8_t r, g, b;
  if (get("fgon") == "1" && parseHex6(get("fg"), r, g, b)) nvs_set_u32(hi_nvs(), "fg", 1u << 24 | r << 16 | g << 8 | b);
  else nvs_erase_key(hi_nvs(), "fg");
  if (get("bgmode") == "1" && parseHex6(get("bgcolor"), r, g, b)) nvs_set_u32(hi_nvs(), "bg", 1u << 24 | r << 16 | g << 8 | b);
  else nvs_erase_key(hi_nvs(), "bg");
  return nvs_commit(hi_nvs()) == ESP_OK ? String() : String("save failed");
}

// --- 작업 -----------------------------------------------------------------------------------
static void appTask(void *) {
  {
    Lock l;
    devId = hi_dev_id;
    loadSettings();
    appReady = true;
    setenv("TZ", cfgTz.c_str(), 1);
    tzset();
    setupScreen();
    backlight(true);
    field[0] = "hostinfo";
    field[1] = "waiting for Wi-Fi";
    field[2] = "SDC2";
    nFields = 3;
    draw(false);
  }
  bool sntpOn = false, wasUp = false;
  uint32_t lastTick = 0;
  for (;;) {
    {
      Lock l;
      bool up = hi_sta_ip();
      if (up && !sntpOn) {
        esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        sntpOn = esp_netif_sntp_init(&sc) == ESP_OK;
      }
      netReceive();
      if (up && !wasUp) {
        if (vKind == V_NONE) {
          field[0] = devId;
          field[1] = ipStr(hi_ip());
          field[2] = "waiting for host";
          for (int i = 3; i < LINES; i++) field[i] = "";
          nFields = 3;
        }
        showIp();
      }
      wasUp = up;
      uint32_t now = millis();
      if (ipHoldUntil && (int32_t)(now - ipHoldUntil) >= 0) endIpHold();
      if (!ipHoldUntil && now - lastTick > 200) {
        lastTick = now;
        schedule();
        render();
        bool clk = nowClock(true).length();
        if (lit && lastHost && now - lastHost > DARK_MS && !clk) backlight(false);
        if (!lit && (clk || anyCandidate())) backlight(true);
      }
    }
    delay(20);
  }
}

// 날씨는 따로(인터넷이 없으면 DNS 만으로 20초씩 걸려 화면·UDP 를 붙잡는다)
static void wxTask(void *) {
  while (!appReady) delay(200);
  for (;;) {
    weatherTick();
    delay(1000);
  }
}

extern "C" void hi_app_start(void) {
  hi_lock = xSemaphoreCreateRecursiveMutex();
  xTaskCreate(appTask, "hostinfo", 8192, nullptr, 4, nullptr);
  xTaskCreate(wxTask, "weather", 6144, nullptr, 3, nullptr);
}
