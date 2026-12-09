// main.c(안전장치·Wi-Fi·NVS) 와 C++ 쪽(app.cpp 화면, web.cpp 설정 웹) 이 나눠 쓰는 것.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "nvs.h"
#ifdef __cplusplus
extern "C" {
#endif
struct httpd_req;

extern char hi_dev_id[24];           // "hostinfo-xxxxxx"(STA MAC 끝 3바이트)
bool hi_nvs_ok(void);                // 우리 이름공간("hostinfo") 을 열었다
nvs_handle_t hi_nvs(void);           // 그 핸들(hi_nvs_ok 일 때만)
bool hi_sta_ip(void);                // 지금 주소를 받아 붙어 있다
uint32_t hi_ip(void);                // STA IPv4(첫 바이트가 아래 바이트), 0 = 없음
uint32_t hi_netmask(void);
int hi_rssi(void);                   // dBm, 안 붙었으면 0
void hi_ssid(char *out, int n);      // 붙은 SSID(없으면 "")
bool hi_ap_up(void);                 // 구조 AP 가 떠 있다
bool hi_kept(void);                  // 이 빌드가 '살아남음'(10분 시험 통과)
uint32_t hi_trial_left_s(void);      // 시험이 남은 초(살아남았으면 0)
void hi_http_seen(void);             // 펌웨어가 정상으로 일했다(웹 200 또는 서버 값 받음) — '살아남음' 조건의 하나
void hi_revert(void);                // 순정 펌웨어로(답을 보낸 뒤 0.5초 뒤 다시 켬)
void hi_restart(void);               // 설정 저장 뒤 다시 켬(고장 횟수에 넣지 않음)
esp_err_t hi_status_json(struct httpd_req *r, bool brief);   // /safety/status
void hi_httpd_start(void);           // web.cpp: httpd(/safety/* 먼저, 화면 쪽 경로는 app 이 붙은 뒤)
void hi_app_start(void);             // app.cpp: 화면 작업(setup/loop)
#ifdef __cplusplus
}
#endif
