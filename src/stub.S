/* zf-topbatt cave stubs (Nikon Zf C3.01).
 *
 * The EXPEED sends the top-display state to the body MCU as family 8 / kind 5 (240 B).
 * Top-display manager 0x0A02ADB498, one record (0x0A02ADB318, id 5). Each update cycle:
 *   0x40884D60 clears record dirty [rec+4]; 0x408851CC.. calls the updater rec[+0x18]
 *   (0x408866EC) and sets dirty when it returns 1 (0x408851E8 / 0x408851F4); the send loop
 *   0x4088504C sends dirty records through 0x40FE82D4 -> serializer 0x40FE10B8, which builds
 *   the body in 0x0A03F16B64 from the source 0x0A02ADB5F8 (+0x14 left char, +0x16 right
 *   char, +0x18 dot attribute -> body +0x24 / +0x26 / +0x28).
 *
 * Entry A (cave + 0x000), hook 0x40FE1698 `str x20,[x19]`: the serializer has built the
 *   body (x20). Copy the mailbox characters in, run the displaced store, join 0x40FE169C.
 *   Touches x9, x10, NZCV only (dead in the epilogue).
 * Entry B (cave + 0x100), hook 0x408851E8 `tbz w0,#0,0x408851F8`: the updater result.
 *   Stock result 1 -> dirty (as stock). Otherwise, for the kind-5 record only, mark it
 *   dirty when the last-sent body differs from what should be shown: mailbox chars for
 *   "TABT", the stock source chars for "TABR"; no other value forces anything. Converges after one send; never writes
 *   memory itself. Touches x9..x15, NZCV (dead: x8/x9 are reloaded at both targets, the
 *   loop calls blr every iteration).
 *
 * Mailbox (8 B at cave + 0x80; module: one 8-byte FX_MACHINE_WRITE; stubs: one 8-byte load):
 *   [0..3] magic 0x54424154 ("TABT") = show the chars below;
 *          0x52424154 ("TABR") = restore: entry B re-sends until the stock chars are shown;
 *          anything else = stock behaviour
 *   [4] left char  [5] right char (MCU font: 0..9, 0x2A 'F', 0x30 'L', 0x65 '-', 0xFF blank)
 *   [6] decimal point: 0 = off; non-zero = on, with the attribute the camera gave the digits
 *       (body +0x25), as stock does: 0x4088D054 sets the digit attributes and a non-zero dot
 *       attribute to the same value, 1 (always lit) or 3 (lit while the MCU's display condition
 *       holds), by camera state. A fixed 3 left the dot dark on a real body.
 *   [7] non-zero: digit attributes for body +0x25 / +0x27; 0 keeps stock
 */
        .extern JOIN_A                  /* 0x40FE169C (ld --defsym) */
        .extern SKIP_B                  /* 0x408851F8 */
        .extern SET_B                   /* 0x408851EC */
        .set    MAGIC_LO, 0x4154
        .set    MAGIC_HI, 0x5442
        .set    MAGIC_RESTORE_HI, 0x5242     /* 0x52424154 "TABR" */
        .text
        .global _start
_start:                                 /* entry A */
        ldr     x9, mbox
        movz    w10, #MAGIC_LO
        movk    w10, #MAGIC_HI, lsl #16
        cmp     w9, w10
        b.ne    1f
        lsr     x10, x9, #32
        strb    w10, [x20, #0x24]
        lsr     x10, x9, #40
        strb    w10, [x20, #0x26]
        lsr     x10, x9, #56
        cbz     w10, 2f
        strb    w10, [x20, #0x25]
        strb    w10, [x20, #0x27]
2:      ubfx    x10, x9, #48, #8        /* dot wanted? */
        cbz     w10, 3f
        ldrb    w10, [x20, #0x25]       /* on: same attribute as the digits */
3:      strb    w10, [x20, #0x28]
1:      str     x20, [x19]
        b       JOIN_A

        .balign 128
mbox:   .quad   0

        .balign 256
entry_b:
        tbnz    w0, #0, 9f              /* stock: changed */
        ldr     x9, [x22, #0x138]       /* records */
        add     x9, x9, x25             /* this record */
        ldrb    w10, [x9]
        cmp     w10, #5
        b.ne    8f                      /* not the kind-5 record */
        ldr     x10, mbox
        movz    w11, #MAGIC_LO
        movk    w11, #MAGIC_HI, lsl #16
        cmp     w10, w11
        b.ne    1f
        ubfx    x12, x10, #32, #8       /* wanted left  */
        ubfx    x13, x10, #40, #8       /* wanted right */
        ubfx    x14, x10, #48, #8       /* wanted dot: 0, or the digit attribute sent with it */
        movz    x11, #0x6B88            /* last-sent body + 0x24 = 0x0A03F16B88 */
        movk    x11, #0x03F1, lsl #16
        movk    x11, #0x000A, lsl #32
        cbz     w14, 4f
        ldrb    w14, [x11, #1]          /* body +0x25 */
        b       4f
1:      movk    w11, #MAGIC_RESTORE_HI, lsl #16
        cmp     w10, w11
        b.ne    8f                      /* no request: stock behaviour only */
        movz    x11, #0xB60C            /* stock source 0x0A02ADB60C */
        movk    x11, #0x02AD, lsl #16
        movk    x11, #0x000A, lsl #32
        ldrb    w12, [x11]
        ldrb    w13, [x11, #2]
        ldrb    w14, [x11, #4]
3:      movz    x11, #0x6B88            /* last-sent body + 0x24 = 0x0A03F16B88 */
        movk    x11, #0x03F1, lsl #16
        movk    x11, #0x000A, lsl #32
4:      ldrb    w15, [x11]
        cmp     w15, w12
        b.ne    9f
        ldrb    w15, [x11, #2]
        cmp     w15, w13
        b.ne    9f
        ldrb    w15, [x11, #4]
        cmp     w15, w14
        b.ne    9f
8:      b       SKIP_B
9:      b       SET_B
