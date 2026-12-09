// hostinfo for SDC2: 안전장치 → NVS → Wi-Fi → 웹 → 화면 순으로 켠다.
//
// 안전장치는 sdc2-desk-clock(MIT, ../main/LICENSE-sdc2-desk-clock.txt)의 main.c 를 줄여 옮긴 것이고, 판단은 그대로
// safety_core.c 가 한다. 이 시계는 otadata 가 UNDEFINED 라 부트로더가 스스로 되돌리지 않으므로 우리 코드가 유일한 그물이다.
//  - 고장으로 다시 켜지기 3번 연속 → 순정 펌웨어(app0)로
//  - 전원을 꽂고 10초 안에 뽑기 3번 연속 → 순정으로(네트워크·비밀번호 없이)
//  - 처음 보는 빌드는 10분 시험: 주소를 받고, 일을 한 번 하고(웹 200 또는 서버 값), 60초 넘게 돌아야 '살아남음'(NVS 에 SHA)
//    — 못 채우면 10분 뒤 순정으로
//  - 60초 넘게 주소가 없으면 열린 구조 AP 'hostinfo-rescue'(192.168.4.1 에서 순정으로 돌아가기만)
//  - POST /safety/revert(관리 비밀번호를 넣었으면 그 비밀번호)
// newlib nano printf: 이 파일에 64비트·size_t·실수 형식 없음.
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "main_api.h"
#include "safety_core.h"

static __NOINIT_ATTR sc_rst_t s_rst;   // C2 엔 RTC 메모리가 없어 .noinit DRAM(전원이 끊기면 사라짐)
// 설정 저장처럼 일부러 다시 켜는 것은 고장 횟수에 넣지 않는다(안 그러면 설정을 3번 고치면 순정으로 돌아간다).
#define PLANNED_MAGIC 0x5EB007EDu
static __NOINIT_ATTR uint32_t s_planned;

char hi_dev_id[24];
static volatile bool s_got_ip, s_http_seen, s_nvs_ok;
static int s_wifi_err;
static sc_state_t s_sc;
static int64_t s_deadline_us;
static esp_timer_handle_t s_timer, s_retry, s_tick;
static nvs_handle_t s_nh;
static uint32_t s_backoff_ms = 5000, s_pwr;
static esp_reset_reason_t s_reason;
static uint8_t s_sha[32];

// Wi-Fi 후보: 우리 설정(ssid = 쉼표 목록 + pass) 이 있으면 그것을 돌아가며, 없으면 순정 펌웨어가 저장한 것 하나.
// 우리 목록 뒤에 순정 값을 늘 붙여 둔다 — 우리 설정이 틀려도(오타·비밀번호) 한 바퀴 돌면 순정 값으로 붙는다.
#define MAX_SSIDS 5
static char s_ssids[MAX_SSIDS][33], s_pass[MAX_SSIDS][65];
static int s_nssid, s_cur;

bool hi_nvs_ok(void) { return s_nvs_ok; }
nvs_handle_t hi_nvs(void) { return s_nh; }
bool hi_sta_ip(void) { return s_got_ip; }
void hi_http_seen(void) { s_http_seen = true; }
bool hi_ap_up(void) { return s_sc.ap_up; }
bool hi_kept(void) { return s_sc.kept; }

int hi_rssi(void) {
  wifi_ap_record_t ap;
  return esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

void hi_ssid(char *out, int n) {
  wifi_ap_record_t ap;
  out[0] = 0;
  if (n > 0 && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) strlcpy(out, (const char *)ap.ssid, n < 33 ? n : 33);
}

static bool ip_info(esp_netif_ip_info_t *ii) {
  esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  return sta && esp_netif_get_ip_info(sta, ii) == ESP_OK;
}
uint32_t hi_ip(void) { esp_netif_ip_info_t ii; return ip_info(&ii) ? ii.ip.addr : 0; }
uint32_t hi_netmask(void) { esp_netif_ip_info_t ii; return ip_info(&ii) ? ii.netmask.addr : 0; }

uint32_t hi_trial_left_s(void) {
  if (s_sc.kept) return 0;
  int64_t l = (s_deadline_us - esp_timer_get_time()) / 1000000;
  return l < 0 ? 0 : (uint32_t)l;
}

static const esp_partition_t *other_slot(void) {
  const esp_partition_t *run = esp_ota_get_running_partition();
  const esp_partition_t *a = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
  const esp_partition_t *b = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, NULL);
  return (run == a) ? b : a;
}

static void revert_and_restart(void) {
  sc_rst_make(&s_rst, 0);
  esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) != ESP_OK || st != ESP_OTA_IMG_PENDING_VERIFY) {
    const esp_partition_t *o = other_slot();
    if (o) esp_ota_set_boot_partition(o);
  }
  esp_restart();
}

static void timer_cb(void *arg) { revert_and_restart(); }

static void restart_task(void *arg) {
  vTaskDelay(pdMS_TO_TICKS(500));
  revert_and_restart();
  vTaskDelete(NULL);
}

void hi_revert(void) {
  if (xTaskCreate(restart_task, "rv", 4096, NULL, 5, NULL) != pdPASS) revert_and_restart();
}

void hi_restart(void) {
  s_planned = PLANNED_MAGIC;
  esp_restart();
}

static const char *reason_str(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_SW: return "sw";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_BROWNOUT: return "brownout";
    default: return "other";
  }
}

esp_err_t hi_status_json(httpd_req_t *req, bool brief) {
  const esp_partition_t *run = esp_ota_get_running_partition(), *o = other_slot();
  esp_app_desc_t d;
  bool ov = o && esp_ota_get_partition_description(o, &d) == ESP_OK;
  char pn[33] = "", pv[33] = "";
  if (ov) {   // 다른 칸(보통 순정) 의 이름·판. 따옴표·제어 문자는 바꿔 JSON 을 깨지 않게
    for (int i = 0; i < 32 && d.project_name[i]; i++) pn[i] = (d.project_name[i] < 0x20 || d.project_name[i] > 0x7e || d.project_name[i] == '"' || d.project_name[i] == '\\') ? '_' : d.project_name[i];
    for (int i = 0; i < 32 && d.version[i]; i++) pv[i] = (d.version[i] < 0x20 || d.version[i] > 0x7e || d.version[i] == '"' || d.version[i] == '\\') ? '_' : d.version[i];
  }
  char buf[640];
  if (brief) {   // 구조 AP 손님에게는 되돌리기에 필요한 것만
    snprintf(buf, sizeof buf, "{\"fw\":\"hostinfo-sdc2 %s\",\"running\":\"%s\",\"other\":\"%s\",\"other_valid\":%s,\"kept\":%s,\"trial_left_s\":%lu}",
             esp_app_get_description()->version, run ? run->label : "", o ? o->label : "", ov ? "true" : "false",
             s_sc.kept ? "true" : "false", (unsigned long)hi_trial_left_s());
  } else {
    snprintf(buf, sizeof buf,
             "{\"fw\":\"hostinfo-sdc2 %s\",\"id\":\"%s\",\"sha\":\"%02x%02x%02x%02x\",\"running\":\"%s\",\"other\":\"%s\",\"other_valid\":%s,"
             "\"other_project\":\"%s\",\"other_version\":\"%s\",\"reset_reason\":\"%s\",\"crash_count\":%u,\"uptime_s\":%lu,"
             "\"free_heap\":%u,\"min_free_heap\":%u,\"rssi\":%d,\"kept\":%s,\"trial_left_s\":%lu,\"nvs\":%s,\"pwr_boots\":%u,"
             "\"http_seen\":%s,\"wifi_err\":%d}",
             esp_app_get_description()->version, hi_dev_id, s_sha[0], s_sha[1], s_sha[2], s_sha[3], run ? run->label : "",
             o ? o->label : "", ov ? "true" : "false", pn, pv, reason_str(s_reason), (unsigned)s_rst.count,
             (unsigned long)(esp_timer_get_time() / 1000000), (unsigned)esp_get_free_heap_size(),
             (unsigned)esp_get_minimum_free_heap_size(), hi_rssi(), s_sc.kept ? "true" : "false",
             (unsigned long)hi_trial_left_s(), s_nvs_ok ? "true" : "false", (unsigned)s_pwr, s_http_seen ? "true" : "false",
             s_wifi_err);
  }
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_sendstr(req, buf);
}

// ---- Wi-Fi ----
static bool printable(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) if (p[i] < 0x20 || p[i] == 0x7f) return false;
  return true;
}

// 순정은 "nvs.net80211" 에 sta.ssid(36바이트: 길이 u32 LE + 32바이트) · sta.pswd(65바이트) 를 둔다. 읽기만 한다.
static bool load_stock_wifi(void) {
  nvs_handle_t h;
  if (nvs_open("nvs.net80211", NVS_READONLY, &h) != ESP_OK) return false;
  uint8_t sb[36], pb[65];
  size_t sl = sizeof sb, pl = sizeof pb;
  bool ok = nvs_get_blob(h, "sta.ssid", sb, &sl) == ESP_OK && sl == sizeof sb &&
            nvs_get_blob(h, "sta.pswd", pb, &pl) == ESP_OK && pl == sizeof pb;
  nvs_close(h);
  if (ok) {
    uint32_t n = sb[0] | (uint32_t)sb[1] << 8 | (uint32_t)sb[2] << 16 | (uint32_t)sb[3] << 24;
    size_t pn = strnlen((const char *)pb, sizeof pb);
    ok = n >= 1 && n <= 32 && printable(sb + 4, n) && pn <= 64 && (pn == 0 || pn >= 8) && printable(pb, pn);
    if (ok) {
      if (s_nssid < MAX_SSIDS) {
        memcpy(s_ssids[s_nssid], sb + 4, n);
        s_ssids[s_nssid][n] = 0;
        memcpy(s_pass[s_nssid], pb, pn);
        s_pass[s_nssid][pn] = 0;
        s_nssid++;
      }
    }
  }
  memset(sb, 0, sizeof sb);
  memset(pb, 0, sizeof pb);
  return ok;
}

static void load_own_wifi(void) {
  char list[96] = "", pass[65] = "";
  size_t n = sizeof list, pn = sizeof pass;
  if (!s_nvs_ok || nvs_get_str(s_nh, "ssid", list, &n) != ESP_OK || !list[0]) return;
  if (nvs_get_str(s_nh, "pass", pass, &pn) != ESP_OK) pass[0] = 0;
  int k = 0;
  for (char *p = list; *p && k < MAX_SSIDS - 1;) {
    char *c = strchr(p, ',');
    if (c) *c = 0;
    while (*p == ' ') p++;
    size_t l = strlen(p);
    while (l && p[l - 1] == ' ') p[--l] = 0;
    if (l && l <= 32) {
      strlcpy(s_ssids[k], p, sizeof s_ssids[0]);
      strlcpy(s_pass[k], pass, sizeof s_pass[0]);
      k++;
    }
    if (!c) break;
    p = c + 1;
  }
  s_nssid = k;
  memset(pass, 0, sizeof pass);
}

static void set_sta(void) {
  wifi_config_t sc;
  memset(&sc, 0, sizeof sc);
  if (s_nssid) {
    memcpy(sc.sta.ssid, s_ssids[s_cur], strnlen(s_ssids[s_cur], sizeof sc.sta.ssid));
    memcpy(sc.sta.password, s_pass[s_cur], strnlen(s_pass[s_cur], sizeof sc.sta.password));
  }
  esp_wifi_set_config(WIFI_IF_STA, &sc);
  memset(&sc, 0, sizeof sc);
}

static void wifi_ev(void *arg, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    if (s_nssid) esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    s_got_ip = false;
    esp_timer_stop(s_retry);
    esp_timer_start_once(s_retry, (uint64_t)s_backoff_ms * 1000);
    if (s_backoff_ms < 60000) s_backoff_ms = s_backoff_ms * 2 > 60000 ? 60000 : s_backoff_ms * 2;
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    s_got_ip = true;
    s_backoff_ms = 5000;
  }
}

static void retry_cb(void *arg) {
  if (!s_nssid) return;
  if (s_nssid > 1) {   // 여러 SSID 면 다음 것으로
    s_cur = (s_cur + 1) % s_nssid;
    set_sta();
  }
  esp_wifi_connect();
}

static void start_ap(void) {
  wifi_config_t ac;
  memset(&ac, 0, sizeof ac);
  strcpy((char *)ac.ap.ssid, "hostinfo-rescue");
  ac.ap.ssid_len = strlen("hostinfo-rescue");
  ac.ap.authmode = WIFI_AUTH_OPEN;
  ac.ap.max_connection = 4;
  ac.ap.channel = 1;
  esp_wifi_set_mode(WIFI_MODE_APSTA);
  esp_wifi_set_config(WIFI_IF_AP, &ac);
}

static void stop_ap(void) { esp_wifi_set_mode(WIFI_MODE_STA); }

static void tick_cb(void *arg) {
  sc_tick_in_t in = {(uint32_t)(esp_timer_get_time() / 1000000), s_got_ip, s_http_seen, s_nvs_ok};
  sc_tick_out_t o = sc_tick(&s_sc, &in);
  if (o.start_ap) start_ap();
  if (o.stop_ap) stop_ap();
  if (o.clear_pwr_boots && nvs_set_u8(s_nh, "pwr_boots", 0) == ESP_OK) nvs_commit(s_nh);
  if (o.clear_crash_counter) sc_rst_make(&s_rst, 0);
  if (o.write_kept) {
    bool ok = nvs_set_blob(s_nh, "kept_sha", s_sha, sizeof s_sha) == ESP_OK && nvs_commit(s_nh) == ESP_OK;
    sc_kept_write_done(&s_sc, ok);
    if (ok) esp_timer_stop(s_timer);
  }
}

void app_main(void) {
  // 1. 고장 횟수 — 무엇보다 먼저
  sc_state_init(&s_sc, false);
  s_reason = esp_reset_reason();
  sc_reset_class_t cls = s_reason == ESP_RST_POWERON ? SC_RESET_POWERON : SC_RESET_OTHER;
  bool planned = s_planned == PLANNED_MAGIC && s_reason == ESP_RST_SW && sc_rst_valid(&s_rst);
  s_planned = 0;
  if (!planned) {   // 일부러 다시 켠 것이면 횟수를 그대로 둔다(늘리지도 지우지도 않음)
    sc_crash_t cr = sc_crash_boot(&s_rst, cls);
    sc_rst_make(&s_rst, cr.store_count);
    if (cr.revert) revert_and_restart();
  }

  // 2. NVS — 오류면 저장 없이 돈다(절대 지우지 않음: 순정 설정이 같은 칸에 있다)
  bool nvs_init = nvs_flash_init() == ESP_OK;
  s_nvs_ok = nvs_init && nvs_open("hostinfo", NVS_READWRITE, &s_nh) == ESP_OK;
  load_own_wifi();
  if (nvs_init) load_stock_wifi();
  if (s_nvs_ok && sc_pwr_hatch_active(cls, s_nvs_ok)) {   // 3. 전원 뽑기 탈출구
    uint8_t v = 0;
    nvs_get_u8(s_nh, "pwr_boots", &v);
    v = sc_pwr_next(v);
    sc_pwr_t pw = sc_pwr_after_write(v, nvs_set_u8(s_nh, "pwr_boots", v) == ESP_OK && nvs_commit(s_nh) == ESP_OK);
    s_pwr = pw.shown;
    s_sc.pwr_pending = pw.pending;
    if (pw.revert) {
      nvs_set_u8(s_nh, "pwr_boots", 0);
      nvs_commit(s_nh);
      revert_and_restart();
    }
  }

  // 4. 빌드마다 10분 시험
  memcpy(s_sha, esp_app_get_description()->app_elf_sha256, sizeof s_sha);
  uint8_t saved[SC_SHA_LEN];
  size_t sl = sizeof saved;
  bool got = s_nvs_ok && nvs_get_blob(s_nh, "kept_sha", saved, &sl) == ESP_OK;
  s_sc.kept = sc_kept_matches(s_nvs_ok, got, sl, saved, s_sha);
  s_deadline_us = esp_timer_get_time() + SC_TRIAL_US;
  const esp_timer_create_args_t ta = {.callback = timer_cb, .name = "fallback"};
  if (esp_timer_create(&ta, &s_timer) != ESP_OK ||
      (sc_arm_trial(s_sc.kept) && esp_timer_start_once(s_timer, SC_TRIAL_US) != ESP_OK)) revert_and_restart();
  const esp_timer_create_args_t ra = {.callback = retry_cb, .name = "wifi_retry"};
  if (esp_timer_create(&ra, &s_retry) != ESP_OK) revert_and_restart();
  const esp_timer_create_args_t ka = {.callback = tick_cb, .name = "tick"};
  if (esp_timer_create(&ka, &s_tick) != ESP_OK || esp_timer_start_periodic(s_tick, 1000000) != ESP_OK) revert_and_restart();

  // 5. Wi-Fi(설정은 램에만 — 순정이 저장한 값을 덮지 않는다)
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(hi_dev_id, sizeof hi_dev_id, "hostinfo-%02x%02x%02x", mac[3], mac[4], mac[5]);
  esp_netif_init();
  esp_event_loop_create_default();
  esp_netif_t *sta = esp_netif_create_default_wifi_sta();
  esp_netif_create_default_wifi_ap();
  esp_netif_set_hostname(sta, hi_dev_id);
  wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
  esp_err_t we = esp_wifi_init(&wc);
  if (we == ESP_OK) we = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  if (we == ESP_OK) we = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_ev, NULL);
  if (we == ESP_OK) we = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_ev, NULL);
  if (we == ESP_OK) we = esp_wifi_set_mode(WIFI_MODE_STA);
  if (we == ESP_OK) set_sta();
  if (we == ESP_OK) we = esp_wifi_start();
  s_wifi_err = (int)we;

  // 6. 웹(/safety 먼저) → 화면
  hi_httpd_start();
  hi_app_start();
}
