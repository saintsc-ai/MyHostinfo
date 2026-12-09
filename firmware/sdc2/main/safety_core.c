// Pure decision logic of the safety net; see safety_core.h. Keep this free of I/O and of anything but libc string.h.
#include "safety_core.h"
#include <string.h>

void sc_rst_make(sc_rst_t *r, uint32_t n)
{
    r->magic = SC_RST_MAGIC;
    r->count = n;
    r->check = ~n;
}

bool sc_rst_valid(const sc_rst_t *r)
{
    return r->magic == SC_RST_MAGIC && r->check == ~r->count;
}

sc_crash_t sc_crash_boot(const sc_rst_t *rec, sc_reset_class_t cls)
{
    uint32_t n;
    if (!sc_rst_valid(rec)) {
        n = cls == SC_RESET_POWERON ? 0 : 1;
    } else if (cls == SC_RESET_POWERON) {
        n = 0;
    } else {
        n = rec->count + 1;
    }
    sc_crash_t c = { n, false };
    if (n >= SC_RESET_LIMIT) {
        c.store_count = 0;
        c.revert = true;
    }
    return c;
}

bool sc_pwr_hatch_active(sc_reset_class_t cls, bool nvs_ok)
{
    return nvs_ok && cls == SC_RESET_POWERON;
}

uint8_t sc_pwr_next(uint8_t stored)
{
    return stored >= SC_PWR_LIMIT ? 1 : (uint8_t)(stored + 1);
}

sc_pwr_t sc_pwr_after_write(uint8_t v, bool write_ok)
{
    sc_pwr_t r = { false, false, 0 };
    if (write_ok) {
        r.shown = v;
        r.pending = true;
        if (v >= SC_PWR_LIMIT) r.revert = true;
    }
    return r;
}

bool sc_kept_matches(bool nvs_ok, bool get_ok, size_t len, const uint8_t *saved, const uint8_t *running)
{
    return nvs_ok && get_ok && len == SC_SHA_LEN && !memcmp(saved, running, SC_SHA_LEN);
}

bool sc_arm_trial(bool kept)
{
    return !kept;
}

void sc_state_init(sc_state_t *s, bool kept)
{
    s->kept = kept;
    s->ap_started = false;
    s->ap_up = false;
    s->pwr_pending = false;
    s->crash_cleared = false;
    s->tries = 0;
    s->noip_s = 0;
    s->ip_s = 0;
}

sc_tick_out_t sc_tick(sc_state_t *s, const sc_tick_in_t *in)
{
    sc_tick_out_t o = { false, false, false, false, false };
    if (in->got_ip) {
        s->noip_s = 0;
        if (s->ap_up && ++s->ip_s == SC_AP_OFF_S) {   // back online for good: the open AP goes away
            s->ap_up = false;
            o.stop_ap = true;
        }
    } else {
        s->ip_s = 0;
        if (++s->noip_s == SC_AP_AFTER_S && !s->ap_up) {   // trial and kept builds alike; again after a later outage
            s->ap_started = s->ap_up = true;
            o.start_ap = true;
        }
    }
    if (s->pwr_pending && in->up_s >= SC_PWR_CLEAR_S) {
        s->pwr_pending = false;   // cleared even if the NVS write then fails (no retry)
        o.clear_pwr_boots = true;
    }
    if (s->kept && !s->crash_cleared && in->up_s >= SC_CRASH_CLEAR_S) {
        s->crash_cleared = true;
        o.clear_crash_counter = true;
    }
    if (!s->kept && in->nvs_ok && in->got_ip && in->http_seen && in->up_s >= SC_STABLE_S && s->tries < SC_KEPT_TRIES) {
        s->tries++;
        o.write_kept = true;
    }
    return o;
}

void sc_kept_write_done(sc_state_t *s, bool ok)
{
    if (ok) s->kept = true;
}

sc_verdict_t sc_revert_verdict(bool token_ready, bool token_ok)
{
    if (!token_ready) return SC_NOT_READY;
    return token_ok ? SC_ALLOW : SC_DENY_TOKEN;
}

sc_verdict_t sc_flash_verdict(bool ap_started, bool token_ready, bool token_ok)
{
    if (ap_started) return SC_DENY_AP;
    return sc_revert_verdict(token_ready, token_ok);
}

bool sc_ap_allows(bool ap_up, bool from_ap, sc_route_t route)
{
    return !(ap_up && from_ap) || route == SC_ROUTE_STATUS || route == SC_ROUTE_REVERT;
}
