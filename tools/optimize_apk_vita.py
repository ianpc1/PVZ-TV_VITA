#!/usr/bin/env python3
"""optimize_apk_vita.py -- Repack a PvZ-TV APK for maximum PS Vita load speed.

1. Stores .compiled, .so, .txt, and .xml entries as ZIP_STORED (zero zlib CPU
   overhead on Cortex-A9 during boot and 2nd-half loading).
2. Reorders ZIP entries contiguously by PS Vita boot/load access order so the
   4 MB O(1) vita_apkcache reads sequential 64 KB blocks with minimal SD misses.
3. Strips unused optional Chinese mod packs in assets/paks/*.zip (unless --keep-paks).

Usage:
  python3 tools/optimize_apk_vita.py path/to/PvZ-TV-vita-opt.apk [--keep-paks]
"""
import argparse
import os
import zipfile

STORE_EXTS = (".compiled", ".so", ".txt", ".xml", ".png", ".jpg", ".ogg", ".wav")


def load_order_key(name: str) -> tuple[int, str]:
    nl = name.lower()
    if nl.startswith("lib/"):
        return (0, nl)
    if nl.startswith("assets/files/properties/") or nl.startswith("assets/files/data/"):
        return (1, nl)
    if nl.startswith("assets/files/compiled/"):
        return (2, nl)
    if nl.startswith("assets/files/sounds/"):
        return (3, nl)
    if nl.startswith("assets/files/music/"):
        return (4, nl)
    if nl.startswith("assets/files/images/"):
        return (5, nl)
    if nl.startswith("assets/files/reanim/"):
        return (6, nl)
    if nl.startswith("assets/files/addonfiles/"):
        return (7, nl)
    return (8, nl)


def should_store(name: str) -> bool:
    nl = name.lower()
    return nl.endswith(STORE_EXTS)


def main() -> None:
    ap = argparse.ArgumentParser(description="Optimize APK ZIP compression and layout for PS Vita.")
    ap.add_argument("apk", help="Target APK path (modified in-place)")
    ap.add_argument("--keep-paks", action="store_true", help="Keep optional assets/paks/*.zip packs")
    args = ap.parse_args()

    tmp = args.apk + ".opt.tmp"
    stored_newly = 0
    stripped_cnt = 0
    stripped_bytes = 0

    with zipfile.ZipFile(args.apk, "r") as zin:
        infos = zin.infolist()
        kept = []
        for info in infos:
            if not args.keep_paks and info.filename.lower().startswith("assets/paks/") and info.filename.lower().endswith(".zip"):
                stripped_cnt += 1
                stripped_bytes += info.compress_size
                continue
            kept.append(info)

        kept.sort(key=lambda i: load_order_key(i.filename))

        with zipfile.ZipFile(tmp, "w") as zout:
            for info in kept:
                data = zin.read(info.filename)
                comp = zipfile.ZIP_STORED if should_store(info.filename) else info.compress_type
                if comp == zipfile.ZIP_STORED and info.compress_type != zipfile.ZIP_STORED:
                    stored_newly += 1
                zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
                zi.compress_type = comp
                zi.external_attr = info.external_attr
                zout.writestr(zi, data)

    old_sz = os.path.getsize(args.apk)
    os.replace(tmp, args.apk)
    new_sz = os.path.getsize(args.apk)
    print(f"Optimized {args.apk}: {old_sz/1048576:.1f} MB -> {new_sz/1048576:.1f} MB "
          f"(stored {stored_newly} newly uncompressed, stripped {stripped_cnt} paks / {stripped_bytes/1048576:.1f} MB)")


if __name__ == "__main__":
    main()
