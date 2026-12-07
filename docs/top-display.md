<p align="right"><b>English</b> | <a href="top-display.zh-CN.md">简体中文</a></p>

# Nikon Zf C 3.01 top display: how it is driven

Notes behind zf-topscreen (module id `zf-topscreen`, formerly `zf-topbatt`). Addresses are EXPEED virtual addresses in the C 3.01 EG image (load base
`0x40160000`) and body-MCU (ExMCU, Cortex-M4, flash base `0x08000000`) addresses. They were found
by static disassembly and by watching memory writes in the zf-qemu emulator, which runs the
camera's own MCU firmware next to the EXPEED firmware.

## Panel

Two seven-segment digits. The left digit has a decimal point ("8+7 segments, one dot"). The body
MCU drives the panel over its SPI2 (chip select PA4, display enable PE8): command `0xA0` followed by
two RAM bytes holding 16 segment bits.

## Body MCU side

- The MCU keeps a 242-byte display record (240-byte message body plus two bytes) and renders it
  in its display task (task name `DspDa`).
- Characters at record `+0x24` (left digit) and `+0x26` (right digit), attributes at `+0x25` / `+0x27`,
  decimal-point attribute at `+0x28`, an auxiliary segment attribute at `+0x2D`.
- Attribute values: `1` on, `2` off, `3` / `4` on depending on two MCU state flags (stock uses `3`
  for the aperture), `0` off.
- Character codes go through a lookup table (`0x08050670`) to a 7-segment font (`0x0805076A`):
  `0x00`–`0x09` = digits, `0x2A` = F, `0x30` = L, `0x65` = `-`, `0xFF` = blank (no segments).
  The font also has A, b, C, c, d, E, G, H, I, J, n, O, o, P, r, S, t, u, U, y.
- Segment list → panel bits: `0x0802EF88`, using the bit table at `0x080506DC`.

## EXPEED side

| What | Address |
|---|---|
| Top-display manager | `0x0A02ADB498` |
| Its record table (one record, message id 5) | `0x0A02ADB318`; dirty byte at `+4` |
| Update cycle: clear dirty bytes | `0x40884D60` |
| Updater per record (`rec+0x18`), result decides dirty | call at `0x408851E4`, test at `0x408851E8`, set at `0x408851F4` |
| Send loop: send every dirty record | `0x4088504C` → generic MCU send `0x40FE82D4` |
| Kind-5 serializer (`.rodata` table entry `0x43E98D88`) | `0x40FE10B8`; epilogue `0x40FE1698` |
| Kind-5 body buffer | `0x0A03F16B64` (body `+0x24..+0x28` = characters/attributes above) |
| Source state written by the aperture formatter (`0x4088C8B0`) | `0x0A02ADB5F8` (`+0x14` left char, `+0x16` right char, `+0x18` dot) |
| Battery percentage (`BatteryCheckService`, u32 0–100) | `0x0A03C96F44` |

On the message link the body travels as family 8, route 2, kind 5, 240 bytes. In the emulator the
update cycle runs about 4–5 times a second and the decision about 7 times a second.

## Why a hook and not a data write

The aperture formatter rewrites the source characters only when the aperture changes, while the
serializer copies them into every message. A module that only wrote the source bytes would race
the formatter and the display would flicker back to the aperture. The serializer is the single
place where the outgoing characters can be replaced, and the dirty decision is the only place
where a re-send can be requested in step with the camera's own update cycle (a dirty byte written
from outside is cleared at the start of the next cycle).

## Stub (src/stub.S)

- Entry A replaces `str x20, [x19]` at `0x40FE1698`. `x20` holds the finished body. It copies the
  mailbox characters to body `+0x24`, `+0x26`; if the mailbox asks for the dot it copies the
  digits' attribute (body `+0x25`) to `+0x28`, else writes 0; then it performs the
  displaced store and branches back to `0x40FE169C`. It uses only `x9`, `x10` and the flags.
- Entry B replaces `tbz w0, #0, 0x408851F8` at `0x408851E8`. A stock "changed" result is kept.
  Otherwise, for the record with id 5, it compares the characters last sent (body `+0x24/+0x26/+0x28`)
  with the wanted ones and, if they differ, continues on the stock "set dirty" path.
- Mailbox at `0x4127E080`, 8 bytes, written by the module in one 8-byte store:
  `"TABT"` + left + right + dot (0 off, non-zero on) + digit-attribute override (0 = keep stock), or
  `"TABR"` = return to the stock characters.
- Remembered choice (module only, the stub never reads it): 8 bytes at cave `+0x1F8`
  (`0x4127E1F8`), `"TBSL"` + choice (0 aperture, 1 battery, 2 burst speed, 3 shots left). It survives a module restart and is
  zero after a power cycle; when present it wins over `FENESTRA/zfts.sel`.

## Burst speed inputs

The firmware keeps camera settings in a Data Store: an item descriptor table at `0x43DC37C8`
(stride `0x18`: type u32, size u32, RAM address u64, ROM default u64). Burst speed reads these
u32 items (the module only reads them). They were found by changing each setting in zf-qemu and
comparing the store before and after; the descriptor index and RAM address are the same in the
stock C 3.01 EG and in the Fenestra cores.

| Item | RAM address | Values |
|---|---|---|
| #88 release mode | `0x0A03E4A87C` | 0 single frame, 1 continuous or self-timer |
| #89 self-timer | `0x0A03E4A880` | 1 self-timer (release mode stays 1) |
| #2373 continuous mode | `0x0A03E5C250` | 0 CL, 1 CH, 2 CH extended, 3 C30, 6 C15 (stale in S) |
| #913 d1 CL speed | `0x0A03E4E814` | fps − 1 (0–6) |
| #2565 shutter in use | `0x0A03E5C568` | 0 mechanical, 1 electronic front-curtain, 2 electronic (silent mode) |
| #2357 RAW recorded | `0x0A03E5C204` | 1 NEF or NEF + JPEG/HEIF, 0 JPEG/HEIF |
| #322 tone mode | `0x0A03E4AF48` | 0 SDR, 1 HLG |
| #906 c2 self-timer delay | `0x0A03E4E7F8` | 0 / 1 / 2 / 3 = 2 / 5 / 10 / 20 s |
| #156 RAW bit depth (`0x0600040A`, no Zf menu) | `0x0A03E4AB2C` | 1 14-bit (default), 0 12-bit (set in H+ by zf-burst) |
| #2445 effective Photo flicker reduction (`0x1F6E`) | `0x0A03E5C378` | 0 off/inactive (default), 1 active (mechanical / EFCS when *Photo flicker reduction* `#193` `0x0600042F` is On) |

In CH and CH extended the module also reads the frame interval the firmware uses, from the
interval table in `.data` at `0x0A02B71FD0`: 3 rows (shutter in use) × {CH, CH extended} ×
{12-bit, 14-bit}, u32 ms, the word at `0x0A02B71FD0 + 16·shutter + 8·extended + 4·(14-bit)`.
The 14-bit column applies to NEF at bit depth 1; JPEG / HEIF and 12-bit NEF use the 12-bit
column. Stock values:

| Shutter | CH 12-bit | CH 14-bit | CH ext. 12-bit | CH ext. 14-bit |
|---|---|---|---|---|
| mechanical | 128 | 144 | 71 | 89 |
| EFCS | 106 | 121 | 71 | 89 |
| electronic | 100 | 152 | 66 | 120 |

At the stock value (or a value outside 20–2000 ms) the module shows the manual's rate for that
cell; otherwise it shows 1000 / ms (zf-burst writes 66, 62 or 58 ms into the 12-bit CH extended
words: `15`, `16`, `17`). When `#2445` is `1` (effective *Photo flicker reduction* active) in mechanical
or EFCS CH extended, rates above `15` fps are capped to `15` because AC brightness-peak sync
quantizes mechanical/EFCS releases to `8 × 8.33 ms = 66.7 ms` (15.0 fps) at 60 Hz mains (and slower
at 50 Hz). HLG uses the CH columns, as the camera does.

The PTP still-capture-mode getter (`0x4085ADD0`, table `0x43ECF424`) reads the same three
release-mode items. The d6 *Shutter type* setting itself is item #1135 (`0x0A03E4EBDC`: 0
mechanical, 1 EFCS, 2 Auto); the module uses #2565 instead, so Auto follows the camera's choice.

Burst speed below 10 fps is `x.y` with the dot (mailbox byte 6 = 1, e.g. `7.8`); CL and rates of
10 fps and above are whole numbers without the dot.
The self-timer delay flashes by alternating the characters with two blanks (`0xFF`) every 0.5 s;
entry B re-sends on each change.

## Shots-left inputs

The rear screen's bottom-right counter is formatted by `0x4042BCF0` from the live HUD state at
`0x0A0341C9B0` (code identical in the stock C 3.01 EG and the Fenestra cores). If byte `+0x3F` is
non-zero (shutter half-pressed) it prints `"r%03d"` of `+0x1C8` (buffer, capped at 999);
otherwise it prints the remaining count `+0x1BC` (`"%d"`, `"%d.%dk"`, `"%dk"`). The HUD copies
its counts from the Data Store; the module reads the Data Store items and only the half-press
byte from the HUD state:

| Input | Address | Values |
|---|---|---|
| Data Store #2666 shots left | `0x0A03E5C6AC` | u32 count |
| Data Store #2668 buffer | `0x0A03E5C6B4` | u32 count |
| HUD half-press byte `+0x3F` | `0x0A0341C9EF` (read as the top byte of the word at `0x0A0341C9EC`) | 0 released, non-zero half-pressed |

In zf-qemu (RAW, H+) these read 87 / 43 and the rear counter showed `87` / `r043`; with JPEG fine
246 / 50 and `246` / `r050`. The half-press byte followed MCU pin PG1 (release-half contact).
Below 10,000 the mailbox asks for the dot (`x.y`), from 10,000 not. 1–199 shots give `0.1`;
0 shots alternate `0.0` with two blanks every 0.5 s. Buffer counts above 99 alternate `99` with
two blanks every 0.5 s.

## Decimal-point attribute

Stock never chooses the dot attribute on its own. The aperture table (`0x447D4368`, 6-byte entries)
gives dot 1 or 0, and `0x4088D054` then sets the digit attributes (source `+0x15`, `+0x17`) and,
if the dot is non-zero, the dot attribute (`+0x18`) to the same value: 1 (always lit) when camera
state item `0x20` is 2 or 3 or item `0xE6` is 3, otherwise 3 (lit while the body MCU's display
condition holds). v0.2.0 sent a fixed 3; zf-qemu lit it, but on a real Zf the dot stayed dark
while the digits (stock attribute) were lit, so `7.0` read as `70`. Since v0.3.0 the stub copies
the digits' attribute into the dot, exactly as stock does.
