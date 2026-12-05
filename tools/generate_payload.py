#!/usr/bin/env python3
"""Generate zf_topbatt_payload.h for zf-topbatt.wlm (Nikon Zf C3.01).

Assembles src/stub.S at the DRAM cave 0x4127E000 with aarch64 binutils and, for every EG image
given with --eg (your own decrypted Zf C3.01 EG payloads, e.g. stock 03.01.00 or a Fenestra
link81 03.01.01 build), checks:
  - hook A 0x40FE1698 `str x20,[x19]` (serializer epilogue), join 0x40FE169C;
  - hook B 0x408851E8 `tbz w0,#0,0x408851F8` (top-display updater result), 0x408851EC..F4;
  - the serializer 0x40FE10B8 builds its body in 0x0A03F16B64 and is the only code that does;
  - the formatter 0x4088C8B8 uses the source 0x0A02ADB5F8;
  - the whole top-display manager / serializer code is byte-identical across the EGs;
  - the cave page 0x4127E000..0x4127EFFF is zero.
"""
from __future__ import annotations

import struct
import subprocess
import sys
import tempfile
from pathlib import Path

BASE = 0x40160000
CAVE_VA = 0x4127E000
MBOX_OFF = 0x80
ENTRY_B_OFF = 0x100
SERIALIZER_VA = 0x40FE10B8
HOOK_A_VA, HOOK_A_ORIG, JOIN_A = 0x40FE1698, 0xF9000274, 0x40FE169C      # str x20,[x19]
HOOK_B_VA, HOOK_B_ORIG = 0x408851E8, 0x36000080                          # tbz w0,#0,0x408851f8
SET_B, SKIP_B = 0x408851EC, 0x408851F8
BODY_VA = 0x0A03F16B64
SOURCE_VA = 0x0A02ADB5F8
BATTERY_VA = 0x0A03C96F44
# code that must be identical in every EG (manager cycle + send loop + updater loop, formatter, serializer)
SAME_RANGES = [(0x40884D60, 0x408852A0), (0x4088C8B0, 0x4088C950), (0x40FE10B8, 0x40FE16B0)]

SRC_DIR = Path(__file__).resolve().parents[1] / "src"
BINUTILS_PREFIX = "aarch64-linux-gnu-"     # override with --binutils-prefix


def enc_b(src: int, dst: int) -> int:
    d = (dst - src) // 4
    assert (dst - src) % 4 == 0 and -(1 << 25) <= d < (1 << 25)
    return 0x14000000 | (d & 0x03FFFFFF)


def assemble() -> bytes:
    with tempfile.TemporaryDirectory() as t:
        o, e, b = (Path(t) / n for n in ("stub.o", "stub.elf", "stub.bin"))
        tool = lambda n: f"{BINUTILS_PREFIX}{n}"
        subprocess.run([tool("as"), "-o", str(o), str(SRC_DIR / "stub.S")], check=True)
        subprocess.run([tool("ld"), "-Ttext", hex(CAVE_VA), f"--defsym=JOIN_A={JOIN_A:#x}",
                        f"--defsym=SKIP_B={SKIP_B:#x}", f"--defsym=SET_B={SET_B:#x}",
                        "-e", "_start", "-o", str(e), str(o)], check=True)
        subprocess.run([tool("objcopy"), "-O", "binary", "-j", ".text", str(e), str(b)], check=True)
        return b.read_bytes()


def movz_movk_users(words, lo16: int, mid16: int) -> list[int]:
    out = []
    for i, w in enumerate(words):
        if (w & 0xFFE00000) == 0xD2800000 and ((w >> 5) & 0xFFFF) == lo16:
            rd = w & 31
            for j in range(i + 1, min(len(words), i + 5)):
                y = words[j]
                if (y & 0xFFE0001F) == (0xF2A00000 | rd) and ((y >> 5) & 0xFFFF) == mid16:
                    out.append(BASE + 4 * i)
    return out


def verify_eg(eg: bytes) -> None:
    word = lambda va: struct.unpack_from("<I", eg, va - BASE)[0]
    assert word(HOOK_A_VA) == HOOK_A_ORIG and word(JOIN_A) == 0xFD000660, "hook A"
    assert word(HOOK_B_VA) == HOOK_B_ORIG, "hook B"
    assert word(SET_B) == 0xF9409EC8 and word(SET_B + 8) == 0x39001118, "hook B set path"
    assert word(SKIP_B) == 0xB94142C8, "hook B skip path"
    assert word(SERIALIZER_VA) == 0xA9BE53F5 and word(SERIALIZER_VA + 4) == 0xA9017BF3
    lo = (word(SERIALIZER_VA + 8) >> 5) & 0xFFFF
    mid = (word(SERIALIZER_VA + 0x10) >> 5) & 0xFFFF
    hi = (word(SERIALIZER_VA + 0x14) >> 5) & 0xFFFF
    assert lo | (mid << 16) | (hi << 32) == BODY_VA, "body buffer"
    assert eg[CAVE_VA - BASE: CAVE_VA - BASE + 0x1000] == bytes(0x1000), "cave page not zero"
    words = struct.unpack_from("<%dI" % (len(eg) // 4), eg)
    # only the serializer builds the kind-5 body address -> every top-display send passes hook A
    assert movz_movk_users(words, 0x6B64, 0x03F1) == [SERIALIZER_VA + 8], "body writers"
    assert 0x4088C8B8 in movz_movk_users(words, 0xB5F8, 0x02AD), "source address"


def main() -> int:
    global BINUTILS_PREFIX
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--eg", action="append", default=[], type=Path,
                    help="decrypted Zf C3.01 EG payload to verify against (repeatable; optional)")
    ap.add_argument("--binutils-prefix", default=BINUTILS_PREFIX,
                    help="prefix of aarch64 as/ld/objcopy (default %(default)s)")
    ap.add_argument("--check", action="store_true", help="fail if src/zf_topbatt_payload.h would change")
    args = ap.parse_args()
    BINUTILS_PREFIX = args.binutils_prefix
    if not args.eg:
        print("note: no --eg given; firmware checks skipped (the module re-checks both hook words on the camera)")
    ref = None
    for path in args.eg:
        name = path.name
        eg = path.read_bytes()
        verify_eg(eg)
        same = b"".join(eg[a - BASE: b - BASE] for a, b in SAME_RANGES)
        assert ref is None or same == ref, f"{name}: top-display code differs"
        ref = same
        print(f"EG ok: {name}")

    stub = assemble()
    words = struct.unpack("<%dI" % (len(stub) // 4), stub)
    assert stub[MBOX_OFF:MBOX_OFF + 8] == bytes(8) and len(stub) > ENTRY_B_OFF
    a_join = max(i for i, w in enumerate(words[: MBOX_OFF // 4]) if (w & 0xFC000000) == 0x14000000)
    assert words[a_join] == enc_b(CAVE_VA + 4 * a_join, JOIN_A), "entry A join"
    tail = len(words) - 2
    assert words[tail] == enc_b(CAVE_VA + 4 * tail, SKIP_B), "entry B skip"
    assert words[tail + 1] == enc_b(CAVE_VA + 4 * (tail + 1), SET_B), "entry B set"
    hook_a_new = enc_b(HOOK_A_VA, CAVE_VA)
    hook_b_new = enc_b(HOOK_B_VA, CAVE_VA + ENTRY_B_OFF)

    lines = [
        "/* Auto-generated by generate_payload.py from stub.S -- DO NOT EDIT. */",
        "#ifndef ZF_TOPBATT_PAYLOAD_H",
        "#define ZF_TOPBATT_PAYLOAD_H",
        "#include <stdint.h>",
        "",
        f"#define ZF_TOPBATT_CAVE_VA        UINT64_C(0x{CAVE_VA:x})",
        f"#define ZF_TOPBATT_MBOX_OFF       0x{MBOX_OFF:x}u",
        f"#define ZF_TOPBATT_PAYLOAD_BYTES  {len(stub)}u",
        f"#define ZF_TOPBATT_HOOK_COUNT     2u",
        f"#define ZF_TOPBATT_BATTERY_ADDR   UINT64_C(0x{BATTERY_VA:x}) /* BatteryCheckService.percent u32 */",
        f"#define ZF_TOPBATT_BODY_CHARS     UINT64_C(0x{BODY_VA + 0x24:x}) /* last-sent kind-5 body +0x24 */",
        "#define ZF_TOPBATT_MAGIC_SHOW     UINT32_C(0x54424154) /* \"TABT\" */",
        "#define ZF_TOPBATT_MAGIC_RESTORE  UINT32_C(0x52424154) /* \"TABR\" */",
        "",
        "/* [0] serializer epilogue -> entry A, [1] updater result -> entry B. Install 0 then 1; remove 1 then 0. */",
        "static const uint64_t zf_topbatt_hook_vas[ZF_TOPBATT_HOOK_COUNT] = {",
        f"    UINT64_C(0x{HOOK_A_VA:x}), UINT64_C(0x{HOOK_B_VA:x}),",
        "};",
        "static const uint32_t zf_topbatt_hook_orig[ZF_TOPBATT_HOOK_COUNT] = {",
        f"    UINT32_C(0x{HOOK_A_ORIG:08x}) /* str x20,[x19] */, UINT32_C(0x{HOOK_B_ORIG:08x}) /* tbz w0,#0,0x{SKIP_B:x} */,",
        "};",
        "static const uint32_t zf_topbatt_hook_new[ZF_TOPBATT_HOOK_COUNT] = {",
        f"    UINT32_C(0x{hook_a_new:08x}) /* b 0x{CAVE_VA:x} */, UINT32_C(0x{hook_b_new:08x}) /* b 0x{CAVE_VA + ENTRY_B_OFF:x} */,",
        "};",
        "",
        "static const uint8_t zf_topbatt_payload[ZF_TOPBATT_PAYLOAD_BYTES] __attribute__((aligned(8))) = {",
    ]
    for i in range(0, len(stub), 16):
        lines.append("    " + ", ".join(f"0x{x:02x}" for x in stub[i:i + 16]) + ",")
    lines += ["};", "", "#endif", ""]
    text = "\n".join(lines)
    header = SRC_DIR / "zf_topbatt_payload.h"
    if args.check:
        if header.read_text() != text:
            print("src/zf_topbatt_payload.h is stale")
            return 1
    else:
        header.write_text(text)
    print(f"stub {len(stub)} B; hook A 0x{HOOK_A_VA:08X} -> 0x{hook_a_new:08X}; hook B 0x{HOOK_B_VA:08X} -> 0x{hook_b_new:08X}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
