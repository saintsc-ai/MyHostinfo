// 설정 웹(esp_http_server, 포트 80). 경로 하나(와일드카드)로 받아 아래에서 나눈다.
//  GET  /               설정 양식(구조 AP 손님에게는 되돌리기만)
//  POST /save           저장하고 다시 켬(관리 비밀번호를 넣었으면 그것이 필요)
//  GET  /safety/status  안전장치 상태(JSON)
//  POST /safety/revert  순정 펌웨어로 다시 켬(관리 비밀번호를 넣었으면 그것이 필요)
// 모든 요청은 Host 가 이 시계(주소·이름) 와 정확히 같아야 하고, Origin 이 있으면 'http://<Host>' 여야 한다
// — 다른 사이트의 페이지가 이 시계로 몰래 POST 하거나(CSRF) DNS 리바인딩으로 읽는 것을 막는다.
#include <string.h>
#include <sys/socket.h>
#include "Arduino.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "main_api.h"
#include "app.h"

static String ipText(uint32_t a) {
  return String((unsigned)(a & 0xFF)) + "." + String((unsigned)((a >> 8) & 0xFF)) + "." +
         String((unsigned)((a >> 16) & 0xFF)) + "." + String((unsigned)(a >> 24));
}

// 구조 AP(192.168.4.0/24) 손님인가. AP 가 떠 있는데 주소를 못 읽으면 손님으로 본다(닫힌 쪽으로).
static bool fromAp(httpd_req_t *r) {
  if (!hi_ap_up()) return false;
  sockaddr_in a = {};
  socklen_t n = sizeof a;
  if (getpeername(httpd_req_to_sockfd(r), (sockaddr *)&a, &n) != 0 || a.sin_family != AF_INET) return true;
  uint32_t ip = ntohl(a.sin_addr.s_addr);
  return (ip & 0xFFFFFF00u) == 0xC0A80400u;
}

static bool hostOk(const String &h) {
  String host = h;
  int c = host.indexOf(':');
  if (c >= 0) {
    if (host.substring(c + 1) != "80") return false;
    host = host.substring(0, c);
  }
  if (!host.length()) return false;
  uint32_t ip = hi_ip();
  if (ip && host == ipText(ip)) return true;
  if (hi_ap_up() && host == "192.168.4.1") return true;
  String id = hi_dev_id;
  return host == id || host == id + ".local";
}

static bool guard(httpd_req_t *r) {
  char h[64], o[80];
  if (httpd_req_get_hdr_value_str(r, "Host", h, sizeof h) != ESP_OK || !hostOk(h)) return false;
  esp_err_t eo = httpd_req_get_hdr_value_str(r, "Origin", o, sizeof o);
  if (eo == ESP_ERR_NOT_FOUND) return true;
  return eo == ESP_OK && String(o) == String("http://") + h;
}

static int hexv(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
static String urlDecode(const char *s, size_t n) {
  std::string r;
  for (size_t i = 0; i < n; i++) {
    if (s[i] == '+') r += ' ';
    else if (s[i] == '%' && i + 2 < n && hexv(s[i + 1]) >= 0 && hexv(s[i + 2]) >= 0) {
      r += char(hexv(s[i + 1]) * 16 + hexv(s[i + 2]));
      i += 2;
    } else r += s[i];
  }
  return String(r);
}

// application/x-www-form-urlencoded 본문 → 이름·값(최대 16개)
static int readForm(httpd_req_t *r, String (&k)[16], String (&v)[16]) {
  if (r->content_len > 2048) return -1;
  static char body[2049];
  size_t got = 0;
  int waits = 0;
  while (got < r->content_len) {
    int n = httpd_req_recv(r, body + got, r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++waits <= 3) continue;   // 멈춘 손님이 웹 전체(되돌리기 포함)를 붙잡지 않게
    if (n <= 0) return -1;
    got += n;
  }
  body[got] = 0;
  int cnt = 0;
  for (char *p = body; *p && cnt < 16;) {
    char *amp = strchr(p, '&');
    size_t len = amp ? size_t(amp - p) : strlen(p);
    char *eq = (char *)memchr(p, '=', len);
    if (eq) {
      k[cnt] = urlDecode(p, eq - p);
      v[cnt] = urlDecode(eq + 1, len - (eq - p) - 1);
      cnt++;
    }
    if (!amp) break;
    p = amp + 1;
  }
  return cnt;
}

static String formGet(const String (&k)[16], const String (&v)[16], int n, const char *name) {
  for (int i = 0; i < n; i++) if (k[i] == name) return v[i];
  return String();
}

static esp_err_t sendText(httpd_req_t *r, const char *status, const String &t) {
  httpd_resp_set_status(r, status);
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return httpd_resp_send(r, t.c_str(), t.length());
}

static void restartTask(void *) {
  vTaskDelay(pdMS_TO_TICKS(500));
  hi_restart();
}

// 관리 비밀번호를 NVS 에서 바로 읽어 비교(같은 시간). 비어 있으면 누구나.
static bool authFromNvs(const String &given) {
  char a[65] = "";
  size_t n = sizeof a;
  if (!hi_nvs_ok() || nvs_get_str(hi_nvs(), "auth", a, &n) != ESP_OK || !a[0]) return true;
  size_t al = strlen(a);
  uint8_t d = given.length() != al;
  for (size_t i = 0; i < al; i++) d |= uint8_t(a[i] ^ given[i]);
  memset(a, 0, sizeof a);
  return d == 0;
}

static esp_err_t wild(httpd_req_t *r) {
  if (!guard(r)) return sendText(r, "403 Forbidden", "forbidden");
  bool ap = fromAp(r);
  String uri = r->uri;
  int q = uri.indexOf('?');
  if (q >= 0) uri = uri.substring(0, q);
  bool get = r->method == HTTP_GET, post = r->method == HTTP_POST;

  if (uri == "/safety/status" && get) return hi_status_json(r, ap);
  if (uri == "/safety/revert" && post) {   // 화면 작업·잠금과 상관없이(그쪽이 멈춰도 되돌릴 수 있게)
    String k[16], v[16];
    int n = readForm(r, k, v);
    if (n < 0) return sendText(r, "400 Bad Request", "bad form");
    if (!authFromNvs(formGet(k, v, n, "auth"))) return sendText(r, "401 Unauthorized", "wrong password");
    sendText(r, "200 OK", "순정 펌웨어로 다시 켭니다. 1분쯤 뒤 순정 화면에서 업데이트하세요.");
    hi_revert();
    return ESP_OK;
  }
  if (!hi_app_ready()) return sendText(r, "503 Service Unavailable", "starting");
  if (uri == "/" && get) {
    String p = hi_page(ap);
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    esp_err_t e = httpd_resp_send(r, p.c_str(), p.length());
    if (e == ESP_OK && !ap) hi_http_seen();   // 사람이 양식을 열었다 = 펌웨어가 일한다
    return e;
  }
  if (ap) return sendText(r, "403 Forbidden", "rescue AP: revert only");
  if (uri == "/save" && post) {
    String k[16], v[16];
    int n = readForm(r, k, v);
    if (n < 0) return sendText(r, "400 Bad Request", "bad form");
    String err = hi_save(k, v, n);
    if (err.length()) return sendText(r, err == "wrong password" ? "401 Unauthorized" : "400 Bad Request", err);
    sendText(r, "200 OK", "저장했습니다. 다시 켭니다.");
    if (xTaskCreate(restartTask, "rs", 2048, nullptr, 5, nullptr) != pdPASS) hi_restart();
    return ESP_OK;
  }
  return sendText(r, "404 Not Found", "not found");
}

extern "C" void hi_httpd_start(void) {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 6144;   // 양식은 String 으로 만들어 힙에 있고, 스택은 본문 읽기·JSON 버퍼만
  c.lru_purge_enable = true;
  c.max_uri_handlers = 2;
  c.max_open_sockets = 4;
  c.uri_match_fn = httpd_uri_match_wildcard;
  httpd_handle_t h;
  if (httpd_start(&h, &c) != ESP_OK) return;
  static const httpd_method_t methods[] = {HTTP_GET, HTTP_POST};
  for (httpd_method_t m : methods) {
    httpd_uri_t u = {};
    u.uri = "/*";
    u.method = m;
    u.handler = wild;
    httpd_register_uri_handler(h, &u);
  }
}
