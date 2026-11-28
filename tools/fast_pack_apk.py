#!/usr/bin/env python3
"""Re-encode PNGs in ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk with low/fast
PNG compression (zlib level 1, filter=none) and store ZIP entries uncompressed
(ZIP_STORED) for assets so PS Vita's 444 MHz CPU spends minimal time in zlib
during the loading screen. 100% lossless pixels."""
import concurrent.futures
import os
import struct
import subprocess
import sys
import tempfile
import zipfile

TARGET_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk"


def fast_png(item):
    name, raw = item
    if len(raw) < 24 or raw[:8] != b"\x89PNG\r\n\x1a\n":
        return name, raw
    # Skip tiny PNGs (< 4 KB) where overhead isn't worth re-encoding
    if len(raw) < 4096:
        return name, raw
    w, h = struct.unpack(">II", raw[16:24])
    with tempfile.TemporaryDirectory() as td:
        inp = os.path.join(td, "in.png")
        out = os.path.join(td, "out.png")
        with open(inp, "wb") as f:
            f.write(raw)
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-i", inp,
             "-pix_fmt", "rgba", "-pred", "none", "-compression_level", "1", out],
            check=True,
        )
        with open(out, "rb") as f:
            out_bytes = f.read()
    nw, nh = struct.unpack(">II", out_bytes[16:24])
    assert (nw, nh) == (w, h), f"Dim mismatch on {name}: {(nw, nh)} != {(w, h)}"
    return name, out_bytes


def main():
    target = sys.argv[1] if len(sys.argv) > 1 else TARGET_APK
    with zipfile.ZipFile(target, "r") as zin:
        infos = zin.infolist()
        png_items = []
        for info in infos:
            fn = info.filename
            if (fn.lower().endswith(".png") and fn.startswith("assets/files/")
                    and not fn.startswith("assets/files/data/")):
                png_items.append((fn, zin.read(fn)))

        print(f"Re-encoding {len(png_items)} PNGs at fast/low compression (level=1, filter=none)...")
        fast_map = {}
        reencoded = 0
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for name, out_bytes in ex.map(fast_png, png_items):
                fast_map[name] = out_bytes
                reencoded += 1

        tmp = target + ".tmp"
        with zipfile.ZipFile(tmp, "w") as zout:
            for info in infos:
                name = info.filename
                data = fast_map[name] if name in fast_map else zin.read(name)
                zi = zipfile.ZipInfo(name, date_time=info.date_time)
                # Store all assets uncompressed in ZIP (level 0) for fastest Vita reads;
                # keep small metadata/code entries at their original compression.
                if name.startswith("assets/files/"):
                    zi.compress_type = zipfile.ZIP_STORED
                else:
                    zi.compress_type = info.compress_type
                zi.external_attr = info.external_attr
                zout.writestr(zi, data)

    os.replace(tmp, target)
    sz = os.path.getsize(target)
    print(f"Done -> {target} ({sz / 1e6:.1f} MB, {reencoded} PNGs fast-packed, assets ZIP_STORED)")


if __name__ == "__main__":
    main()
