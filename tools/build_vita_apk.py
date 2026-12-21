#!/usr/bin/env python3
"""build_vita_apk.py -- One-command PS Vita APK optimizer for PVZTV-Vita.

Runs the full verified optimization pipeline on a base PvZ-TV v1.1.5 APK:
  1. shrink_fonts_apk.py   (Latin-only Full-HD fonts: ~123 MB -> ~4 MB)
  2. shrink_reanim_apk.py  (half-res reanim/ PNGs + 188 .reanim.compiled, preserving shadows & crow2)
  3. inject_en_menu.py     (optional: inject translated textures & PopCap fonts from --lang APK)
  4. shrink_sfx_apk.py     (convert 222 short SFX .ogg -> 16000 Hz mono PCM .wav, ZIP_STORED)
  5. optimize_apk_vita.py  (ZIP_STORED for .compiled/.so/.txt/.xml + contiguous load-order layout + strip paks)

Usage:
  python3 tools/build_vita_apk.py APK/PvZ-TV.apk
  python3 tools/build_vita_apk.py APK/PvZ-TV.apk --lang APK/your_language.apk
"""
import argparse
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_OUT = "ux0_data/pvztv/PvZ-TV-vita-opt.apk"


def run_step(title: str, script: str, args: list[str]) -> None:
    print(f"\n=== {title} ===")
    subprocess.run([sys.executable, os.path.join(HERE, script), *args], check=True)


def main() -> None:
    ap = argparse.ArgumentParser(description="Build optimized PvZ-TV APK for PS Vita.")
    ap.add_argument("base_apk", help="Path to the base PvZ-TV APK")
    ap.add_argument("--lang", dest="lang_apk", default=None,
                    help="Optional PvZ Android TV APK in your preferred language (preferably 4.0.5)")
    ap.add_argument("-o", "--output", default=DEFAULT_OUT,
                    help=f"Output APK path (default: {DEFAULT_OUT})")
    args = ap.parse_args()

    if not os.path.isfile(args.base_apk):
        sys.exit(f"Error: base APK not found: {args.base_apk}")
    if args.lang_apk and not os.path.isfile(args.lang_apk):
        sys.exit(f"Error: language APK not found: {args.lang_apk}")

    out_dir = os.path.dirname(os.path.abspath(args.output))
    os.makedirs(out_dir, exist_ok=True)

    with tempfile.TemporaryDirectory() as td:
        tmp_fonts = os.path.join(td, "fonts.apk")
        run_step("1/5 Shrinking CJK fonts (Latin-only Full-HD)", "shrink_fonts_apk.py", [args.base_apk, tmp_fonts])
        run_step("2/5 Shrinking reanim/ sprites & patching .reanim.compiled", "shrink_reanim_apk.py", [tmp_fonts, args.output])
        if args.lang_apk:
            run_step("3/5 Injecting translated textures & PopCap fonts", "inject_en_menu.py",
                     [args.lang_apk, args.output, args.base_apk])
        else:
            print("\n=== 3/5 Skipping language APK injection (no --lang provided) ===")
        run_step("4/5 Converting SFX .ogg -> 16000 Hz mono PCM .wav", "shrink_sfx_apk.py", [args.output])
        run_step("5/5 Optimizing APK ZIP layout & ZIP_STORED hot files", "optimize_apk_vita.py", [args.output])

    sz_mb = os.path.getsize(args.output) / (1024 * 1024)
    print(f"\nReady! Optimized PS Vita APK: {args.output} ({sz_mb:.1f} MB)")
    print("Copy it to: ux0:data/pvztv/PvZ-TV-vita-opt.apk")


if __name__ == "__main__":
    main()
