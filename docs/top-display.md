<p align="right"><b>English</b> | <a href="top-display.zh-CN.md">简体中文</a></p>

# Nikon Zf C 3.01 top display: how it is driven

Notes behind zf-topbatt. Addresses are EXPEED virtual addresses in the C 3.01 EG image (load base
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
  mailbox characters to body `+0x24`, `+0x26` and the dot attribute to `+0x28`, performs the
  displaced store and branches back to `0x40FE169C`. It uses only `x9`, `x10` and the flags.
- Entry B replaces `tbz w0, #0, 0x408851F8` at `0x408851E8`. A stock "changed" result is kept.
  Otherwise, for the record with id 5, it compares the characters last sent (body `+0x24/+0x26/+0x28`)
  with the wanted ones and, if they differ, continues on the stock "set dirty" path.
- Mailbox at `0x4127E080`, 8 bytes, written by the module in one 8-byte store:
  `"TABT"` + left + right + dot attribute + digit-attribute override (0 = keep stock), or
  `"TABR"` = return to the stock characters.
- Remembered choice (module only, the stub never reads it): 8 bytes at cave `+0x1F8`
  (`0x4127E1F8`), `"TBSL"` + choice (0 aperture, 1 battery). It survives a module restart and is
  zero after a power cycle; when present it wins over the newest `FENESTRA/zftbNNNN.sel`.
