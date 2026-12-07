/* Host unit test of the top-display logic in src/module.c (no camera, no emulator).
 *
 *   cc -std=c11 -w -I src -I /path/to/Fenestra/include -o test_display tests/test_display.c && ./test_display
 *
 * Checks every row of the burst-speed table (all shutter types, NEF / JPEG, HLG, C15, C30, 12-bit NEF and changed intervals
 * from zf-burst,
 * self-timer, unknown values) and the shots-left / buffer formats against the MCU font codes.
 * Burst speed below 10 fps shows x.y with the point (byte 6 = 1), CL and 10+ fps whole; shots left below 10,000 sets the point (byte 6 = 1).
 */
#include <stdio.h>
#include <string.h>
#include "module.c"
static int fails;
static void chk(const char *name, uint64_t mb, unsigned l, unsigned r, unsigned dot) {
    unsigned L = (mb >> 32) & 0xff, R = (mb >> 40) & 0xff, D = (mb >> 48) & 0xff;
    int ok = (uint32_t)mb == ZF_TOPBATT_MAGIC_SHOW && L == l && R == r && D == dot;
    if (!ok) fails++;
    printf("%-4s %-28s %02x %02x dot%u\n", ok ? "ok" : "FAIL", name, L, R, D);
}
static void burst(const char *n, uint32_t rel, uint32_t tim, uint32_t sub, uint32_t cl, uint32_t sh,
                  uint32_t raw, uint32_t tone, uint32_t dly, unsigned l, unsigned r, unsigned dot) {
    uint32_t v[BR_COUNT] = { rel, tim, sub, cl, sh, raw, tone, dly, 1u, 0u, 0u };   /* stock 14-bit NEF, flicker off */
    for (int i = 0; i < BR_COUNT; ++i) burst_rd[i] = v[i];
    { uint32_t e, c, w; burst_rd[BR_IV] = burst_cell(&e, &c, &w) ? ch_stock_ms[e][c][w] : 0u; }   /* stock table */
    flash_off = 0; chk(n, mailbox_burst(burst_from_reads()), l, r, dot);
}
static void shots(const char *n, uint32_t rem, uint32_t buf, uint32_t half, unsigned l, unsigned r, unsigned dot) {
    burst_rd[SH_REMAIN] = rem; burst_rd[SH_BUFFER] = buf; burst_rd[SH_HALF] = half;
    chk(n, mailbox_shots(shots_from_reads()), l, r, dot);
}
/* CH / CH extended with a given RawAdBits, flicker-reduction state and interval word. tone: 0 SDR, (sub 2 + HLG via name) */
static void live_flk(const char *n, uint32_t sub, uint32_t sh, uint32_t raw, uint32_t adbits, uint32_t flk, uint32_t iv,
                     unsigned l, unsigned r, unsigned dot) {
    uint32_t v[BR_COUNT] = { 1u, 0u, sub, 0u, sh, raw, strstr(n, "HLG") ? 1u : 0u, 0u, adbits, flk, iv };
    for (int i = 0; i < BR_COUNT; ++i) burst_rd[i] = v[i];
    flash_off = 0; chk(n, mailbox_burst(burst_from_reads()), l, r, dot);
}
static void live(const char *n, uint32_t sub, uint32_t sh, uint32_t raw, uint32_t adbits, uint32_t iv,
                 unsigned l, unsigned r, unsigned dot) {
    live_flk(n, sub, sh, raw, adbits, 0u, iv, l, r, dot);
}
static void ok1(const char *n, int c) { if (!c) { ++fails; printf("FAIL %s\n", n); } else printf("ok   %s\n", n); }
int main(void) {
    const unsigned B = 0xff, D = 0x65;
    burst("S", 0,0,1,0,0,0,0,0, D,D,0);
    burst("CL 1", 1,0,0,0,0,0,0,0, B,1,0); burst("CL 7", 1,0,0,6,0,0,0,0, B,7,0);
    burst("CH NEF mech 7.0", 1,0,1,0,0,1,0,0, 7,0,1); burst("CH NEF efcs 8.2", 1,0,1,0,1,1,0,0, 8,2,1);
    burst("CH NEF elec 6.5", 1,0,1,0,2,1,0,0, 6,5,1); burst("CH JPG mech 7.8", 1,0,1,0,0,0,0,0, 7,8,1);
    burst("CH JPG efcs 9.4", 1,0,1,0,1,0,0,0, 9,4,1); burst("CH JPG elec 10", 1,0,1,0,2,0,0,0, 1,0,0);
    burst("CH+ NEF mech 11", 1,0,2,0,0,1,0,0, 1,1,0); burst("CH+ NEF efcs 11", 1,0,2,0,1,1,0,0, 1,1,0);
    burst("CH+ NEF elec 8.3", 1,0,2,0,2,1,0,0, 8,3,1); burst("CH+ JPG mech 14", 1,0,2,0,0,0,0,0, 1,4,0);
    burst("CH+ JPG efcs 14", 1,0,2,0,1,0,0,0, 1,4,0); burst("CH+ JPG elec 15", 1,0,2,0,2,0,0,0, 1,5,0);
    burst("CH+ JPG elec HLG 10", 1,0,2,0,2,0,1,0, 1,0,0); burst("CH+ NEF efcs HLG 8.2", 1,0,2,0,1,1,1,0, 8,2,1);
    burst("C15", 1,0,6,0,0,0,0,0, 1,5,0); burst("C30", 1,0,3,0,0,1,0,0, 3,0,0);
    burst("timer 2", 1,1,1,0,0,0,0,0, B,2,0); burst("timer 20", 0,1,0,0,0,0,0,3, 2,0,0);
    burst("timer bad delay", 1,1,1,0,0,0,0,9, D,D,0); burst("sub 9", 1,0,9,0,0,0,0,0, D,D,0);
    burst("shut 7", 1,0,1,0,7,0,0,0, D,D,0); burst("unread", UINT32_MAX,0,1,0,0,0,0,0, D,D,0);
    /* zf-burst: 12-bit NEF in H+ (RawAdBits 0) and a changed interval table */
    live("H+ NEF 12-bit stock 14", 2,0,1,0, 71, 1,4,0); live("H+ NEF 12-bit 66 ms 15", 2,0,1,0, 66, 1,5,0);
    live("H+ NEF 12-bit 62 ms 16", 2,0,1,0, 62, 1,6,0); live("H+ NEF 12-bit 58 ms 17", 2,0,1,0, 58, 1,7,0);
    live("H+ JPG 62 ms 16", 2,0,0,1, 62, 1,6,0); live("H+ JPG 58 ms 17", 2,0,0,1, 58, 1,7,0);
    live("H+ NEF 14-bit stock 11", 2,0,1,1, 89, 1,1,0); live("H+ elec NEF 12-bit 15", 2,2,1,0, 66, 1,5,0);
    live("H+ efcs NEF 12-bit 62 ms 16", 2,1,1,0, 62, 1,6,0); live("H+ efcs NEF 12-bit 58 ms 17", 2,1,1,0, 58, 1,7,0);
    live("CH NEF 12-bit mech 7.8", 1,0,1,0, 128, 7,8,1);
    live("H+ iv unread -> manual", 2,0,1,0, UINT32_MAX, 1,4,0); live("H+ 12-bit HLG -> CH 7.8", 2,0,1,0, 128, 7,8,1);
    /* Photo flicker reduction (#2445, 0x1F6E = 1) caps mechanical / EFCS H+ above 15 fps to 15; electronic unaffected */
    live_flk("H+ mech 62 ms flk on -> 15", 2,0,1,0, 1u, 62, 1,5,0);
    live_flk("H+ mech 58 ms flk on -> 15", 2,0,1,0, 1u, 58, 1,5,0);
    live_flk("H+ efcs 62 ms flk on -> 15", 2,1,1,0, 1u, 62, 1,5,0);
    live_flk("H+ efcs 58 ms flk on -> 15", 2,1,1,0, 1u, 58, 1,5,0);
    live_flk("H+ mech 50 ms flk on -> 15", 2,0,1,0, 1u, 50, 1,5,0);
    live_flk("H+ elec 58 ms flk on -> 17", 2,2,1,0, 1u, 58, 1,7,0);
    live_flk("H+ elec 62 ms flk on -> 16", 2,2,1,0, 1u, 62, 1,6,0);
    live_flk("H+ mech 66 ms flk on -> 15", 2,0,1,0, 1u, 66, 1,5,0);
    live_flk("H+ mech 71 ms flk on -> 14", 2,0,1,0, 1u, 71, 1,4,0);
    live_flk("H+ mech 14b 89 ms flk -> 11", 2,0,1,1, 1u, 89, 1,1,0);
    live_flk("H+ mech 58 ms flk unread 17", 2,0,1,0, UINT32_MAX, 58, 1,7,0);
    { burst_rd[BR_TONE] = 1u; burst_rd[BR_SUB] = 2u; burst_rd[BR_SHUT] = 0u; burst_rd[BR_RAW] = 1u; burst_rd[BR_ADBITS] = 0u;
      chk("H+ HLG iv addr = CH 12-bit row 0", burst_iv_addr() == IV_TABLE_VA ? mailbox_chars(1,4,0) : 0u, 1,4,0); burst_rd[BR_TONE] = 0u;
      burst_rd[BR_SHUT] = 1u; chk("H+ efcs 12-bit iv addr", burst_iv_addr() == IV_TABLE_VA + 16u + 8u ? mailbox_chars(1,4,0) : 0u, 1,4,0);
      burst_rd[BR_ADBITS] = 1u; burst_rd[BR_SHUT] = 2u; chk("H+ elec 14-bit iv addr", burst_iv_addr() == IV_TABLE_VA + 32u + 12u ? mailbox_chars(1,4,0) : 0u, 1,4,0); }
    for (int i = 0; i < BR_COUNT; ++i) burst_rd[i] = 0; burst_rd[BR_TIMER] = 1; burst_rd[BR_DELAY] = 2;
    flash_off = 1; chk("timer 10 flash off", mailbox_burst(burst_from_reads()), B, B, 0);
    shots("87 -> 0.1", 87, 43, 0, 0,1,1); shots("1 -> 0.1", 1, 0, 0, 0,1,1); shots("199 -> 0.1", 199, 0, 0, 0,1,1);
    shots("250 -> 0.2", 250, 0, 0, 0,2,1); shots("1234 -> 1.2", 1234, 43, 0, 1,2,1); shots("9999 -> 9.9", 9999, 0, 0, 9,9,1);
    shots("10000 -> 10", 10000, 0, 0, 1,0,0); shots("12345 -> 12", 12345, 0, 0, 1,2,0); shots("250000 -> 99", 250000, 0, 0, 9,9,0);
    flash_off = 0; shots("0 -> 0.0 (flash on)", 0, 0, 0, 0,0,1);
    flash_off = 1; shots("0 -> blank (flash off)", 0, 0, 0, B,B,0); flash_off = 0;
    shots("half buf 43", 87, 43, 0x01000000u, 4,3,0); shots("half buf 7", 87, 7, 0x01000000u, B,7,0);
    /* buffer <= 99: steady (not flashing even if flash_off were set) */
    { static const uint32_t steady[] = { 0u, 1u, 99u };
      static const unsigned exp_l[] = { 0xffu, 0xffu, 9u };
      static const unsigned exp_r[] = { 0u, 1u, 9u };
      for (size_t i = 0; i < 3; ++i) {
          char lbl[32];
          burst_rd[SH_REMAIN] = 87u; burst_rd[SH_BUFFER] = steady[i]; burst_rd[SH_HALF] = 0x01000000u;
          uint32_t c = shots_from_reads();
          snprintf(lbl, sizeof(lbl), "half buf %u steady flag", steady[i]);
          ok1(lbl, !shots_should_flash(c));
          flash_off = 0u; snprintf(lbl, sizeof(lbl), "half buf %u on", steady[i]); chk(lbl, mailbox_shots(c), exp_l[i], exp_r[i], 0);
          flash_off = 1u; snprintf(lbl, sizeof(lbl), "half buf %u steady", steady[i]); chk(lbl, mailbox_shots(c), exp_l[i], exp_r[i], 0);
      }
      flash_off = 0u; }
    /* buffer > 99: "99" flashing */
    { static const uint32_t over[] = { 100u, 150u, 225u, 999u };
      for (size_t i = 0; i < 4; ++i) {
          char lbl[32];
          burst_rd[SH_REMAIN] = 87u; burst_rd[SH_BUFFER] = over[i]; burst_rd[SH_HALF] = 0x01000000u;
          uint32_t c = shots_from_reads();
          snprintf(lbl, sizeof(lbl), "half buf %u flash flag", over[i]);
          ok1(lbl, shots_should_flash(c));
          flash_off = 0u; snprintf(lbl, sizeof(lbl), "half buf %u -> 99 on", over[i]); chk(lbl, mailbox_shots(c), 9,9,0);
          flash_off = 1u; snprintf(lbl, sizeof(lbl), "half buf %u -> blank off", over[i]); chk(lbl, mailbox_shots(c), B,B,0);
      }
      flash_off = 0u; }
    /* transitions: 100 -> 99 -> 100, release to remain, and mode switching / stop */
    { disp_mode = DISP_SHOTS;
      burst_rd[SH_REMAIN] = 1234u; burst_rd[SH_HALF] = 0x01000000u;
      burst_rd[SH_BUFFER] = 100u; shots_code = shots_from_reads(); flash_off = 1u;
      chk("trans 100 blank", mailbox_wanted(), B,B,0);
      burst_rd[SH_BUFFER] = 99u; shots_code = shots_from_reads();
      if (!shots_should_flash(shots_code)) flash_off = 0u;
      ok1("trans 100->99 clears flash", flash_off == 0u && !shots_should_flash(shots_code));
      chk("trans 99 steady", mailbox_wanted(), 9,9,0);
      burst_rd[SH_BUFFER] = 100u; shots_code = shots_from_reads();
      if (!shots_should_flash(shots_code)) flash_off = 0u;
      ok1("trans 99->100 resumes flash", shots_should_flash(shots_code) && flash_off == 0u);
      chk("trans 100 on", mailbox_wanted(), 9,9,0);
      flash_off ^= 1u; chk("trans 100 off", mailbox_wanted(), B,B,0);
      burst_rd[SH_HALF] = 0u; shots_code = shots_from_reads();
      if (!shots_should_flash(shots_code)) flash_off = 0u;
      ok1("release clears flash", flash_off == 0u && !shots_should_flash(shots_code));
      chk("release -> 1.2", mailbox_wanted(), 1,2,1);
      /* mode switching out of flashing buffer */
      burst_rd[SH_HALF] = 0x01000000u; burst_rd[SH_BUFFER] = 150u;
      shots_code = shots_from_reads(); flash_off = 1u;
      disp_mode = DISP_APERTURE; flash_off = 0u;
      ok1("switch to aperture -> TABR", mailbox_wanted() == (uint64_t)ZF_TOPBATT_MAGIC_RESTORE && flash_off == 0u);
      disp_mode = DISP_SHOTS; flash_off = 1u;
      disp_mode = DISP_BATTERY; battery_pct = 84u; flash_off = 0u;
      chk("switch to battery -> 84", mailbox_wanted(), 8,4,0);
      disp_mode = DISP_SHOTS; flash_off = 1u;
      disp_mode = DISP_BURST; burst_code = 140u; flash_off = 0u;
      chk("switch to burst -> 14", mailbox_wanted(), 1,4,0);
      disp_mode = DISP_SHOTS; flash_off = 1u;
      stopping = 0u; mach_handle = 0u; begin_stop(1000u);
      ok1("begin_stop clears flash", stopping == 1u && flash_off == 0u);
      stopping = 0u; disp_mode = DISP_BATTERY; }
    shots("other bytes only", 1234, 43, 0x00ffffffu, 1,2,1); shots("unread remain", UINT32_MAX, 43, 0, D,D,0);
    shots("half unread -> remain", 5600, 43, UINT32_MAX, 5,6,1);
    /* one zfts.sel: remove paths, migration from numbered files */
    { char t[32], nm[16]; uint32_t n = sel_path(t, sizeof(t), SEL_FILE);
      ok1("main path", strcmp(t, "A:\\FENESTRA\\zfts.sel") == 0 && n == 21u);
      sel_name(nm, 0x1fu); n = sel_path(t, sizeof(t), nm);
      ok1("numbered path fits", strcmp(t, "A:\\FENESTRA\\zfts001f.sel") == 0 && n == 25u && n <= MEM_BYTES - LEG_OFF); }
    files_handle = 5u; rm_handle = 9u;
    save_pending = 0u; have_main = 0u; sel_last1 = 4u; sel_scan_done();
    ok1("numbered only: save zfts.sel, delete 4", save_pending == 1u && leg_n == 4u);
    save_pending = 0u; have_main = 1u; sel_last1 = 3u; sel_scan_done();
    ok1("zfts.sel + numbered: keep, delete 3", save_pending == 0u && leg_n == 3u);
    save_pending = 0u; have_main = 1u; sel_last1 = 0u; sel_scan_done();
    ok1("zfts.sel only: nothing", save_pending == 0u && leg_n == 0u);
    rm_handle = 0u; save_pending = 0u; have_main = 0u; sel_last1 = 2u; sel_scan_done();
    ok1("no remove: first zfts.sel, numbered kept", save_pending == 1u && leg_n == 0u);
    files_handle = 0u; save_pending = 0u; have_main = 0u; sel_last1 = 2u; sel_scan_done();
    ok1("no card.files: nothing", save_pending == 0u);
    printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
