#!/usr/bin/env python3
"""Shrink PNGs under assets/files/reanim/ and assets/files/addonFiles/reanim/
and compensate mScaleX/mScaleY in the matching tracks of all *.reanim.compiled:
- Very large reanim PNGs (max dim >= 512): 25% (scale 4.0x in .reanim.compiled)
- Medium reanim PNGs (64..511):            50% (scale 2.0x in .reanim.compiled)
- Mainmenu3 UI/button sprites are kept at 100% (only pure backgrounds scaled)
  so SelectorScreen button hitboxes/labels stay aligned."""
import concurrent.futures
import os
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

SRC_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-fonts-half.apk"
DST_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk"
MIN_DIM = 64
QUARTER_DIM = 256
PLACEHOLDER = -10000.0

MAINMENU3_BG_KEYWORDS = ("layer 16", "sky", "cloud", "hill", "house", "flower wipe", "fog", "bg")

# Files overridden at 100% original size on disk by pvz_english.c (k_take_en[]),
# plus reanim/ PNGs drawn directly by C++ code (Plant::DrawShadow, Zombie::DrawShadow,
# TitleScreen, Projectile, Coin, etc.) via resources.xml without a .reanim.compiled
# scale factor: must stay at 100% so size and center offset match exactly (~340 KB total).
KEEP_ORIGINAL_REANIM = {
    "reanim/finalwave",
    "reanim/zombieswon",
    "reanim/startready",
    "reanim/startset",
    "reanim/startplant",
    "reanim/mainmenu3/pvz_logo",
    "reanim/mainmenu3/survival button",
    "reanim/mainmenu3/survival pressed",
    "reanim/mainmenu3/survival selected",
    "reanim/mainmenu3/almanac plant 10",
    "reanim/plantshadow",
    "reanim/plantshadow2",
    "reanim/zombieshadow",
    "reanim/zombieshadow2",
    "reanim/sodrollcap",
    "reanim/cobcannon_cob",
    "reanim/diamond",
    "reanim/coinglow",
    "reanim/zombie_boss_iceball",
    "reanim/credits_discolights",
}


# Hidden guide tracks whose mScaleX/mScaleY are copied by C++ onto another
# Reanimation's mOverlayMatrix (e.g. MainMenu::UpdateCrow copies mainmenu's
# "crow2" track onto Crow.reanim, whose own sprites are already compensated).
SKIP_RESCALE_TRACKS = {"crow2"}


def png_dims(data: bytes):
    if len(data) >= 24 and data[:8] == b"\x89PNG\r\n\x1a\n":
        return struct.unpack(">II", data[16:24])
    return (0, 0)


def shrink_png(item):
    name, raw, div = item
    w, h = png_dims(raw)
    nw, nh = max(1, w // div), max(1, h // div)
    with tempfile.TemporaryDirectory() as td:
        inp = os.path.join(td, "in.png")
        out = os.path.join(td, "out.png")
        with open(inp, "wb") as f:
            f.write(raw)
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-i", inp,
             "-vf", f"scale={nw}:{nh}:flags=area", "-pix_fmt", "rgba",
             "-compression_level", "1", out],
            check=True,
        )
        with open(out, "rb") as f:
            out_bytes = f.read()
    return name, out_bytes, (w, h), (nw, nh), div


def normalize_img_key(s: str) -> str:
    s = s.replace("\\", "/").lower()
    if s.endswith(".png"):
        s = s[:-4]
    return s


def is_mainmenu3_ui(rel_lower: str) -> bool:
    if not rel_lower.startswith("reanim/mainmenu3/"):
        return False
    base = os.path.basename(rel_lower)
    return not any(k in base for k in MAINMENU3_BG_KEYWORDS)


def patch_reanim_compiled(raw: bytes, scale_map: dict) -> tuple[bytes, int]:
    """Parse 0xDEADFED4 + len + zlib .reanim.compiled, multiply mScaleX/mScaleY
    by the exact factor (2.0 or 4.0) on every track whose image was shrunk."""
    assert raw[:4] == b"\xd4\xfe\xad\xde", "unexpected magic"
    dec = bytearray(zlib.decompress(raw[8:]))
    n = len(dec)
    u0, u1, ntracks, fps_u, u4, trk_sz = struct.unpack_from("<6I", dec, 0)
    assert trk_sz == 20
    pos = 24
    tracks = [struct.unpack_from("<5I", dec, pos + i * 20) for i in range(ntracks)]
    pos += ntracks * 20

    tracks_scaled = 0
    for fields in tracks:
        nlen, = struct.unpack_from("<I", dec, pos)
        tname = dec[pos + 4 : pos + 4 + nlen].decode("latin1").lower()
        pos += 4 + nlen
        t_sz, = struct.unpack_from("<I", dec, pos)
        pos += 4
        ntrans = fields[3]
        tf_base = pos
        pos += ntrans * t_sz

        # Collect per-frame active image scale (1, 2, or 4)
        frame_divs = []
        cur_div = 1
        any_scaled = False
        for _ in range(ntrans):
            strs = []
            for _ in range(6):
                slen, = struct.unpack_from("<I", dec, pos)
                s = dec[pos + 4 : pos + 4 + slen].decode("latin1")
                pos += 4 + slen
                strs.append(s)
            for si in (1, 3, 0, 2):
                if strs[si]:
                    k = normalize_img_key(strs[si])
                    if k in scale_map:
                        cur_div = scale_map[k]
                        break
                    # When a track switches to an unshrunk image, reset to 1
                    if si in (1, 0):
                        cur_div = 1
            if cur_div != 1:
                any_scaled = True
            frame_divs.append(cur_div)

        if any_scaled and tname not in SKIP_RESCALE_TRACKS:
            tracks_scaled += 1
            cur_sx = 1.0
            cur_sy = 1.0
            prev_div = 1
            for i in range(ntrans):
                off = tf_base + i * t_sz
                sx, sy = struct.unpack_from("<2f", dec, off + 16)
                if sx != PLACEHOLDER:
                    cur_sx = sx
                if sy != PLACEHOLDER:
                    cur_sy = sy
                div = frame_divs[i]
                mult = float(div)
                if sx != PLACEHOLDER or div != prev_div:
                    struct.pack_into("<f", dec, off + 16, cur_sx * mult)
                if sy != PLACEHOLDER or div != prev_div:
                    struct.pack_into("<f", dec, off + 20, cur_sy * mult)
                prev_div = div

    assert pos == n, f"parse mismatch {pos} != {n}"
    if tracks_scaled == 0:
        return raw, 0
    comp = zlib.compress(bytes(dec), level=6)
    return raw[:4] + struct.pack("<I", len(dec)) + comp, tracks_scaled


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else SRC_APK
    dst = sys.argv[2] if len(sys.argv) > 2 else DST_APK

    with zipfile.ZipFile(src, "r") as zin:
        infos = zin.infolist()

        # First pass: determine which images are referenced in .reanim.compiled
        reanim_refs = set()
        for info in infos:
            if info.filename.endswith(".reanim.compiled"):
                dec = zlib.decompress(zin.read(info.filename)[8:])
                u0, u1, ntracks, fps_u, u4, trk_sz = struct.unpack_from("<6I", dec, 0)
                pos = 24 + ntracks * 20
                tracks = [struct.unpack_from("<5I", dec, 24 + i * 20) for i in range(ntracks)]
                for fields in tracks:
                    nlen, = struct.unpack_from("<I", dec, pos); pos += 4 + nlen
                    t_sz, = struct.unpack_from("<I", dec, pos); pos += 4 + fields[3] * t_sz
                    for _ in range(fields[3]):
                        for si in range(6):
                            slen, = struct.unpack_from("<I", dec, pos)
                            if si in (1, 3) and slen > 0:
                                reanim_refs.add(normalize_img_key(dec[pos + 4 : pos + 4 + slen].decode("latin1")))
                            pos += 4 + slen

        candidates = []
        scale_map = {}
        n_q = 0
        n_h = 0
        for info in infos:
            fn = info.filename
            if not fn.lower().endswith(".png"):
                continue
            if fn.startswith("assets/files/reanim/"):
                rel = fn[len("assets/files/"):]
            elif fn.startswith("assets/files/addonFiles/reanim/"):
                rel = fn[len("assets/files/addonFiles/"):]
            else:
                continue
            key = normalize_img_key(rel)
            if key in KEEP_ORIGINAL_REANIM:
                continue
            raw = zin.read(fn)
            w, h = png_dims(raw)
            # Keep interactive/small mainmenu3 sprites (< 512px, only 14.6 MB total) at 100%
            # so tombstone labels, flower stems and menu buttons align to the pixel.
            if key.startswith("reanim/mainmenu3/") and max(w, h) < 512:
                continue
            if max(w, h) >= QUARTER_DIM and min(w, h) >= 32:
                div = 4
                n_q += 1
            elif max(w, h) >= MIN_DIM and min(w, h) >= 16:
                div = 2
                n_h += 1
            else:
                continue
            candidates.append((fn, raw, div))
            scale_map[key] = div
            # Also register PopCap resource ID form ("image_reanim_<stem>") used in strs[0]/strs[2]
            # by Zombie.reanim.compiled and other classic reanims where strs[1] is empty.
            stem = os.path.splitext(os.path.basename(key))[0]
            scale_map["image_reanim_" + stem] = div

        print(f"Shrinking {len(candidates)} referenced reanim PNGs ({n_q} at 25%, {n_h} at 50%)...")
        shrunk = {}
        orig_rgba = 0
        new_rgba = 0
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for name, out_bytes, (ow, oh), (nw, nh), div in ex.map(shrink_png, candidates):
                shrunk[name] = out_bytes
                orig_rgba += ow * oh * 4
                new_rgba += nw * nh * 4

        print(f"Reanim PNGs: {orig_rgba/1e6:.1f} MB -> {new_rgba/1e6:.1f} MB RGBA "
              f"(saved {(orig_rgba-new_rgba)/1e6:.1f} MB CPU RAM)")

        reanim_patched = 0
        total_tracks = 0
        with zipfile.ZipFile(dst, "w") as zout:
            for info in infos:
                name = info.filename
                if name in shrunk:
                    data = shrunk[name]
                elif name.endswith(".reanim.compiled"):
                    data, nt = patch_reanim_compiled(zin.read(name), scale_map)
                    if nt > 0:
                        reanim_patched += 1
                        total_tracks += nt
                else:
                    data = zin.read(name)
                zi = zipfile.ZipInfo(name, date_time=info.date_time)
                zi.compress_type = info.compress_type
                zi.external_attr = info.external_attr
                zout.writestr(zi, data)

    print(f"Done -> {dst}")
    print(f"  Patched {reanim_patched} .reanim.compiled files ({total_tracks} tracks rescaled)")


if __name__ == "__main__":
    main()
