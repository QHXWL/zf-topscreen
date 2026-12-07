<p align="right"><b>English</b> | <a href="README.zh-CN.md">简体中文</a></p>

# zf-topscreen — battery, burst speed and shots left on the Nikon Zf top display

> [!NOTE]
> **Unified 11-module suite:** This module is now also included in the unified **[QHXWL/zf-mods](https://github.com/QHXWL/zf-mods)** repository (`v0.1.0`+), alongside N-RAW / Open Gate, ProRes RAW, ProRes 422, Log3G10 / S-Log3, Anamorphic Desqueeze, and all other Nikon Zf C 3.01 Fenestra modules in one combined release.

A [Fenestra](https://github.com/WonderLantern/Fenestra) `.wlm` module for the **Nikon Zf, firmware C 3.01**
(module file `zf-topscreen.wlm`, module id `zf-topscreen`; earlier versions were called `zf-topbatt`). The Zf's two-digit segment display on top of the camera normally shows the aperture. This module
lets you choose what it shows instead:

| Mode (menu **Top display**) | What the top display shows | Example |
|---|---|---|
| `Battery %` (default) | battery level | `84`, `FL` = 100 % |
| `Burst speed` | frames per second of the current release mode and settings; the self-timer delay, flashing | `7.8`, `14`, `30` |
| `Shots left (K)` | shots left on the card in thousands; the buffer while the shutter is half-pressed | `1.2`, `12`; `43` |
| `Aperture (stock)` | the aperture, as without the module | `5.6` |

<p align="center"><img src="docs/images/zf-top-display-84.webp" width="420" alt="Nikon Zf top display showing 84 (battery 84 %) with zf-topscreen"></p>
<p align="center"><em>Zf top display with zf-topscreen: battery at 84 %.</em></p>

The module only changes those two digits and the decimal point; it adds nothing to the rear
LCD, EVF, or HDMI output. It works in every mode in which the camera updates the top display
(photo and movie, all exposure modes, menus, lens and aperture changes), and it can be loaded
together with other modules, including a separate rear-LCD/EVF battery module. The choice is
remembered across power-off.

> [!WARNING]
> Firmware modules run with full privileges inside the camera firmware. A fault can freeze or
> crash the camera, corrupt a memory card, or require removing the battery. You use it at your
> own risk; see [Disclaimer](#disclaimer).

## Features

### Battery %

| Battery | Top display |
|---|---|
| 100 % | `FL` |
| 10–99 % | two digits, e.g. `87` |
| 0–9 % | blank + digit, e.g. ` 7` |
| no valid reading yet | `--` |

The level is read twice a second. A reading outside 0–100 is ignored and the last valid value
stays on the display.

### Burst speed

The frame rate (frames per second) that the current settings give, using the fixed combinations
listed in Nikon's Zf reference manual. Rates below 10 fps show the decimal point, as in the
manual:

| Release mode and shutter | NEF (RAW), NEF + JPEG/HEIF | JPEG or HEIF |
|---|---|---|
| S (single frame) | `--` | `--` |
| CL | ` 1`–` 7`, the d1 *CL mode shooting speed* | same |
| CH, mechanical shutter | `7.0` | `7.8` |
| CH, electronic front-curtain shutter | `8.2` | `9.4` |
| CH, electronic shutter (silent mode) | `6.5` | `10` |
| CH extended (H+), mechanical or electronic front-curtain | `11` | `14` |
| CH extended (H+), electronic shutter | `8.3` | `15` |
| C15 | `15` | `15` |
| C30 | `30` | `30` |
| Self-timer | c2 *Self-timer delay*, flashing: ` 2`, ` 5`, `10`, `20` | same |

- CL shows a whole number (` 5`) without the point; 10 fps and above show two digits (`14`).
- With *Tone mode* set to HLG, CH extended runs at the CH rates, as in the manual.
- The shutter is the one the camera is using now, so with d6 *Shutter type* = Auto the rate
  follows the shutter the camera picks. Silent mode uses the electronic shutter.
- With the self-timer selected, the display flashes the delay (on and off every half second)
  instead of a rate.
- These are the manual's maximum rates. The real rate can be lower, for example at slow shutter
  speeds or when the buffer fills.
- With [zf-burst](https://github.com/QHXWL/zf-burst-precapture), CH and CH extended follow the camera's live
  settings instead of the fixed table: H+ with 12-bit NEF shows `14` (the JPEG column, since the NEF
  is 12-bit), and with zf-burst's *H+ speed* set to 15, 16, or 17 fps (`66 / 62 / 58 ms`) it shows
  `15`, `16`, or `17`. The module reads the RAW bit depth and the frame interval the firmware is using
  (1000 / interval in ms); when the interval is Nikon's own value it shows the manual's rate, as above.
- With *Photo flicker reduction* On in mechanical or EFCS H+, rates above 15 fps (such as zf-burst's
  16 or 17 fps) are capped to `15` on the display, because AC brightness-peak sync quantizes 62 / 58 ms
  to `8 × 8.33 ms = 66.7 ms` (15.0 fps) at 60 Hz mains (and slower at 50 Hz; turn *Photo flicker
  reduction* Off for full 16–17 fps). Electronic shutter (silent mode) is unaffected.
- A setting the module does not recognise shows `--`.

### Shots left (K)

The number of shots left on the card in thousands, the same count as the rear screen's
bottom-right counter:

| Shots left | Top display |
|---|---|
| 0 (card full) | `0.0`, flashing |
| 1–9,999 | `x.y` with the decimal point always on: x = thousands, y = hundreds, rounded down (`1,234` → `1.2`, `250` → `0.2`); anything below 200 shows `0.1`, so `0.0` always means no shots left |
| 10,000–99,999 | two digits of thousands, no decimal point (`12,345` → `12`) |
| 100,000 or more | `99` |
| no count available | `--` |

While the shutter button is **half-pressed**, the display shows the buffer instead (the number
the rear counter shows as `r…`): a whole number of shots, one digit = one shot (` 7`, `43`,
`99`; above 99 it shows `99` flashing). It has no decimal point, so it cannot be mistaken for the `x.y` count.
Release the button and the display returns to shots left. This mode is read five times a second
so the buffer appears promptly on a half-press.

### Aperture (stock)

The camera's own aperture display, unchanged. The hooks stay installed but pass the stock
characters through.

## Requirements

- Nikon Zf with firmware **C 3.01**.
- Fenestra from [WonderLantern/Fenestra](https://github.com/WonderLantern/Fenestra), version
  `v0.1.0-2-g67ca45f` (commit [`67ca45f`](https://github.com/WonderLantern/Fenestra/commit/67ca45f4a6d49a095ddf7ddb1dccd5954a56c780)), target `zf-c301`.
- An exFAT memory card with the `FENESTRA` folder Fenestra uses.

The module checks the firmware before it changes anything: it reads both code words it hooks and
only proceeds if each holds the expected C 3.01 instruction (or its own earlier hook). Otherwise it
shows "Preflight guard (stock kept)" on its page and leaves the camera untouched.

## Install

1. Download `zf-topscreen.wlm` from the [Releases](../../releases) page (or build it, below).
2. Copy it to `FENESTRA/zf-topscreen.wlm` on the card.
   On macOS copy without extended attributes and remove AppleDouble files — Fenestra treats a
   `._zf-topscreen.wlm` file as a module and refuses to load modules if one is present:
   ```sh
   COPYFILE_DISABLE=1 cp -X zf-topscreen.wlm "/Volumes/<card>/FENESTRA/"
   find "/Volumes/<card>/FENESTRA" -name '._*' -delete
   ```
3. Start Fenestra on the camera as usual. Within about half a second the top display switches
   to the battery level (or to the mode you chose last time).

To disable it, rename the file to `zf-topscreen.wlm.disabled` or use Fenestra's module manager.

**Upgrading from `zf-topbatt` (v0.1.0 / v0.2.0):** remove `zf-topbatt.wlm` from `FENESTRA/` or rename
it to `zf-topbatt.wlm.disabled`; both modules hook the same display code, so only one may be
enabled. The saved choice moves to a new file (`zfts.sel`); old `zftbNNNN.sel` files are ignored
and may be deleted.

## Menu

Page **Top screen** in the Fenestra menu (menu text on the camera is in English):

- **Top display**: `Aperture (stock)`, `Battery %` (default), `Burst speed` or `Shots left (K)`.
  A change takes effect within about half a second.
- **Status**: the value being shown (battery, burst rate, self-timer delay, shots left or
  buffer) and whether both hooks are live. "not saved" means the choice could not be written to
  the card.

The choice is remembered across power-off in one small file, `FENESTRA/zfts.sel` (text
`zf-topscreen m=3`; 0 = aperture, 1 = battery, 2 = burst speed, 3 = shots left), rewritten on each
change and applied at start before the hooks are installed. Fenestra's card access can only create
files, so the module deletes the old file first with the camera's own card delete function.
Versions up to v0.4.0 created a new `zftsNNNN.sel` for every change: at the first start of this
version the newest of those is applied and saved as `zfts.sel`, and the numbered files are deleted.
After a module restart without a power-off the module keeps the choice it had in memory.

When Fenestra stops the module, it puts the aperture back on the display and removes its hooks.

## How it works

On the Zf the top display is driven by the body microcontroller. The main processor only sends
it a "top display state" message (MCU message family 8, kind 5) containing the two characters
and the decimal point to show; the microcontroller looks them up in its own 7-segment font and
drives the panel.

The module installs two one-instruction hooks that branch to a 428-byte stub in an unused,
zero-filled page of DRAM-backed code (`0x4127E000`):

- **A** — at the end of the routine that builds the kind-5 message (`0x40FE1698`): writes the
  module's characters over the aperture characters. Every send of this message goes through that
  one routine, so the module's value is used in every mode and state in which the camera updates
  the top display.
- **B** — at the top-display update decision (`0x408851E8`): if the characters on the display
  differ from the wanted ones, it asks the camera's own update loop to send the message again.
  New values therefore appear without waiting for the aperture to change. B never writes memory
  itself and stops requesting sends once the display matches.

The module itself only reads camera values and never changes them:

| Mode | Values read | How often |
|---|---|---|
| Battery % | `BatteryCheckService` battery percentage | twice a second |
| Burst speed | ten items from the firmware's settings store: release mode, self-timer, continuous mode, CL speed, shutter in use, RAW recorded, tone mode, self-timer delay, RAW bit depth, effective Photo flicker reduction; and, in CH / CH extended, the frame interval in use from the firmware's interval table | twice a second |
| Shots left (K) | shots-left and buffer counts from the settings store, and the half-press byte that the camera's own rear counter uses to switch to `r…` | five times a second |

It turns the values into two characters plus the decimal point and hands them to the stub
through an 8-byte mailbox. The stub lights the point with the same attribute the camera gives
the digits, as the stock aperture display does, so the point is lit exactly when the digits are. Addresses and encodings: [docs/top-display.md](docs/top-display.md).

Resources: Fenestra services `core.translation`, `core.machine`, `card.files` (optional: without
it the choice is not remembered) and `core.memory` (one 64-byte path buffer for the card delete
function `0x402E6B78`, checked by two instruction words; without it the choice is written once and
not updated), one 4 KiB code page (`0x4127E000`), default stacks.

## Build

Build with the Fenestra version above, an AArch64 cross compiler and GNU binutils for AArch64
(2.42 reproduces the released `.wlm`).

```sh
# optional: regenerate the stub header (checked in) and check the hook sites in your own EG
python3 tools/generate_payload.py --binutils-prefix aarch64-linux-gnu- --eg /path/to/zf-c301.eg.bin

# in the Fenestra checkout
mkdir -p modules/zf-topscreen && cp /path/to/zf-topscreen/src/* modules/zf-topscreen/
python3 host/build_sdk_module.py modules/zf-topscreen/module.c \
    --id zf-topscreen --target zf-c301 --output-dir build/zf-topscreen
```

`--eg` takes a decrypted Zf C 3.01 EG payload that you extracted from your own firmware; no Nikon
firmware is included here.

The display logic (every burst-speed table row, the shots-left and buffer formats) has a host
unit test that needs no camera or emulator:

```sh
cc -std=c11 -w -I src -I /path/to/Fenestra/include -o test_display tests/test_display.c && ./test_display
```

## Test status

| Check | Result |
|---|---|
| Hook sites, stub joins and top-display code match the C 3.01 firmware (stock EG and two Fenestra cores) | passed (`tools/generate_payload.py --eg …`) |
| Only one routine in the image builds the kind-5 message | passed (same tool) |
| `.wlm` package validation for `zf-c301` | passed |
| Visible strings use only characters the camera font draws in every UI language (the Chinese, Japanese and Korean fonts lack `$ & ' < = ? @ \ ^ _` `` ` `` `j q { \| } ~`); v0.3.2 changed the hint `FL = 100%` to `FL: 100%` | passed |
| Host unit test `tests/test_display.c`: every burst-speed table row (all three shutters, NEF / JPEG, HLG, C15, C30, self-timer on / off phases, unknown values) and the shots-left / buffer formats (`0.0` flashing, `0.1`, `1.2`, `9.9`, `10`, `12`, `99`, ` 0`, ` 1`, ` 7`, `43`, `99` steady, `99` flashing above 99, transitions and mode switching, `--`); burst below 10 fps as `x.y` with the point (`7.0`, `7.8`, `8.2`, `9.4`, `6.5`, `8.3`) | passed |
| zf-qemu with the real body-MCU firmware drawing the panel, battery mode: hooks installed after activation; battery value replaces the aperture and stays through aperture changes (f/16, f/1.2, f/5.6), the photo/movie switch, menu open/close and playback (the panel itself is off while playback is shown, as on stock firmware) | passed |
| zf-qemu, panel segments for `FL`, ` 7`, `--`, `42`, `63` (from forced mailbox values and forced battery readings 100 / 7 / 63); battery 255 ignored | passed |
| zf-qemu, "Aperture (stock)": display returns to `5.6` with its decimal point | passed |
| zf-qemu, remembered choice: menu change writes the first save file; after a power cycle it is applied before the hooks are installed; newest of 7 files wins; after a module restart the RAM copy wins | passed |
| zf-qemu, burst speed (v0.3.0, whole numbers): the MCU drew `--` (S and unknown values), ` 1`, ` 5`, ` 7` (CL), ` 7`, ` 8` (CH NEF / JPEG), `11`, `14` (CH extended NEF / JPEG), ` 7`, ` 8` (CH extended + HLG), `15` (C15), `30` (C30); self-timer delays 2 / 5 / 10 / 20 s flash; a `zfts0000.sel` with `m=2` is applied at start. The firmware recomputes the shutter-in-use value, so the EFCS and electronic rows are covered by the host test | passed |
| zf-qemu, shots-left inputs: with RAW the settings store held 87 shots left / buffer 43 and the rear counter showed `87` / `r043`; with JPEG fine 246 / 50 and `246` / `r050`; the half-press byte followed the shutter's half-press contact | passed |
| zf-qemu, shots left: the MCU drew `0.1` for 87 shots, `43` (buffer) while the half-press contact was held and `0.1` again after release; forced counts 1,234 → `1.2`, 12,345 → `12`, 0 → the blank phase of the flashing `0.0` | passed |
| zf-qemu, decimal point: the dot sent to the MCU carries the digits' attribute, 3 by default and 1 after forcing the camera's digit attribute to 1; the panel drew the point in both states | passed |
| zf-qemu, menu: Burst → Battery → Burst → Shots left wrote `zfts0001.sel` … `zfts0003.sel` (`m=1`, `m=2`, `m=3`) | passed |
| Nikon Zf C 3.01 with Fenestra (real camera), battery mode | passed |
| v0.2.0 on a real camera: burst and shots-left values right, but the decimal point stayed dark (`7.0` read as `70`); fixed in v0.3.0 by giving the point the digits' attribute | found on camera |
| v0.3.0 (zf-topscreen) on a real camera: decimal point lit | passed |
| zf-qemu, v0.3.1 burst speed: the MCU drew `7.0` (CH NEF), `7.8` (CH JPEG), `7.0` / `7.8` (CH extended + HLG) with the point; ` 1`, ` 5`, ` 7` (CL), `11`, `14`, `15`, `30` and `--` unchanged | passed |
| Host unit test, v0.4.0–v0.5.2 live rate & flicker reduction: 12-bit NEF in H+ with intervals 71 / 66 / 62 / 58 ms → `14` / `15` / `16` / `17`; JPEG at 62 / 58 ms → `16` / `17`; 14-bit NEF at 89 ms → `11`; electronic shutter at 66 ms and EFCS at 62 / 58 ms → `15` / `16` / `17`; CH 12-bit at 128 ms → `7.8`; effective *Photo flicker reduction* On (`#2445 = 1`) caps mechanical / EFCS H+ 62 / 58 / 50 ms to `15`, leaves electronic shutter 62 / 58 ms at `16` / `17`, and fails safe when unread; unread or out-of-range interval → the manual's rate; HLG; interval address for every shutter / column | passed |
| zf-qemu, v0.5.0 one save file: `zfts0000.sel` (`m=1`) and `zfts0001.sel` (`m=2`), no `zfts.sel` → Burst speed applied (display `15` with zf-burst at 15 fps), card afterwards holds `ZFTS.SEL` (`m=2`) and no numbered files | passed |
| Host unit test, v0.5.0: remove paths fit the 64-byte buffer; numbered files only → save `zfts.sel` and delete them; `zfts.sel` present → keep it, delete numbered; without remove or `card.files` nothing is deleted | passed |
| zf-qemu, v0.4.0 with zf-burst v0.2.0 (*H+ speed* 16 fps), H+ with NEF: zf-burst set 12-bit and wrote 62 ms to the three 12-bit CH extended words; the module read bit depth 0 and showed `16` from the first poll on | passed |

## Disclaimer

This is an unofficial, independent project. It is **not affiliated with, authorised, or endorsed
by Nikon Corporation** or by the Fenestra / WonderLantern authors. "Nikon" and "Zf" are trademarks
of their owners and are used only to describe compatibility.

This repository contains no Nikon firmware, no decrypted or modified firmware images, and no
Nikon code; it contains only original source code, a few instruction words and addresses needed
to verify the hook sites, and documentation. You must supply your own camera and firmware.

The software is provided **as is, without warranty of any kind**. Modifying camera firmware
behaviour can void your warranty, damage data, or make the camera malfunction. You are solely
responsible for any use. Do not use it on a camera you cannot afford to have fail.

## License

[CC BY-NC-SA 4.0](LICENSE), the same license as Fenestra, with the
[commercial photography permission](EXCEPTIONS.md) that Fenestra also applies: you may use the module
for paid photo and video work with your own cameras, but you may not sell it or charge for
installing it. See [NOTICE.md](NOTICE.md).
