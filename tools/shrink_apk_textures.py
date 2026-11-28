#!/usr/bin/env python3
"""Shrink PNG/JPG textures inside a PvZ TV Touch APK by 50% (1/4 pixel RAM) for PS Vita.

Uses /usr/bin/ffmpeg (no Pillow required) and parallel worker threads.
By default skips font atlases in assets/files/data/*.png because their pixel
coordinates are hardcoded in assets/files/data/*.txt (pass --all to include them).

Example:
    python3 tools/shrink_apk_textures.py \
        APK/PvZ-TV-v1.1.5-261124-release.apk \
        ux0_data/pvztv/PvZ-TV-v1.1.5-vita-half.apk
"""
import argparse
import concurrent.futures
import os
import struct
import subprocess
import sys
import tempfile
import zipfile


def png_dims(data: bytes):
    if len(data) >= 24 and data[:8] == b"\x89PNG\r\n\x1a\n":
        return struct.unpack(">II", data[16:24])
    return None


def shrink_image(name: str, data: bytes, scale: float, min_dim: int, tmpdir: str, idx: int):
    ext = os.path.splitext(name)[1].lower()
    if ext == ".png":
        dims = png_dims(data)
        if dims and (dims[0] < min_dim and dims[1] < min_dim):
            return name, data, False, 0, 0
        before_rgba = (dims[0] * dims[1] * 4) if dims else 0
    else:
        before_rgba = 0

    src = os.path.join(tmpdir, f"in_{idx}{ext}")
    dst = os.path.join(tmpdir, f"out_{idx}{ext}")
    with open(src, "wb") as f:
        f.write(data)

    vf = f"scale=max(2\\,trunc(iw*{scale})):max(2\\,trunc(ih*{scale})):flags=lanczos"
    cmd = ["ffmpeg", "-v", "error", "-y", "-i", src, "-vf", vf, dst]
    res = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if res.returncode != 0 or not os.path.exists(dst):
        try:
            os.remove(src)
        except OSError:
            pass
        return name, data, False, before_rgba, before_rgba

    with open(dst, "rb") as f:
        out = f.read()
    os.remove(src)
    os.remove(dst)

    after_rgba = before_rgba
    if ext == ".png":
        d2 = png_dims(out)
        if d2:
            after_rgba = d2[0] * d2[1] * 4
    return name, out, True, before_rgba, after_rgba


def shrink_ogg(name: str, data: bytes, tmpdir: str, idx: int):
    src = os.path.join(tmpdir, f"in_{idx}.ogg")
    dst = os.path.join(tmpdir, f"out_{idx}.ogg")
    with open(src, "wb") as f:
        f.write(data)
    cmd = [
        "ffmpeg", "-v", "error", "-y", "-i", src,
        "-ac", "1", "-ar", "22050", "-c:a", "libvorbis", "-q:a", "3", dst
    ]
    res = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if res.returncode != 0 or not os.path.exists(dst):
        try:
            os.remove(src)
        except OSError:
            pass
        return name, data, False
    with open(dst, "rb") as f:
        out = f.read()
    os.remove(src)
    os.remove(dst)
    return name, out, True


def main():
    ap = argparse.ArgumentParser(description="Shrink PvZ TV Touch APK textures for PS Vita")
    ap.add_argument("input_apk", help="Path to source PvZ TV Touch 1.1.5 APK")
    ap.add_argument("output_apk", help="Path to write optimized APK")
    ap.add_argument("--scale", type=float, default=0.5, help="Resize factor (default: 0.5)")
    ap.add_argument("--min-dim", type=int, default=32, help="Skip PNGs smaller than this (default: 32)")
    ap.add_argument("--all", action="store_true", help="Also shrink font sheets in assets/files/data/ (WARNING: may break font UVs)")
    ap.add_argument("--shrink-sounds", action="store_true", help="Also convert assets/files/sounds/*.ogg to mono 22050 Hz")
    ap.add_argument("--only-sounds", action="store_true", help="Keep all images 100%% original; only shrink assets/files/sounds/*.ogg")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="Parallel ffmpeg jobs")
    args = ap.parse_args()

    if not os.path.exists(args.input_apk):
        sys.exit(f"Input APK not found: {args.input_apk}")

    os.makedirs(os.path.dirname(os.path.abspath(args.output_apk)), exist_ok=True)

    with zipfile.ZipFile(args.input_apk, "r") as zin:
        infos = zin.infolist()
        img_jobs = []
        snd_jobs = []
        passthrough = []

        for info in infos:
            fn = info.filename
            low = fn.lower()
            is_img = (not args.only_sounds) and fn.startswith("assets/files/") and not info.is_dir() and low.endswith((".png", ".jpg", ".jpeg"))
            is_font_png = fn.startswith("assets/files/data/") and low.endswith(".png")
            is_snd = (args.shrink_sounds or args.only_sounds) and fn.startswith("assets/files/sounds/") and low.endswith(".ogg")

            if is_img and (args.all or not is_font_png):
                img_jobs.append((info, zin.read(info)))
            elif is_snd:
                snd_jobs.append((info, zin.read(info)))
            else:
                passthrough.append((info, zin.read(info)))

    print(f"Loaded {len(infos)} entries: {len(img_jobs)} images to shrink (scale={args.scale}), "
          f"{len(snd_jobs)} sounds, {len(passthrough)} untouched. Running {args.jobs} jobs...")

    shrunk_map = {}
    rgba_before = 0
    rgba_after = 0
    img_ok = 0
    snd_ok = 0

    with tempfile.TemporaryDirectory(prefix="pvz_shrink_") as tmpdir:
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
            futs = [
                ex.submit(shrink_image, info.filename, data, args.scale, args.min_dim, tmpdir, i)
                for i, (info, data) in enumerate(img_jobs)
            ]
            done = 0
            for fut in concurrent.futures.as_completed(futs):
                name, out, changed, b_rgba, a_rgba = fut.result()
                shrunk_map[name] = out
                rgba_before += b_rgba
                rgba_after += a_rgba
                if changed:
                    img_ok += 1
                done += 1
                if done % 500 == 0 or done == len(futs):
                    print(f"  images: {done}/{len(futs)} ({img_ok} resized)")

            if snd_jobs:
                sfuts = [
                    ex.submit(shrink_ogg, info.filename, data, tmpdir, 100000 + i)
                    for i, (info, data) in enumerate(snd_jobs)
                ]
                for fut in concurrent.futures.as_completed(sfuts):
                    name, out, changed = fut.result()
                    shrunk_map[name] = out
                    if changed:
                        snd_ok += 1
                print(f"  sounds: {snd_ok}/{len(snd_jobs)} converted to mono 22050 Hz")

    print(f"Writing {args.output_apk} ...")
    with zipfile.ZipFile(args.output_apk, "w") as zout:
        pass_map = {info.filename: data for info, data in passthrough}
        for info in infos:
            data = shrunk_map.get(info.filename, pass_map.get(info.filename, b""))
            zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            zi.compress_type = info.compress_type
            zi.external_attr = info.external_attr
            zout.writestr(zi, data)

    in_mb = os.path.getsize(args.input_apk) / 1048576
    out_mb = os.path.getsize(args.output_apk) / 1048576
    print(f"Done! {img_ok} images resized, {snd_ok} sounds shrunk.")
    print(f"  APK size: {in_mb:.1f} MB -> {out_mb:.1f} MB")
    print(f"  Decoded PNG RGBA RAM: {rgba_before/1048576:.1f} MB -> {rgba_after/1048576:.1f} MB")


if __name__ == "__main__":
    main()
