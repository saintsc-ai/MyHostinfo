// The brick-critical decision logic of main.c as pure C99: no IDF includes, no globals, no I/O. main.c does the I/O (.noinit,
// NVS, esp_ota, timers, restarts, httpd) and asks these functions what to do; port/test/safety/ tests every branch natively.
// Every constant of the safety net lives here.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SC_TRIAL_US      (10LL * 60 * 1000000)   // an image whose ELF SHA is not "kept" falls back to stock this long after boot
#define SC_RESET_LIMIT   3       // non-power-on resets in a row -> stock
#define SC_CRASH_CLEAR_S 600     // kept + this much clean uptime -> crash counter back to 0
#define SC_STABLE_S      60      // uptime that (with an IP and a firmware-served request) makes a build "kept"
#define SC_KEPT_TRIES    3       // kept_sha write attempts (one per tick) before giving up until the next boot
#define SC_AP_AFTER_S    60      // no STA IP for this many ticks in a row -> fallback AP
#define SC_AP_OFF_S      60      // the AP is up and the STA has held an IP this many ticks in a row -> AP off
#define SC_PWR_LIMIT     3       // power-ups in a row, each unplugged within SC_PWR_CLEAR_S -> stock
#define SC_PWR_CLEAR_S   10
#define SC_RST_MAGIC     0xDC50A11Eu
#define SC_SHA_LEN       32

// ---- crash counter (.noinit record: magic, count, check = ~count) ----
typedef struct { uint32_t magic, count, check; } sc_rst_t;
typedef enum { SC_RESET_POWERON, SC_RESET_OTHER } sc_reset_class_t;   // main.c: esp_reset_reason() == ESP_RST_POWERON ? POWERON : OTHER

void sc_rst_make(sc_rst_t *r, uint32_t n);           // magic + count + inverse check
bool sc_rst_valid(const sc_rst_t *r);
typedef struct { uint32_t store_count; bool revert; } sc_crash_t;
// Boot step 1: the count to store (0 when reverting) and whether to revert now.
sc_crash_t sc_crash_boot(const sc_rst_t *rec, sc_reset_class_t cls);

// ---- unplug hatch (NVS "pwr_boots") ----
bool sc_pwr_hatch_active(sc_reset_class_t cls, bool nvs_ok);   // only power-on boots with working NVS count
uint8_t sc_pwr_next(uint8_t stored);                           // stored is 0 when the NVS read failed
typedef struct { bool pending, revert; uint8_t shown; } sc_pwr_t;
sc_pwr_t sc_pwr_after_write(uint8_t v, bool write_ok);         // write_ok = nvs_set_u8 and nvs_commit both succeeded

// ---- per-image trial ----
bool sc_kept_matches(bool nvs_ok, bool get_ok, size_t len, const uint8_t *saved, const uint8_t *running);
bool sc_arm_trial(bool kept);                                  // the 10-minute fallback timer runs unless kept

// ---- 1 Hz tick ----
typedef struct {
    volatile bool kept, ap_started, ap_up, pwr_pending;   // read from httpd's task too; only the tick (and boot) write them
    // ap_started: the AP was up at least once since boot (never cleared); ap_up: it is up now
    bool crash_cleared;
    uint8_t tries;
    uint32_t noip_s, ip_s;   // ticks in a row without / (while the AP is up) with a STA IP
} sc_state_t;
typedef struct { uint32_t up_s; bool got_ip, http_seen, nvs_ok; } sc_tick_in_t;
typedef struct { bool start_ap, stop_ap, clear_pwr_boots, clear_crash_counter, write_kept; } sc_tick_out_t;

void sc_state_init(sc_state_t *s, bool kept);
sc_tick_out_t sc_tick(sc_state_t *s, const sc_tick_in_t *in);
void sc_kept_write_done(sc_state_t *s, bool ok);   // after write_kept: ok = blob set and committed; true -> kept (caller stops the timer)

// ---- /safety rules ----
// The device token is always required (it exists from first boot; an unpaired clock is rescued by the unplug hatch). Gate on the
// token being loaded, not on whether the last settings save worked: SC_NOT_READY (503) until the firmware has set it up.
typedef enum { SC_ALLOW, SC_DENY_TOKEN /* 401 */, SC_DENY_AP /* 403 */, SC_NOT_READY /* 503 */ } sc_verdict_t;
sc_verdict_t sc_revert_verdict(bool token_ready, bool token_ok);
sc_verdict_t sc_flash_verdict(bool ap_started, bool token_ready, bool token_ok);   // developer builds only

// While the rescue AP is up, a client that arrives through it may reach only /safety/status and /safety/revert.
typedef enum { SC_ROUTE_OTHER, SC_ROUTE_STATUS, SC_ROUTE_REVERT } sc_route_t;
bool sc_ap_allows(bool ap_up, bool from_ap, sc_route_t route);

#ifdef __cplusplus
}
#endif
