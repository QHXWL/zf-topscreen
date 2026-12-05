/* zf-topbatt.wlm -- battery percentage on the Nikon Zf top display (C3.01).
 *
 * Runs on Fenestra for the Zf C3.01 (link81 port, module_identity 6891edd2...) and on any C3.01
 * EG whose top-display code is unchanged; tools/generate_payload.py --eg checks an EG image.
 *
 * The top display is two segment digits driven by the body MCU. The EXPEED sends what it shows
 * as MCU message family 8 / route 2 / kind 5; every send of it goes through one serializer
 * (0x40FE10B8). Body +0x24 / +0x26 are the left / right characters (MCU font codes: 0..9,
 * 0x2A 'F', 0x30 'L', 0x65 '-', 0xFF blank), +0x28 the decimal point. Stock puts the aperture.
 *
 * Two one-word hooks into the 408-byte DRAM cave 0x4127E000 (stub.S):
 *   A  0x40FE1698 serializer epilogue: copy the mailbox characters into every kind-5 body;
 *   B  0x408851E8 top-display updater result: re-send kind 5 while the last-sent characters
 *      differ from the wanted ones, so a new battery value (or the return to the aperture)
 *      reaches the display within one update tick (~0.4 s) in every mode.
 * The module samples BatteryCheckService.percent (0x0A03C96F44) twice a second and writes the
 * 8-byte mailbox (one FX_MACHINE_WRITE). 100 -> "FL", 10..99 two digits, 0..9 blank + digit,
 * no valid reading -> "--". Nothing is drawn on the LCD / EVF / HDMI.
 *
 * Coexists with other modules: uses only its own cave page and two hook words; the battery
 * address is only read. Menu "Top display": Battery % / Aperture (stock).
 * STOP: mailbox "TABR" (restore), hook A off, wait (<= 1.5 s) until the stock characters are
 * back on the display, hook B off, mailbox 0.
 */
#include "fenestra_sdk.h"
#include "fenestra_translation.h"
#include "fenestra_machine.h"
#include "zf_topbatt_payload.h"

enum { UI_PAGE_ID = 1u, UI_MODE_ID = 2u, UI_STATUS_ID = 3u };

#define POLL_MS         500u
#define STOP_WAIT_MS    1500u
#define BATT_UNKNOWN    0xffffffffu
#define ZF_DRAM_MIN     UINT64_C(0x0a00000000)
#define ZF_DRAM_MAX     UINT64_C(0x0a40000000)
#define ZF_PAR_PA_MASK  UINT64_C(0x0000fffffffff000)
#define SOURCE_WORD     UINT64_C(0x0a02adb608)   /* aligned; bytes 4 / 6 = stock left / right char */

/* MCU top-display font codes (ExMCU table 0x08050670 -> 7-segment font 0x0805076A). */
#define CH_BLANK 0xffu
#define CH_F     0x2au
#define CH_L     0x30u
#define CH_DASH  0x65u

enum {
    ST_OPEN_TRANS = 0u, ST_OPEN_MACH,
    ST_PROBE_CAVE, ST_PROBE_CAVE_W, ST_PROBE_HOOK, ST_PROBE_HOOK_W, ST_READ_HOOK,
    ST_DECL_CAVE, ST_OPEN_CAVE, ST_UPLOAD_CAVE, ST_CLEAN_CAVE, ST_SYNC_CAVE,
    ST_WRITE_HOOK, ST_CLEAN_HOOK, ST_SYNC_HOOK,
    ST_UI_QUERY, ST_UI_PAGE, ST_UI_MODE, ST_UI_STATUS,
    ST_IDLE, ST_EVENTS, ST_SAMPLE_1, ST_SAMPLE_2, ST_WRITE_MBOX, ST_SYNC_STATUS,
    ST_STOP_READ_BODY, ST_STOP_READ_SRC,
    ST_DISABLED
};

static FxSdkClient client;
static uint32_t stop_start;
static uint32_t stage, stopping, ui_caps, ui_done, preflight_err, sub_idx;
static uint64_t trans_handle, mach_handle, cave_handle, pa_cave;
static uint64_t hook_pas[ZF_TOPBATT_HOOK_COUNT];
static uint32_t hook_cur[ZF_TOPBATT_HOOK_COUNT];
static uint32_t want_word;
static uint32_t show_battery = 1u;
static uint32_t sample_a, battery_pct = BATT_UNKNOWN;
static uint64_t mbox_cur, mbox_want, next_poll_ms, stop_deadline, body_chars;

static void copy_str(char *d, uint32_t cap, const char *s) {
    uint32_t i = 0u;
    while (s && s[i] && i + 1u < cap) { d[i] = s[i]; ++i; }
    d[i] = '\0';
}

static uint32_t append(char *d, uint32_t pos, uint32_t cap, const char *s) {
    while (s && *s && pos + 1u < cap) d[pos++] = *s++;
    d[pos] = '\0';
    return pos;
}

static int valid_dram_pa(uint64_t par, uint64_t va, uint64_t *out) {
    if (par == UINT64_MAX || (par & 1u)) return 0;
    uint64_t pa = (par & ZF_PAR_PA_MASK) | (va & UINT64_C(0xfff));
    if (pa < ZF_DRAM_MIN || pa >= ZF_DRAM_MAX - 0x1000u) return 0;
    *out = pa;
    return 1;
}

static uint64_t mailbox_show(uint32_t pct) {
    uint32_t l, r;
    if (pct == BATT_UNKNOWN || pct > 100u) { l = CH_DASH; r = CH_DASH; }
    else if (pct == 100u) { l = CH_F; r = CH_L; }
    else { l = pct >= 10u ? pct / 10u : CH_BLANK; r = pct % 10u; }
    /* [6] = 0: decimal point off. [7] = 0: keep the stock digit attributes (visibility/power). */
    return (uint64_t)ZF_TOPBATT_MAGIC_SHOW | ((uint64_t)l << 32) | ((uint64_t)r << 40);
}

static uint64_t mailbox_wanted(void) {
    return show_battery ? mailbox_show(battery_pct) : (uint64_t)ZF_TOPBATT_MAGIC_RESTORE;
}

static uint32_t hooks_live(void) {
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < ZF_TOPBATT_HOOK_COUNT; ++i) n += hook_cur[i] == zf_topbatt_hook_new[i];
    return n;
}

static void status_text(char *out, uint32_t cap) {
    uint32_t p = 0u;
    out[0] = '\0';
    if (preflight_err) { append(out, p, cap, "Preflight guard (stock kept)"); return; }
    p = append(out, p, cap, show_battery ? "Battery " : "Aperture ");
    if (show_battery) {
        char n[4] = {0};
        if (battery_pct == BATT_UNKNOWN) { n[0] = '-'; n[1] = '-'; }
        else if (battery_pct == 100u) { n[0] = '1'; n[1] = '0'; n[2] = '0'; }
        else if (battery_pct >= 10u) { n[0] = (char)('0' + battery_pct / 10u); n[1] = (char)('0' + battery_pct % 10u); }
        else { n[0] = (char)('0' + battery_pct); }
        p = append(out, p, cap, n);
        p = append(out, p, cap, "% ");
    }
    append(out, p, cap, hooks_live() == ZF_TOPBATT_HOOK_COUNT ? "| hooks live" : "| hooks off");
}

static FxResult submit_ui(const FxServiceModule *api, uint32_t st) {
    FxUiControl c = { .abi = FX_PLATFORM_ABI, .bytes = (uint32_t)sizeof(c),
                      .flags = FX_UI_VISIBLE | FX_UI_ENABLED };
    if (st == ST_UI_PAGE) {
        c.id = UI_PAGE_ID; c.kind = FX_UI_PAGE;
        if (ui_caps & FX_UI_CAP_ROOT) c.flags |= FX_UI_ROOT;
        copy_str(c.label, sizeof(c.label), "Top display battery");
        copy_str(c.text, sizeof(c.text), "Battery % on the aperture digits");
    } else if (st == ST_UI_MODE) {
        c.id = UI_MODE_ID; c.parent = UI_PAGE_ID; c.kind = FX_UI_CHOICE;
        c.option_count = 2u; c.value = show_battery;
        if (preflight_err) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "Top display");
        copy_str(c.text, sizeof(c.text), "100% = FL");
        copy_str(c.options[0], sizeof(c.options[0]), "Aperture (stock)");
        copy_str(c.options[1], sizeof(c.options[1]), "Battery %");
    } else {
        c.id = UI_STATUS_ID; c.parent = UI_PAGE_ID; c.kind = FX_UI_ACTION;
        copy_str(c.label, sizeof(c.label), "Status");
        status_text(c.text, sizeof(c.text));
    }
    return fx_sdk_ui(&client, api, &c);
}

static FxResult machine(const FxServiceModule *api, uint32_t op, uint64_t addr, uint64_t val, uint32_t bytes) {
    FxMachineRequest r = { .address = addr, .value = val, .bytes = bytes, .reserved = 0u };
    return fx_sdk_platform(&client, api, FX_BIND_CALL, mach_handle, op, 0u, &r, sizeof(r));
}

static FxResult translate(const FxServiceModule *api, uint64_t addr, uint64_t mode) {
    const uint64_t a[8] = { addr, mode, 0u, 0u, 0u, 0u, 0u, 0u };
    return fx_sdk_platform(&client, api, FX_BIND_CALL, trans_handle, 0u, 0u, a, sizeof(a));
}

static void after_setup(void) {
    if (stopping) { stage = ST_DISABLED; return; }
    stage = ui_done ? ST_SYNC_STATUS : ST_UI_QUERY;
}

static void preflight_fail(void) { preflight_err = 1u; after_setup(); }

/* Running: install hook 0 then 1. Stopping: remove hook 0, wait for stock, remove hook 1. */
static int next_hook_change(uint32_t *idx, uint32_t *word) {
    if (!stopping) {
        for (uint32_t i = 0u; i < ZF_TOPBATT_HOOK_COUNT; ++i)
            if (hook_cur[i] != zf_topbatt_hook_new[i]) { *idx = i; *word = zf_topbatt_hook_new[i]; return 1; }
        return 0;
    }
    if (hook_cur[0] != zf_topbatt_hook_orig[0]) { *idx = 0u; *word = zf_topbatt_hook_orig[0]; return 1; }
    return 0;
}

/* Stop sequence step after any completed stop action. */
static void stop_continue(uint64_t now) {
    if (!mach_handle || preflight_err || !pa_cave) { stage = ST_DISABLED; return; }
    if (hook_cur[0] == zf_topbatt_hook_new[0] && mbox_cur != ZF_TOPBATT_MAGIC_RESTORE) {
        mbox_want = ZF_TOPBATT_MAGIC_RESTORE; stage = ST_WRITE_MBOX; return;
    }
    if (next_hook_change(&sub_idx, &want_word)) { stage = ST_WRITE_HOOK; return; }
    if (hook_cur[1] == zf_topbatt_hook_new[1]) {
        if (!stop_deadline) stop_deadline = now + STOP_WAIT_MS;
        if (now < stop_deadline && body_chars != UINT64_MAX) { stage = ST_STOP_READ_BODY; return; }
        sub_idx = 1u; want_word = zf_topbatt_hook_orig[1]; stage = ST_WRITE_HOOK; return;
    }
    if (mbox_cur) { mbox_want = 0u; stage = ST_WRITE_MBOX; return; }
    stage = ST_DISABLED;
}

static void begin_stop(uint64_t now) {
    stopping = 1u;
    stop_continue(now);
}

int fenestra_module_entry(const FxModuleServices *base) {
    if (!base || base->bytes != sizeof(FxServiceModule)) return 1;
    const FxServiceModule *api = (const FxServiceModule *)base;
    if (api->service_abi != FX_SERVICE_ABI) return 2;
    const uint32_t req = FX_SDK_MENU | FX_SDK_BINDING | FX_SDK_NATIVE;
    if ((api->capabilities & req) != req) return 0;
    const uint64_t now = api->time_ms;
    if (api->event == FX_EVENT_STOP && !stopping) { stopping = 1u; stop_start = 1u; }
    if (stop_start && !client.pending) { stop_start = 0u; begin_stop(now); }

    if (client.pending) {
        FxServiceReply reply;
        FxResult taken = fx_sdk_take(&client, api, &reply);
        if (taken == FX_BUSY) return 0;
        if (taken != FX_OK) { stage = ST_DISABLED; return 0; }
        if (reply.result == FX_BUSY) return 0;          /* resubmit the same stage */
        const int ok = reply.result == FX_OK;
        switch (stage) {
        case ST_OPEN_TRANS:
            if (ok && reply.value[0]) { trans_handle = reply.value[0]; stage = ST_OPEN_MACH; }
            else preflight_fail();
            break;
        case ST_OPEN_MACH:
            if (ok && reply.value[0]) { mach_handle = reply.value[0]; stage = ST_PROBE_CAVE; }
            else preflight_fail();
            break;
        case ST_PROBE_CAVE:
            if (ok && valid_dram_pa(reply.value[0], ZF_TOPBATT_CAVE_VA, &pa_cave)) stage = ST_PROBE_CAVE_W;
            else { pa_cave = 0u; preflight_fail(); }
            break;
        case ST_PROBE_CAVE_W: {
            uint64_t pa = 0u;
            if (ok && valid_dram_pa(reply.value[0], pa_cave, &pa) && pa == pa_cave) { sub_idx = 0u; stage = ST_PROBE_HOOK; }
            else { pa_cave = 0u; preflight_fail(); }
            break;
        }
        case ST_PROBE_HOOK:
            if (ok && valid_dram_pa(reply.value[0], zf_topbatt_hook_vas[sub_idx], &hook_pas[sub_idx])) stage = ST_PROBE_HOOK_W;
            else preflight_fail();
            break;
        case ST_PROBE_HOOK_W: {
            uint64_t pa = 0u;
            if (!ok || !valid_dram_pa(reply.value[0], hook_pas[sub_idx], &pa) || pa != hook_pas[sub_idx]) { preflight_fail(); break; }
            if (++sub_idx < ZF_TOPBATT_HOOK_COUNT) stage = ST_PROBE_HOOK;
            else { sub_idx = 0u; stage = ST_READ_HOOK; }
            break;
        }
        case ST_READ_HOOK: {
            uint32_t w = (uint32_t)reply.value[0];
            if (!ok || (w != zf_topbatt_hook_orig[sub_idx] && w != zf_topbatt_hook_new[sub_idx])) {
                preflight_fail();                       /* unknown word: never touch any site */
                break;
            }
            hook_cur[sub_idx] = w;
            if (++sub_idx < ZF_TOPBATT_HOOK_COUNT) break;
            /* A live hook B without hook A is a valid leftover of a previous stop. */
            stage = ST_DECL_CAVE;
            break;
        }
        case ST_DECL_CAVE:
            if (ok || reply.result == FX_STATE) stage = ST_OPEN_CAVE; else preflight_fail();
            break;
        case ST_OPEN_CAVE:
            if (ok && reply.value[0]) { cave_handle = reply.value[0]; stage = ST_UPLOAD_CAVE; }
            else preflight_fail();
            break;
        case ST_UPLOAD_CAVE:
            if (ok) { mbox_cur = 0u; stage = ST_CLEAN_CAVE; } else preflight_fail();
            break;
        case ST_CLEAN_CAVE:
            if (ok) stage = ST_SYNC_CAVE; else preflight_fail();
            break;
        case ST_SYNC_CAVE:
            if (!ok) { preflight_fail(); break; }
            if (stopping) { stop_continue(now); break; }
            if (next_hook_change(&sub_idx, &want_word)) stage = ST_WRITE_HOOK;
            else after_setup();
            break;
        case ST_WRITE_HOOK:
            if (ok) { hook_cur[sub_idx] = want_word; stage = ST_CLEAN_HOOK; }
            else if (stopping) stage = ST_DISABLED;
            else preflight_fail();
            break;
        case ST_CLEAN_HOOK:
            stage = ST_SYNC_HOOK;
            break;
        case ST_SYNC_HOOK:
            if (stopping) stop_continue(now);
            else if (next_hook_change(&sub_idx, &want_word)) stage = ST_WRITE_HOOK;
            else after_setup();
            break;
        case ST_UI_QUERY:
            if (ok && reply.bytes == sizeof(FxUiInfo)) {
                FxUiInfo info;
                for (uint32_t i = 0u; i < sizeof(info); ++i) ((uint8_t *)&info)[i] = reply.data[i];
                if (info.abi == 1u && info.bytes == sizeof(info)) ui_caps = info.capabilities;
            }
            stage = ST_UI_PAGE;
            break;
        case ST_UI_PAGE:   stage = ST_UI_MODE; break;
        case ST_UI_MODE:   stage = ST_UI_STATUS; break;
        case ST_UI_STATUS: ui_done = 1u; stage = ST_IDLE; next_poll_ms = 0u; break;
        case ST_SYNC_STATUS: stage = ST_IDLE; break;
        case ST_EVENTS:
            stage = ST_IDLE;
            if (ok && reply.bytes == sizeof(FxUiEvent)) {
                FxUiEvent ev;
                for (uint32_t i = 0u; i < sizeof(ev); ++i) ((uint8_t *)&ev)[i] = reply.data[i];
                if (ev.event == FX_INPUT_CHANGE && ev.control == UI_MODE_ID && ev.value < 2u && !preflight_err) {
                    show_battery = ev.value;
                    next_poll_ms = 0u;                  /* apply at once */
                } else if (ev.event == FX_INPUT_ACTIVATE && ev.control == UI_STATUS_ID) {
                    stage = ST_SYNC_STATUS;
                }
            }
            break;
        case ST_SAMPLE_1:
            sample_a = ok ? (uint32_t)reply.value[0] : BATT_UNKNOWN;
            stage = ST_SAMPLE_2;
            break;
        case ST_SAMPLE_2: {
            uint32_t b = ok ? (uint32_t)reply.value[0] : BATT_UNKNOWN;
            uint32_t old = battery_pct;
            if (b == sample_a && b <= 100u) battery_pct = b;   /* accept two equal reads <= 100 */
            mbox_want = mailbox_wanted();
            if (mbox_want != mbox_cur) stage = ST_WRITE_MBOX;
            else stage = (old != battery_pct) ? ST_SYNC_STATUS : ST_IDLE;
            break;
        }
        case ST_WRITE_MBOX:
            if (ok) mbox_cur = mbox_want;
            if (stopping) { if (ok) stop_continue(now); else stage = ST_DISABLED; }
            else stage = ST_SYNC_STATUS;
            break;
        case ST_STOP_READ_BODY:
            body_chars = ok ? (reply.value[0] & UINT64_C(0x00ff00ff)) : UINT64_MAX;   /* +0x24, +0x26 */
            stage = ST_STOP_READ_SRC;
            break;
        case ST_STOP_READ_SRC:
            if (ok && ((reply.value[0] >> 32) & UINT64_C(0x00ff00ff)) == body_chars) stop_deadline = 1u;  /* restored */
            stop_continue(now);
            break;
        default:
            stage = ST_IDLE;
            break;
        }
        if (stop_start && !client.pending) { stop_start = 0u; begin_stop(now); }
    }

    if (stage == ST_DISABLED || client.pending) return 0;

    if (stage == ST_IDLE) {
        if (!preflight_err && hooks_live() == ZF_TOPBATT_HOOK_COUNT && now >= next_poll_ms) {
            next_poll_ms = now + POLL_MS;
            stage = ST_SAMPLE_1;
        } else {
            stage = ST_EVENTS;
        }
    }

    switch (stage) {
    case ST_OPEN_TRANS:   (void)fx_sdk_open(&client, api, "core.translation", 1u); break;
    case ST_OPEN_MACH:    (void)fx_sdk_open(&client, api, "core.machine", 1u); break;
    case ST_PROBE_CAVE:   (void)translate(api, ZF_TOPBATT_CAVE_VA, FX_TRANSLATE_EL1_READ); break;
    case ST_PROBE_CAVE_W: (void)translate(api, pa_cave, FX_TRANSLATE_EL1_WRITE); break;
    case ST_PROBE_HOOK:   (void)translate(api, zf_topbatt_hook_vas[sub_idx], FX_TRANSLATE_EL1_READ); break;
    case ST_PROBE_HOOK_W: (void)translate(api, hook_pas[sub_idx], FX_TRANSLATE_EL1_WRITE); break;
    case ST_READ_HOOK:    (void)machine(api, FX_MACHINE_READ, zf_topbatt_hook_vas[sub_idx], 0u, 4u); break;
    case ST_DECL_CAVE: {
        FxBindingInfo b = { .kind = FX_BIND_TABLE, .abi = FX_CALL_BYTES, .version = 1u,
                            .flags = FX_BIND_READ | FX_BIND_WRITE, .capabilities = FX_SDK_NATIVE,
                            .bytes = ZF_TOPBATT_PAYLOAD_BYTES, .address = pa_cave };
        copy_str(b.name, sizeof(b.name), "zf.c301.topbatt.cave");
        (void)fx_sdk_declare(&client, api, &b);
        break;
    }
    case ST_OPEN_CAVE:    (void)fx_sdk_open(&client, api, "zf.c301.topbatt.cave", 1u); break;
    case ST_UPLOAD_CAVE:
        (void)fx_sdk_platform(&client, api, FX_BIND_STORE, cave_handle, 0u, ZF_TOPBATT_PAYLOAD_BYTES,
                              zf_topbatt_payload, ZF_TOPBATT_PAYLOAD_BYTES);
        break;
    case ST_CLEAN_CAVE:   (void)machine(api, FX_MACHINE_CLEAN, pa_cave, 0u, ZF_TOPBATT_PAYLOAD_BYTES); break;
    case ST_SYNC_CAVE:    (void)machine(api, FX_MACHINE_INSTRUCTIONS, ZF_TOPBATT_CAVE_VA, 0u, ZF_TOPBATT_PAYLOAD_BYTES); break;
    case ST_WRITE_HOOK:   (void)machine(api, FX_MACHINE_WRITE, hook_pas[sub_idx], want_word, 4u); break;
    case ST_CLEAN_HOOK:   (void)machine(api, FX_MACHINE_CLEAN, hook_pas[sub_idx], 0u, 4u); break;
    case ST_SYNC_HOOK:    (void)machine(api, FX_MACHINE_INSTRUCTIONS, zf_topbatt_hook_vas[sub_idx], 0u, 4u); break;
    case ST_UI_QUERY:     (void)fx_sdk_ui_query(&client, api, 0u); break;
    case ST_UI_PAGE: case ST_UI_MODE: case ST_UI_STATUS:
        (void)submit_ui(api, stage);
        break;
    case ST_SYNC_STATUS:  (void)submit_ui(api, ST_UI_STATUS); break;
    case ST_EVENTS:       (void)fx_sdk_events(&client, api); break;
    case ST_SAMPLE_1:
    case ST_SAMPLE_2:     (void)machine(api, FX_MACHINE_READ, ZF_TOPBATT_BATTERY_ADDR, 0u, 4u); break;
    case ST_WRITE_MBOX:   (void)machine(api, FX_MACHINE_WRITE, pa_cave + ZF_TOPBATT_MBOX_OFF, mbox_want, 8u); break;
    case ST_STOP_READ_BODY: (void)machine(api, FX_MACHINE_READ, ZF_TOPBATT_BODY_CHARS, 0u, 8u); break;
    case ST_STOP_READ_SRC:  (void)machine(api, FX_MACHINE_READ, SOURCE_WORD, 0u, 8u); break;
    default: break;
    }
    return 0;
}
