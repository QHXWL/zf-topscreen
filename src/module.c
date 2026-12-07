/* zf-topscreen.wlm -- battery, burst speed or shots left on the Nikon Zf top display (C3.01).
 *
 * Built against WonderLantern/Fenestra v0.1.0-2-g67ca45f, target zf-c301. Needs a C3.01 EG whose
 * top-display code is unchanged; tools/generate_payload.py --eg checks an EG image.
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
 * address and the Data Store words below are only read.
 * Menu "Top display": Aperture (stock) / Battery % / Burst speed / Shots left (K).
 *
 * Burst speed: the frame rate the current settings give, from the Zf reference manual
 * (fixed combinations, fps; below 10 shown as x.y with the decimal point, 7.8 / 6.5; CL and 10+ whole): CL = d1 setting (1..7); CH NEF 7.0 / EFCS 8.2 / electronic 6.5,
 * JPEG-HEIF 7.8 / 9.4 / 10; CH extended NEF 11 / 11 / 8.3, JPEG-HEIF 14 / 14 / 15 (HLG: CH
 * rates); C15 15; C30 30. S shows "--". Self-timer: the c2 delay (2 / 5 / 10 / 20), flashing.
 * CH / CH extended follow the camera's own frame-interval table (.data 0x0A02B71FD0) and NEF bit depth (RawAdBits #156): NEF
 * shot at 12 bit (zf-burst in H+) shows the JPEG rate, and an interval changed by zf-burst (66 / 62 / 58 ms) shows 15 / 16 / 17.
 * When effective Photo flicker reduction (#2445, 0x1F6E) is on in mechanical / EFCS H+, rates above 15 fps are capped to 15
 * (AC brightness-peak sync quantizes 62 / 58 ms to 8 x 8.33 ms = 66.7 ms at 60 Hz mains, or slower at 50 Hz).
 * Inputs are C3.01 Data Store u32 items (static descriptors 0x43DC37C8 + index * 0x18, same
 * index and RAM address in stock and the Fenestra cores): release mode #88, self-timer #89,
 * continuous sub-mode #2373 (0 CL, 1 CH, 2 CH+, 3 C30, 6 C15), CL speed #913 (fps - 1),
 * shutter in use #2565 (0 mechanical, 1 EFCS, 2 electronic), RAW recorded #2357,
 * tone mode #322 (1 HLG), self-timer delay #906 (0..3 = 2 / 5 / 10 / 20 s), RAW bit depth #156 (0x0A03E4AB2C),
 * effective Photo flicker reduction #2445 (0x0A03E5C378, 1 = on).
 *
 * Shots left: remaining shots in thousands, "x.y" with the decimal point always on (x = 1000s,
 * y = 100s, rounded down: 1234 -> 1.2; 1..199 -> 0.1, never 0.0 while a shot is left; 0 ->
 * "0.0" flashing); from 10000 two digits without the point (12345 -> 12, max 99).
 * The point (burst x.y and shots x.y) is the only one the module lights; the stub gives it the digits' attribute. While the shutter is half-pressed: the buffer ("r" count) as a whole
 * number, 1 digit = 1 shot (blank + digit below 10; above 99: "99" flashing). Inputs: Data Store #2666 remaining
 * shots (0x0A03E5C6AC), #2668 buffer (0x0A03E5C6B4), and the half-press byte of the live HUD
 * state 0x0A0341C9B0 + 0x3F, the byte the rear counter formatter (0x4042BCF0) tests to switch
 * from the remaining count to "r%03d" of +0x1C8.
 * STOP: mailbox "TABR" (restore), hook A off, wait (<= 1.5 s) until the stock characters are
 * back on the display, hook B off, mailbox 0.
 *
 * The "Top display" choice is remembered in one file, FENESTRA/zfts.sel ("zf-topscreen m=N").
 * card.files can only create a new file, so a save first deletes the old one with the firmware's
 * own card remove (0x402E6B78, checked by two instruction words; the path is in a core.memory
 * buffer). Earlier versions wrote zftsNNNN.sel per change: if zfts.sel is missing, the newest of
 * those (exponential + binary search) is applied and saved as zfts.sel, and once zfts.sel exists
 * the numbered files are deleted. This happens at start, after the preflight and before the hooks
 * are armed. A copy of the choice is also kept in the module's own
 * cave page past the stub (SELRAM_OFF); it survives a module restart but not a power cycle, and
 * when present it wins over the file. Without card.files the module runs, it just forgets.
 */
#include "fenestra_sdk.h"
#include "fenestra_translation.h"
#include "fenestra_machine.h"
#include "fenestra_resources.h"
#include "zf_topbatt_payload.h"

enum { UI_PAGE_ID = 1u, UI_MODE_ID = 2u, UI_STATUS_ID = 3u };

#define POLL_MS         500u
#define STOP_WAIT_MS    1500u
#define BATT_UNKNOWN    0xffffffffu
#define ZF_DRAM_MIN     UINT64_C(0x0a00000000)
#define ZF_DRAM_MAX     UINT64_C(0x0a40000000)
#define ZF_PAR_PA_MASK  UINT64_C(0x0000fffffffff000)
#define SOURCE_WORD     UINT64_C(0x0a02adb608)   /* aligned; bytes 4 / 6 = stock left / right char */
#define SELRAM_OFF      0x1f8u                     /* cave offset of the RAM copy of the choice */
#define SELRAM_MAGIC    UINT32_C(0x4c534254)       /* "TBSL" | choice << 32 */
#define SEL_MAX_SEQ     0xffffu
#define SEL_FILE        "zfts.sel"
#define SEL_DIR         "A:\\FENESTRA\\"
#define RM_ADDR         UINT64_C(0x402e6b78)       /* card remove(path) -> 0 ok, serialized like open / rename */
#define MEM_BYTES       64u                        /* [0] zfts.sel path, [32] numbered file path */
#define LEG_OFF         32u
static const uint64_t rm_check_va[2] = { UINT64_C(0x402e6b78), UINT64_C(0x402e6ba0) };
static const uint32_t rm_check_val[2] = { 0xf81e0ff4u, 0x941799b8u };   /* str x20,[sp,#-32]! ; bl 0x408CD280 */
#define FLASH_MS        500u                       /* self-timer flash: on / off half period */
#define POLL_SHOTS_MS   200u                       /* shots left: follow the half-press quickly */

enum { DISP_APERTURE = 0u, DISP_BATTERY = 1u, DISP_BURST = 2u, DISP_SHOTS = 3u, DISP_COUNT = 4u };

/* Shots-left inputs (u32 reads; the half-press flag is the top byte of the word at 0x...C9EC). */
enum { SH_REMAIN = 0u, SH_BUFFER, SH_HALF, SH_COUNT };
static const uint64_t shots_addr[SH_COUNT] = {
    UINT64_C(0x0a03e5c6ac), UINT64_C(0x0a03e5c6b4), UINT64_C(0x0a0341c9ec)
};
#define SHOTS_NONE      0xffffffffu                /* "--" */
#define SHOTS_BUFFER    0x80000000u                /* | buffer count (half-press) */

/* Burst inputs: C3.01 Data Store u32 items (see the header comment). */
/* BR_ADBITS: eDSID_Setting_RawAdBits (#156, 1 = 14-bit RAW, 0 = 12-bit; zf-burst sets 0 in H+).
 * BR_FLICKER: derived effective Photo flicker reduction (#2445, 0x1F6E, 1 = on for mechanical / EFCS).
 * BR_IV: the live CH / CH extended frame interval (ms) the camera uses for these settings, read last; its address depends on the reads before it. */
enum { BR_REL = 0u, BR_TIMER, BR_SUB, BR_CL, BR_SHUT, BR_RAW, BR_TONE, BR_DELAY, BR_ADBITS, BR_FLICKER, BR_IV, BR_COUNT };
static const uint64_t burst_addr[BR_COUNT] = {
    UINT64_C(0x0a03e4a87c), UINT64_C(0x0a03e4a880), UINT64_C(0x0a03e5c250), UINT64_C(0x0a03e4e814),
    UINT64_C(0x0a03e5c568), UINT64_C(0x0a03e5c204), UINT64_C(0x0a03e4af48), UINT64_C(0x0a03e4e7f8),
    UINT64_C(0x0a03e4ab2c), UINT64_C(0x0a03e5c378), 0u
};
/* CH / CH extended, fps x 10: [extended][column: 0 = 12-bit (JPEG/HEIF, or 12-bit NEF), 1 = 14-bit NEF][shutter]. */
static const uint16_t ch_fps10[2][2][3] = {
    { { 78u, 94u, 100u }, { 70u, 82u, 65u } },
    { { 140u, 140u, 150u }, { 110u, 110u, 83u } }
};
/* The firmware's CH / CH* frame-interval table (RW .data 0x0A02B71FD0, u32 ms, row = shutter: {CH 12, CH 14, CH* 12, CH* 14});
 * stock values, same index order as ch_fps10.  A stock value shows the manual rate above; any other value (zf-burst's 15 / 16 fps
 * options) shows 10000 / ms, rounded down. */
#define IV_TABLE_VA     UINT64_C(0x0a02b71fd0)
static const uint16_t ch_stock_ms[2][2][3] = {
    { { 128u, 106u, 100u }, { 144u, 121u, 152u } },
    { { 71u, 71u, 66u }, { 89u, 89u, 120u } }
};
#define BURST_NONE      0u                         /* "--" (S, or settings not recognised) */
#define BURST_WHOLE     0x10000u                   /* | fps x 10: an exact whole number (CL); status text */
#define BURST_TIMER     0x20000u                   /* | seconds */
_Static_assert(ZF_TOPBATT_PAYLOAD_BYTES <= SELRAM_OFF && SELRAM_OFF + 8u <= 0x1000u, "SEL RAM word outside the stub");

/* MCU top-display font codes (ExMCU table 0x08050670 -> 7-segment font 0x0805076A). */
#define CH_BLANK 0xffu
#define CH_F     0x2au
#define CH_L     0x30u
#define CH_DASH  0x65u

enum {
    ST_OPEN_TRANS = 0u, ST_OPEN_MACH,
    ST_PROBE_CAVE, ST_PROBE_CAVE_W, ST_PROBE_HOOK, ST_PROBE_HOOK_W, ST_READ_HOOK,
    ST_READ_SELRAM, ST_OPEN_FILES, ST_RM_CHECK, ST_OPEN_MEM, ST_ALLOC, ST_PATH_MAIN, ST_DECL_RM, ST_OPEN_RM,
    ST_MAIN_OPEN, ST_MAIN_READ, ST_MAIN_CLOSE, ST_SEL_PROBE, ST_SEL_PROBE_CLOSE, ST_SEL_READ_OPEN, ST_SEL_READ,
    ST_SEL_READ_CLOSE, ST_SAVE_RM, ST_SAVE_OPEN, ST_SAVE_WRITE, ST_SAVE_CLOSE, ST_LEG_PATH, ST_LEG_RM,
    ST_WRITE_SELRAM, ST_STOP_CLOSE_FILE,
    ST_DECL_CAVE, ST_OPEN_CAVE, ST_UPLOAD_CAVE, ST_CLEAN_CAVE, ST_SYNC_CAVE,
    ST_WRITE_HOOK, ST_CLEAN_HOOK, ST_SYNC_HOOK,
    ST_UI_QUERY, ST_UI_PAGE, ST_UI_MODE, ST_UI_STATUS,
    ST_IDLE, ST_EVENTS, ST_SAMPLE_1, ST_SAMPLE_2, ST_BURST_READ, ST_WRITE_MBOX, ST_SYNC_STATUS,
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
static uint32_t disp_mode = DISP_BATTERY;
static uint32_t burst_rd[BR_COUNT], burst_idx, burst_code = BURST_NONE, flash_off, shots_code = SHOTS_NONE;
static uint64_t flash_ms;
static uint32_t sample_a, battery_pct = BATT_UNKNOWN;
static uint64_t mbox_cur, mbox_want, next_poll_ms, stop_deadline, body_chars;
static uint64_t files_handle, file_handle;
static uint32_t sel_from_ram, sel_k, sel_phase, sel_last1, sel_first_missing, sel_tries;
static uint32_t have_main, leg_n, rm_i;                    /* leg_n: numbered files still to delete (0 .. leg_n - 1) */
static uint64_t mem_handle, mem_buf, mem_addr, rm_handle;
static uint32_t save_pending, selram_pending, save_err, setup_selram;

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

static uint32_t sel_path(char *d, uint32_t cap, const char *name) {   /* "A:\\FENESTRA\\name" + NUL; bytes incl. NUL */
    return append(d, append(d, 0u, cap, SEL_DIR), cap, name) + 1u;
}

/* ---- remembered choice: FENESTRA/zfts.sel; zftsNNNN.sel of earlier versions are migrated, then deleted */
static void sel_name(char *name, uint32_t seq) {          /* name: >= 13 bytes */
    static const char hex[] = "0123456789abcdef";
    name[0] = 'z'; name[1] = 'f'; name[2] = 't'; name[3] = 's';
    for (uint32_t i = 0u; i < 4u; ++i) name[4u + i] = hex[(seq >> (12u - 4u * i)) & 0xfu];
    name[8] = '.'; name[9] = 's'; name[10] = 'e'; name[11] = 'l'; name[12] = '\0';
}

/* Exponential probe 0,1,2,4,... then binary search between the last existing and the first missing
 * sequence number. Returns 1 if sel_k is the next number to probe, 0 when the search is done
 * (sel_last1 = newest existing + 1, 0 = none). */
static int sel_probe_result(int exists) {
    if (exists) sel_last1 = sel_k + 1u; else sel_first_missing = sel_k;
    if (sel_phase == 0u) {
        if (exists) {
            uint32_t nk = sel_k ? sel_k * 2u : 1u;
            if (nk <= SEL_MAX_SEQ) { sel_k = nk; return 1; }
            sel_first_missing = SEL_MAX_SEQ + 1u;
        }
        sel_phase = 1u;
    }
    if (sel_last1 == 0u) return 0;
    if (sel_first_missing - (sel_last1 - 1u) > 1u) { sel_k = ((sel_last1 - 1u) + sel_first_missing) / 2u; return 1; }
    return 0;
}

static uint32_t sel_format(char *t, uint32_t cap) {       /* "zf-topscreen m=N\n" */
    uint32_t n = append(t, 0u, cap, "zf-topscreen m=");
    if (n + 2u < cap) { t[n++] = (char)('0' + disp_mode); t[n++] = '\n'; t[n] = '\0'; }
    return n;
}

static int sel_parse(const uint8_t *b, uint32_t n) {
    static const char tag[] = "zf-topscreen";
    for (uint32_t i = 0u; i + 1u < sizeof(tag); ++i) if (i >= n || b[i] != (uint8_t)tag[i]) return 0;
    for (uint32_t i = sizeof(tag) - 1u; i + 2u < n; ++i)
        if (b[i] == 'm' && b[i + 1u] == '=' && b[i + 2u] >= '0' && b[i + 2u] < (uint8_t)('0' + DISP_COUNT)) {
            disp_mode = (uint32_t)(b[i + 2u] - '0');
            return 1;
        }
    return 0;
}

static FxResult file_call(const FxServiceModule *api, uint32_t op, uint32_t mode, const char *name,
                          uint64_t handle, uint32_t bytes, const char *tail, uint32_t tail_n) {
    uint8_t pkt[sizeof(FxFileRequest) + 32u];
    FxFileRequest fr;
    for (uint32_t i = 0u; i < sizeof(fr); ++i) ((uint8_t *)&fr)[i] = 0u;
    fr.mode = mode; fr.handle = handle; fr.bytes = bytes;
    if (name) copy_str(fr.name, (uint32_t)sizeof(fr.name), name);
    if (tail_n > 32u) tail_n = 32u;
    for (uint32_t i = 0u; i < sizeof(fr); ++i) pkt[i] = ((const uint8_t *)&fr)[i];
    for (uint32_t i = 0u; i < tail_n; ++i) pkt[sizeof(fr) + i] = (uint8_t)tail[i];
    return fx_sdk_platform(&client, api, FX_BIND_CALL, files_handle, op, 0u, pkt, (uint32_t)sizeof(fr) + tail_n);
}

static uint64_t mailbox_show(uint32_t pct) {
    uint32_t l, r;
    if (pct == BATT_UNKNOWN || pct > 100u) { l = CH_DASH; r = CH_DASH; }
    else if (pct == 100u) { l = CH_F; r = CH_L; }
    else { l = pct >= 10u ? pct / 10u : CH_BLANK; r = pct % 10u; }
    /* [6] = 0: decimal point off. [7] = 0: keep the stock digit attributes (visibility/power). */
    return (uint64_t)ZF_TOPBATT_MAGIC_SHOW | ((uint64_t)l << 32) | ((uint64_t)r << 40);
}

/* CH / CH extended: which table cell the camera uses for the current reads. 0 = not CH / CH extended or unknown. */
static int burst_cell(uint32_t *ext, uint32_t *col, uint32_t *row) {
    const uint32_t *r = burst_rd;
    if ((r[BR_SUB] != 1u && r[BR_SUB] != 2u) || r[BR_SHUT] > 2u || r[BR_RAW] > 1u) return 0;
    *ext = r[BR_SUB] == 2u && r[BR_TONE] != 1u;                     /* HLG: CH extended runs at the CH rates */
    *col = r[BR_RAW] == 1u && r[BR_ADBITS] != 0u;                   /* 14-bit only for NEF at the stock bit depth */
    *row = r[BR_SHUT];
    return 1;
}
static uint64_t burst_iv_addr(void) {
    uint32_t e = 0u, c = 0u, w = 0u;
    if (!burst_cell(&e, &c, &w)) return IV_TABLE_VA;                /* any table word; not used */
    return IV_TABLE_VA + 16u * w + 8u * e + 4u * c;
}

/* Burst inputs -> BURST_NONE, BURST_WHOLE | fps x 10, fps x 10 (one decimal below 10), or
 * BURST_TIMER | seconds. Any unread or unknown value gives BURST_NONE. */
static uint32_t burst_from_reads(void) {
    const uint32_t *r = burst_rd;
    if (r[BR_TIMER] == 1u) {
        static const uint8_t secs[4] = { 2u, 5u, 10u, 20u };
        return r[BR_DELAY] < 4u ? BURST_TIMER | secs[r[BR_DELAY]] : BURST_NONE;
    }
    if (r[BR_TIMER] != 0u || r[BR_REL] != 1u) return BURST_NONE;     /* S (0) or unknown */
    switch (r[BR_SUB]) {
    case 0u: return r[BR_CL] < 7u ? BURST_WHOLE | ((r[BR_CL] + 1u) * 10u) : BURST_NONE;
    case 1u: case 2u: {
        uint32_t e, c, w;
        if (!burst_cell(&e, &c, &w)) return BURST_NONE;
        const uint32_t ms = r[BR_IV];
        uint32_t fps10 = (ms == ch_stock_ms[e][c][w] || ms < 20u || ms > 2000u) ? ch_fps10[e][c][w] : 10000u / ms;
        /* Effective Photo flicker reduction (#2445, 0x1F6E = 1) syncs mechanical / EFCS releases to AC peaks
         * (120 Hz at 60 Hz mains = 8.33 ms -> 8 x 8.33 = 66.7 ms = 15 fps ceiling). */
        if (e == 1u && w < 2u && r[BR_FLICKER] == 1u && fps10 > 150u) fps10 = 150u;
        return fps10;
    }
    case 6u: return 150u;
    case 3u: return 300u;
    default: return BURST_NONE;
    }
}

static uint64_t mailbox_chars(uint32_t l, uint32_t r, uint32_t dot) {
    /* [7] = 0: keep the stock digit attributes (visibility/power). */
    return (uint64_t)ZF_TOPBATT_MAGIC_SHOW | ((uint64_t)l << 32) | ((uint64_t)r << 40) | ((uint64_t)dot << 48);
}

static uint64_t mailbox_burst(uint32_t code) {
    if (code & BURST_TIMER) {
        uint32_t s = code & 0xffu;
        if (flash_off) return mailbox_chars(CH_BLANK, CH_BLANK, 0u);
        return mailbox_chars(s >= 10u ? s / 10u : CH_BLANK, s % 10u, 0u);
    }
    uint32_t f = code & 0xffffu;
    if (code == BURST_NONE || f == 0u || f >= 1000u) return mailbox_chars(CH_DASH, CH_DASH, 0u);
    if (f >= 100u) return mailbox_chars(f / 100u, (f / 10u) % 10u, 0u);       /* 10..99 fps: "14" */
    if (code & BURST_WHOLE) return mailbox_chars(CH_BLANK, f / 10u, 0u);    /* CL: " 5" */
    return mailbox_chars(f / 10u, f % 10u, 1u);                              /* "7.8": dot lit */
}

static uint32_t shots_from_reads(void) {
    const uint32_t *r = burst_rd;
    if (r[SH_HALF] != UINT32_MAX && (r[SH_HALF] >> 24) != 0u && r[SH_BUFFER] < 0x10000u)
        return SHOTS_BUFFER | r[SH_BUFFER];
    if (r[SH_REMAIN] >= 0x10000000u) return SHOTS_NONE;               /* unread or not a count */
    return r[SH_REMAIN];
}

static int shots_should_flash(uint32_t code) {
    return code == 0u || ((code & SHOTS_BUFFER) != 0u && (code & 0xffffu) > 99u);
}

static uint64_t mailbox_shots(uint32_t code) {
    if (code == SHOTS_NONE) return mailbox_chars(CH_DASH, CH_DASH, 0u);
    if (code & SHOTS_BUFFER) {
        uint32_t b = code & 0xffffu;
        if (b > 99u) {
            if (flash_off) return mailbox_chars(CH_BLANK, CH_BLANK, 0u);
            b = 99u;
        }
        return mailbox_chars(b >= 10u ? b / 10u : CH_BLANK, b % 10u, 0u);   /* 1 digit = 1 shot */
    }
    /* Mailbox [6] != 0: dot on; the stub lights it with the digits' own attribute. */
    if (code == 0u) return flash_off ? mailbox_chars(CH_BLANK, CH_BLANK, 0u) : mailbox_chars(0u, 0u, 1u);  /* card full */
    if (code < 200u) return mailbox_chars(0u, 1u, 1u);                   /* 1..199 -> "0.1", never 0.0 */
    if (code < 10000u) return mailbox_chars(code / 1000u, (code / 100u) % 10u, 1u);   /* "1.2" */
    uint32_t k = code / 1000u;
    if (k > 99u) k = 99u;
    return mailbox_chars(k / 10u, k % 10u, 0u);                          /* "12" = 12 K */
}

static uint64_t mailbox_wanted(void) {
    if (disp_mode == DISP_BATTERY) return mailbox_show(battery_pct);
    if (disp_mode == DISP_BURST) return mailbox_burst(burst_code);
    if (disp_mode == DISP_SHOTS) return mailbox_shots(shots_code);
    return (uint64_t)ZF_TOPBATT_MAGIC_RESTORE;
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
    if (disp_mode == DISP_SHOTS) {
        char n[12];
        uint32_t v = shots_code & ~SHOTS_BUFFER, k = 0u;
        char t[12];
        p = append(out, p, cap, shots_code == SHOTS_NONE ? "Shots -- " : (shots_code & SHOTS_BUFFER) ? "Buffer " : "Shots ");
        if (shots_code != SHOTS_NONE) {
            do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < sizeof(t));
            for (uint32_t i = 0u; i < k; ++i) n[i] = t[k - 1u - i];
            n[k] = '\0';
            p = append(out, p, cap, n);
            p = append(out, p, cap, " ");
        }
    } else if (disp_mode == DISP_BURST) {
        char n[8] = {0};
        uint32_t f = burst_code & 0xffffu, k = 0u;
        if (burst_code & BURST_TIMER) {
            p = append(out, p, cap, "Timer ");
            if (f >= 10u) n[k++] = (char)('0' + f / 10u);
            n[k++] = (char)('0' + f % 10u);
            p = append(out, p, cap, n);
            p = append(out, p, cap, " s ");
        } else if (burst_code == BURST_NONE) {
            p = append(out, p, cap, "No burst ");
        } else {
            p = append(out, p, cap, "Burst ");
            if (f >= 100u) n[k++] = (char)('0' + f / 100u);
            n[k++] = (char)('0' + (f / 10u) % 10u);
            if (f < 100u && !(burst_code & BURST_WHOLE)) { n[k++] = '.'; n[k++] = (char)('0' + f % 10u); }
            p = append(out, p, cap, n);
            p = append(out, p, cap, " fps ");
        }
    } else {
        p = append(out, p, cap, disp_mode == DISP_BATTERY ? "Battery " : "Aperture ");
    }
    if (disp_mode == DISP_BATTERY) {
        char n[4] = {0};
        if (battery_pct == BATT_UNKNOWN) { n[0] = '-'; n[1] = '-'; }
        else if (battery_pct == 100u) { n[0] = '1'; n[1] = '0'; n[2] = '0'; }
        else if (battery_pct >= 10u) { n[0] = (char)('0' + battery_pct / 10u); n[1] = (char)('0' + battery_pct % 10u); }
        else { n[0] = (char)('0' + battery_pct); }
        p = append(out, p, cap, n);
        p = append(out, p, cap, "% ");
    }
    p = append(out, p, cap, hooks_live() == ZF_TOPBATT_HOOK_COUNT ? "- hooks live" : "- hooks off");
    if (save_err) append(out, p, cap, " - not saved");
}

static FxResult submit_ui(const FxServiceModule *api, uint32_t st) {
    FxUiControl c = { .abi = FX_PLATFORM_ABI, .bytes = (uint32_t)sizeof(c),
                      .flags = FX_UI_VISIBLE | FX_UI_ENABLED };
    if (st == ST_UI_PAGE) {
        c.id = UI_PAGE_ID; c.kind = FX_UI_PAGE;
        if (ui_caps & FX_UI_CAP_ROOT) c.flags |= FX_UI_ROOT;
        copy_str(c.label, sizeof(c.label), "Top screen");
        copy_str(c.text, sizeof(c.text), "Battery, burst, shots left");
    } else if (st == ST_UI_MODE) {
        c.id = UI_MODE_ID; c.parent = UI_PAGE_ID; c.kind = FX_UI_CHOICE;
        c.option_count = DISP_COUNT; c.value = disp_mode;
        if (preflight_err) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "Top display");
        copy_str(c.text, sizeof(c.text), "FL: 100%, burst in fps");
        copy_str(c.options[0], sizeof(c.options[0]), "Aperture (stock)");
        copy_str(c.options[1], sizeof(c.options[1]), "Battery %");
        copy_str(c.options[2], sizeof(c.options[2]), "Burst speed");
        copy_str(c.options[3], sizeof(c.options[3]), "Shots left (K)");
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
    flash_off = 0u;
    if (file_handle && files_handle) { stage = ST_STOP_CLOSE_FILE; return; }   /* never leave a file open */
    stop_continue(now);
}

/* After the SEL scan: zfts.sel from a numbered file if needed, store the RAM copy of the choice, then arm (ST_DECL_CAVE). */
static void sel_scan_done(void) {
    file_handle = 0u;
    if (!have_main && sel_last1 && files_handle) save_pending = 1u;
    leg_n = rm_handle ? sel_last1 : 0u;
    setup_selram = 1u;
    stage = ST_WRITE_SELRAM;
}

static void sel_probe_step(int exists) {
    if (sel_probe_result(exists)) { stage = ST_SEL_PROBE; return; }
    if (sel_last1 && !sel_from_ram && !have_main) stage = ST_SEL_READ_OPEN;
    else sel_scan_done();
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
            stage = ST_READ_SELRAM;                     /* remembered choice before arming */
            break;
        }
        case ST_READ_SELRAM:
            if (ok && (uint32_t)reply.value[0] == SELRAM_MAGIC && (reply.value[0] >> 32) < DISP_COUNT) {
                disp_mode = (uint32_t)(reply.value[0] >> 32);
                sel_from_ram = 1u;                      /* module restart: RAM wins over the file */
            }
            stage = ST_OPEN_FILES;
            break;
        case ST_OPEN_FILES:
            sel_k = sel_phase = sel_last1 = sel_first_missing = 0u;
            if (ok && reply.value[0]) { files_handle = reply.value[0]; rm_i = 0u; stage = ST_RM_CHECK; }
            else sel_scan_done();                       /* no card.files: run without memory */
            break;
        case ST_RM_CHECK:                               /* the remove wrapper must be the C 3.01 code */
            if (!ok || (uint32_t)reply.value[0] != rm_check_val[rm_i]) stage = ST_MAIN_OPEN;
            else if (++rm_i >= 2u) stage = ST_OPEN_MEM;
            break;
        case ST_OPEN_MEM:
            if (ok && reply.value[0]) { mem_handle = reply.value[0]; stage = ST_ALLOC; } else stage = ST_MAIN_OPEN;
            break;
        case ST_ALLOC:
            if (ok && reply.value[0] && reply.value[1]) { mem_buf = reply.value[0]; mem_addr = reply.value[1]; stage = ST_PATH_MAIN; }
            else stage = ST_MAIN_OPEN;
            break;
        case ST_PATH_MAIN: stage = ok ? ST_DECL_RM : ST_MAIN_OPEN; break;
        case ST_DECL_RM:   stage = ST_OPEN_RM; break;
        case ST_OPEN_RM:
            if (ok && reply.value[0]) rm_handle = reply.value[0];
            stage = ST_MAIN_OPEN;
            break;
        case ST_MAIN_OPEN:
            if (ok && reply.value[0]) { file_handle = reply.value[0]; stage = ST_MAIN_READ; } else stage = ST_SEL_PROBE;
            break;
        case ST_MAIN_READ:
            if (ok && reply.bytes > 0u && !sel_from_ram) (void)sel_parse(reply.data, reply.bytes);
            stage = ST_MAIN_CLOSE;
            break;
        case ST_MAIN_CLOSE: file_handle = 0u; have_main = 1u; stage = ST_SEL_PROBE; break;
        case ST_SEL_PROBE:
            if (ok && reply.value[0]) { file_handle = reply.value[0]; stage = ST_SEL_PROBE_CLOSE; }
            else sel_probe_step(0);
            break;
        case ST_SEL_PROBE_CLOSE:
            file_handle = 0u;
            sel_probe_step(1);
            break;
        case ST_SEL_READ_OPEN:
            if (ok && reply.value[0]) { file_handle = reply.value[0]; stage = ST_SEL_READ; }
            else sel_scan_done();
            break;
        case ST_SEL_READ:
            if (ok && reply.bytes > 0u) (void)sel_parse(reply.data, reply.bytes);
            stage = ST_SEL_READ_CLOSE;
            break;
        case ST_SEL_READ_CLOSE:
            sel_scan_done();
            break;
        case ST_WRITE_SELRAM:
            if (ok) selram_pending = 0u;
            if (setup_selram) { setup_selram = 0u; stage = ST_DECL_CAVE; }
            else stage = ST_IDLE;
            break;
        case ST_SAVE_RM: stage = ST_SAVE_OPEN; break;   /* any result: a missing file is fine, the create checks */
        case ST_SAVE_OPEN:
            if (ok && reply.value[0]) { file_handle = reply.value[0]; stage = ST_SAVE_WRITE; }
            else if (rm_handle && ++sel_tries < 3u) stage = ST_SAVE_RM;
            else { save_err = 1u; save_pending = 0u; stage = ST_SYNC_STATUS; }
            break;
        case ST_LEG_PATH:
            if (ok) stage = ST_LEG_RM; else { leg_n = 0u; stage = ST_IDLE; }
            break;
        case ST_LEG_RM: --leg_n; stage = ST_IDLE; break;
        case ST_SAVE_WRITE:
            save_err = ok ? 0u : 1u;
            stage = ST_SAVE_CLOSE;
            break;
        case ST_SAVE_CLOSE:
            file_handle = 0u;
            have_main = 1u;
            save_pending = 0u;
            stage = ST_SYNC_STATUS;
            break;
        case ST_STOP_CLOSE_FILE:
            file_handle = 0u;
            stop_continue(now);
            break;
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
                if (ev.event == FX_INPUT_CHANGE && ev.control == UI_MODE_ID && ev.value < DISP_COUNT && !preflight_err) {
                    if (disp_mode != ev.value) { selram_pending = 1u; save_pending = files_handle != 0u; flash_off = 0u; }
                    disp_mode = ev.value;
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
        case ST_BURST_READ: {
            burst_rd[burst_idx] = ok ? (uint32_t)reply.value[0] : UINT32_MAX;
            if (++burst_idx < (disp_mode == DISP_SHOTS ? SH_COUNT : BR_COUNT)) break;   /* next input */
            uint32_t old;
            if (disp_mode == DISP_SHOTS) {
                old = shots_code;
                shots_code = shots_from_reads();
                old = old != shots_code;
                if (!shots_should_flash(shots_code)) flash_off = 0u;
            } else {
                old = burst_code;
                burst_code = burst_from_reads();
                old = old != burst_code;
                if (!(burst_code & BURST_TIMER)) flash_off = 0u;
            }
            mbox_want = mailbox_wanted();
            if (mbox_want != mbox_cur) stage = ST_WRITE_MBOX;
            else stage = old ? ST_SYNC_STATUS : ST_IDLE;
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
            next_poll_ms = now + (disp_mode == DISP_SHOTS ? POLL_SHOTS_MS : POLL_MS);
            if (disp_mode == DISP_BURST || disp_mode == DISP_SHOTS) {
                const int flashing = disp_mode == DISP_BURST ? (burst_code & BURST_TIMER) != 0u : shots_should_flash(shots_code);
                if (flashing && now >= flash_ms) { flash_ms = now + FLASH_MS; flash_off ^= 1u; }
                burst_idx = 0u;
                stage = ST_BURST_READ;
            } else {
                stage = ST_SAMPLE_1;
            }
        } else if (selram_pending && pa_cave) {
            stage = ST_WRITE_SELRAM;
        } else if (save_pending && files_handle && (rm_handle || !have_main)) {
            sel_tries = 0u;                             /* without remove only a first zfts.sel can be written */
            stage = rm_handle ? ST_SAVE_RM : ST_SAVE_OPEN;
        } else if (save_pending) {
            save_pending = 0u; save_err = 1u; stage = ST_SYNC_STATUS;
        } else if (leg_n && have_main && rm_handle) {
            stage = ST_LEG_PATH;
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
    case ST_READ_SELRAM:  (void)machine(api, FX_MACHINE_READ, ZF_TOPBATT_CAVE_VA + SELRAM_OFF, 0u, 8u); break;
    case ST_WRITE_SELRAM:
        (void)machine(api, FX_MACHINE_WRITE, pa_cave + SELRAM_OFF,
                      (uint64_t)SELRAM_MAGIC | ((uint64_t)disp_mode << 32), 8u);
        break;
    case ST_OPEN_FILES:   (void)fx_sdk_open(&client, api, "card.files", 1u); break;
    case ST_RM_CHECK:     (void)machine(api, FX_MACHINE_READ, rm_check_va[rm_i], 0u, 4u); break;
    case ST_OPEN_MEM:     (void)fx_sdk_open(&client, api, "core.memory", 1u); break;
    case ST_ALLOC:        (void)fx_sdk_memory_allocate(&client, api, mem_handle, MEM_BYTES, 1u); break;
    case ST_PATH_MAIN: case ST_LEG_PATH: {
        char nm[16], t[32];
        if (stage == ST_LEG_PATH) sel_name(nm, leg_n - 1u); else copy_str(nm, sizeof(nm), SEL_FILE);
        const uint32_t n = sel_path(t, sizeof(t), nm);
        uint8_t pkt[sizeof(FxMemoryRequest) + 32u];
        const FxMemoryRequest r = { .handle = mem_buf, .bytes = n, .offset = stage == ST_LEG_PATH ? LEG_OFF : 0u };
        for (uint32_t i = 0u; i < sizeof(r); ++i) pkt[i] = ((const uint8_t *)&r)[i];
        for (uint32_t i = 0u; i < n; ++i) pkt[sizeof(r) + i] = (uint8_t)t[i];
        (void)fx_sdk_platform(&client, api, FX_BIND_CALL, mem_handle, FX_MEMORY_WRITE, 0u, pkt, (uint32_t)sizeof(r) + n);
        break;
    }
    case ST_DECL_RM: {
        FxBindingInfo b = { .kind = FX_BIND_FUNCTION, .abi = FX_CALL_U64_8, .version = 1u,
                            .capabilities = FX_SDK_NATIVE, .address = RM_ADDR };
        copy_str(b.name, sizeof(b.name), "zf.topscreen.rm");
        (void)fx_sdk_declare(&client, api, &b);
        break;
    }
    case ST_OPEN_RM:      (void)fx_sdk_open(&client, api, "zf.topscreen.rm", 1u); break;
    case ST_SAVE_RM: case ST_LEG_RM: {
        const uint64_t a[8] = { mem_addr + (stage == ST_LEG_RM ? LEG_OFF : 0u), 0u, 0u, 0u, 0u, 0u, 0u, 0u };
        (void)fx_sdk_platform(&client, api, FX_BIND_CALL, rm_handle, 0u, 0u, a, sizeof(a));
        break;
    }
    case ST_MAIN_OPEN: case ST_SAVE_OPEN:
        (void)file_call(api, FX_FILE_OPEN, stage == ST_SAVE_OPEN ? FX_FILE_CREATE_EXCLUSIVE : FX_FILE_READ_ONLY,
                        SEL_FILE, 0u, 0u, 0, 0u);
        break;
    case ST_SEL_PROBE: case ST_SEL_READ_OPEN: {
        char nm[16];
        sel_name(nm, stage == ST_SEL_PROBE ? sel_k : sel_last1 - 1u);
        (void)file_call(api, FX_FILE_OPEN, FX_FILE_READ_ONLY, nm, 0u, 0u, 0, 0u);
        break;
    }
    case ST_SEL_READ: case ST_MAIN_READ: (void)file_call(api, FX_FILE_READ, 0u, 0, file_handle, 32u, 0, 0u); break;
    case ST_SAVE_WRITE: {
        char t[32];
        uint32_t n = sel_format(t, sizeof(t));
        (void)file_call(api, FX_FILE_WRITE, 0u, 0, file_handle, n, t, n);
        break;
    }
    case ST_SEL_PROBE_CLOSE: case ST_SEL_READ_CLOSE: case ST_SAVE_CLOSE: case ST_STOP_CLOSE_FILE: case ST_MAIN_CLOSE:
        (void)file_call(api, FX_FILE_CLOSE, 0u, 0, file_handle, 0u, 0, 0u);
        break;
    case ST_DECL_CAVE: {
        FxBindingInfo b = { .kind = FX_BIND_TABLE, .abi = FX_CALL_BYTES, .version = 1u,
                            .flags = FX_BIND_READ | FX_BIND_WRITE, .capabilities = FX_SDK_NATIVE,
                            .bytes = ZF_TOPBATT_PAYLOAD_BYTES, .address = pa_cave };
        copy_str(b.name, sizeof(b.name), "zf.c301.topscreen.cave");
        (void)fx_sdk_declare(&client, api, &b);
        break;
    }
    case ST_OPEN_CAVE:    (void)fx_sdk_open(&client, api, "zf.c301.topscreen.cave", 1u); break;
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
    case ST_BURST_READ:
        (void)machine(api, FX_MACHINE_READ, disp_mode == DISP_SHOTS ? shots_addr[burst_idx]
                      : burst_idx == BR_IV ? burst_iv_addr() : burst_addr[burst_idx], 0u, 4u);
        break;
    case ST_WRITE_MBOX:   (void)machine(api, FX_MACHINE_WRITE, pa_cave + ZF_TOPBATT_MBOX_OFF, mbox_want, 8u); break;
    case ST_STOP_READ_BODY: (void)machine(api, FX_MACHINE_READ, ZF_TOPBATT_BODY_CHARS, 0u, 8u); break;
    case ST_STOP_READ_SRC:  (void)machine(api, FX_MACHINE_READ, SOURCE_WORD, 0u, 8u); break;
    default: break;
    }
    return 0;
}
