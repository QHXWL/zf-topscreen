<p align="right"><b>English</b> | <a href="README.zh-CN.md">简体中文</a></p>

# zf-topbatt — battery percentage on the Nikon Zf top display

A [Fenestra](https://github.com/WonderLantern/Fenestra) `.wlm` module for the **Nikon Zf, firmware C 3.01**.
It replaces the aperture value on the two-digit segment display on top of the camera with the
battery level:

| Battery | Top display |
|---|---|
| 100 % | `FL` |
| 10–99 % | two digits, e.g. `87` |
| 0–9 % | blank + digit, e.g. ` 7` |
| no valid reading yet | `--` |

A reading outside 0–100 is ignored and the last valid value stays on the display.

<p align="center"><img src="docs/images/zf-top-display-84.webp" width="420" alt="Nikon Zf top display showing 84 (battery 84 %) with zf-topbatt"></p>
<p align="center"><em>Zf top display with zf-topbatt: battery at 84 %.</em></p>

The module only changes those two digits; it adds nothing to the rear LCD, EVF, or HDMI output.
It can be loaded together with other modules, including a separate rear-LCD/EVF battery module.

> [!WARNING]
> Firmware modules run with full privileges inside the camera firmware. A fault can freeze or
> crash the camera, corrupt a memory card, or require removing the battery. You use it at your
> own risk; see [Disclaimer](#disclaimer).

## Requirements

- Nikon Zf with firmware **C 3.01**.
- Fenestra from [WonderLantern/Fenestra](https://github.com/WonderLantern/Fenestra), version
  `v0.1.0-2-g67ca45f` (commit [`67ca45f`](https://github.com/WonderLantern/Fenestra/commit/67ca45f4a6d49a095ddf7ddb1dccd5954a56c780)), target `zf-c301`.
- An exFAT memory card with the `FENESTRA` folder Fenestra uses.

The module checks the firmware before it changes anything: it reads both code words it hooks and
only proceeds if each holds the expected C 3.01 instruction (or its own earlier hook). Otherwise it
shows "Preflight guard (stock kept)" on its page and leaves the camera untouched.

## Install

1. Download `zf-topbatt.wlm` from the [Releases](../../releases) page (or build it, below).
2. Copy it to `FENESTRA/zf-topbatt.wlm` on the card.
   On macOS copy without extended attributes and remove AppleDouble files — Fenestra treats a
   `._zf-topbatt.wlm` file as a module and refuses to load modules if one is present:
   ```sh
   COPYFILE_DISABLE=1 cp -X zf-topbatt.wlm "/Volumes/<card>/FENESTRA/"
   find "/Volumes/<card>/FENESTRA" -name '._*' -delete
   ```
3. Start Fenestra on the camera as usual. The top display switches to the battery level within
   about half a second.

To disable it, rename the file to `zf-topbatt.wlm.disabled` or use Fenestra's module manager.

## Menu

Page **Top display battery**:

- **Top display**: `Battery %` (default) or `Aperture (stock)`. Switching back to the aperture
  takes effect within about half a second.
- **Status**: current battery value and whether both hooks are live.

The choice is remembered across power-off. Each change creates a small file
`FENESTRA/zftbNNNN.sel` (for example `zftb0003.sel`, text `zf-topbatt m=0`); at start the
newest one is applied before the hooks are installed. Fenestra's card access can only create
files, so older ones stay; you may delete them on a computer (keep the newest). After a module
restart without a power-off the module keeps the choice it had in memory.

When Fenestra stops the module, it puts the aperture back on the display and removes its hooks.

## How it works

On the Zf the top display is driven by the body microcontroller. The main processor only sends
it a "top display state" message (MCU message family 8, kind 5) containing the two characters
to show; the microcontroller looks them up in its own 7-segment font and drives the panel.

The module installs two one-instruction hooks that branch to a 408-byte stub in an unused,
zero-filled page of DRAM-backed code (`0x4127E000`):

- **A** — at the end of the routine that builds the kind-5 message (`0x40FE1698`): writes the
  battery characters over the aperture characters. Every send of this message goes through that
  one routine, so the battery value is used in every mode and state in which the camera updates
  the top display (photo and movie, all exposure modes, menus, playback, lens and aperture changes).
- **B** — at the top-display update decision (`0x408851E8`): if the characters on the display
  differ from the wanted ones, it asks the camera's own update loop to send the message again.
  New battery values therefore appear without waiting for the aperture to change. B never
  writes memory itself and stops requesting sends once the display matches.

The module reads the battery level (`BatteryCheckService` percentage) twice a second and
passes the two characters to the stub through an 8-byte mailbox. Details:
[docs/top-display.md](docs/top-display.md).

Resources: Fenestra services `core.translation`, `core.machine` and `card.files` (optional: without
it the choice is not remembered), one 4 KiB code page (`0x4127E000`), no memory allocation,
default stacks.

## Build

Build with the Fenestra version above, an AArch64 cross compiler and GNU binutils for AArch64
(2.42 reproduces the released `.wlm`).

```sh
# optional: regenerate the stub header (checked in) and check the hook sites in your own EG
python3 tools/generate_payload.py --binutils-prefix aarch64-linux-gnu- --eg /path/to/zf-c301.eg.bin

# in the Fenestra checkout
mkdir -p modules/zf-topbatt && cp /path/to/zf-topbatt/src/* modules/zf-topbatt/
python3 host/build_sdk_module.py modules/zf-topbatt/module.c \
    --id zf-topbatt --target zf-c301 --output-dir build/zf-topbatt
```

`--eg` takes a decrypted Zf C 3.01 EG payload that you extracted from your own firmware; no Nikon
firmware is included here.

## Test status

| Check | Result |
|---|---|
| Hook sites, stub joins and top-display code match the C 3.01 firmware | passed (`tools/generate_payload.py --eg …`) |
| Only one routine in the image builds the kind-5 message | passed (same tool) |
| `.wlm` package validation for `zf-c301` | passed |
| zf-qemu with the real body-MCU firmware drawing the panel: hooks installed after activation; battery value replaces the aperture and stays through aperture changes (f/16, f/1.2, f/5.6), the photo/movie switch, menu open/close and playback (the panel itself is off while playback is shown, as on stock firmware) | passed |
| zf-qemu, panel segments for `FL`, ` 7`, `--`, `42`, `63` (from forced mailbox values and forced battery readings 100 / 7 / 63); battery 255 ignored | passed |
| zf-qemu, "Aperture (stock)": display returns to `5.6` with its decimal point | passed |
| zf-qemu, remembered choice: menu change writes `zftb0000.sel`; after a power cycle it is applied before the hooks are installed; newest of 7 files wins; after a module restart the RAM copy wins | passed |
| Nikon Zf C 3.01 with Fenestra (real camera) | passed |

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
