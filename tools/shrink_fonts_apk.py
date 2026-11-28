#!/usr/bin/env python3
"""Repack all 23 bitmap font PNGs in assets/files/data/ at 100% ORIGINAL FULL HD
resolution by stripping unused CJK glyphs (0x3000..0x9FFF, 0xF900..0xFAFF,
0xFF00..0xFFEF) and packing all Latin/ASCII/Spanish/symbol/icon glyphs into
compact <=512px atlases (~6 MB total RGBA vs 123.4 MB original -> -117 MB CPU RAM
with ZERO loss of sharpness on numbers and English/Spanish text)."""
import concurrent.futures
import os
import re
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

SRC_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-orig-gfx.apk"
DST_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-fonts-half.apk"


def is_cjk(ch: str) -> bool:
    if len(ch) != 1:
        return False
    cp = ord(ch)
    return (0x3000 <= cp <= 0x9FFF) or (0xF900 <= cp <= 0xFAFF) or (0xFF00 <= cp <= 0xFFEF)


def parse_charlist(body: str) -> list[str]:
    return [a if a != "" else b for a, b in re.findall(r"'([^']*)'|\"([^\"]*)\"", body)]


def decode_png_rgba(raw: bytes) -> tuple[int, int, bytes]:
    assert len(raw) >= 24 and raw[:8] == b"\x89PNG\r\n\x1a\n"
    w, h = struct.unpack(">II", raw[16:24])
    with tempfile.TemporaryDirectory() as td:
        p = os.path.join(td, "in.png")
        with open(p, "wb") as f:
            f.write(raw)
        rgba = subprocess.check_output(
            ["ffmpeg", "-loglevel", "error", "-i", p, "-f", "rawvideo", "-pix_fmt", "rgba", "-"]
        )
    assert len(rgba) == w * h * 4
    return w, h, rgba


def encode_png_rgba(w: int, h: int, rgba: bytes) -> bytes:
    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    stride = w * 4
    raw = bytearray((stride + 1) * h)
    for y in range(h):
        raw[y * (stride + 1)] = 0
        raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)] = rgba[y * stride : (y + 1) * stride]
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=1)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def repack_font_png(item):
    stem, png_name, raw_png, rects = item
    ow, oh, src = decode_png_rgba(raw_png)
    # Sort rects tallest-first for compact shelf packing with 1px transparent padding
    valid = [r for r in rects if r[2] > 0 and r[3] > 0 and r[0] + r[2] <= ow and r[1] + r[3] <= oh]
    valid.sort(key=lambda r: (-r[3], -r[2]))

    pad = 1
    max_glyph_w = max((r[2] for r in valid), default=16)
    atlas_w = 512 if sum((r[2] + pad) * (r[3] + pad) for r in valid) > 256 * 256 else 256
    atlas_w = max(atlas_w, max_glyph_w + pad * 2)

    placements = {}
    x, y, row_h = pad, pad, 0
    for r in valid:
        ox, oy, rw, rh = r
        if x + rw + pad > atlas_w:
            x = pad
            y += row_h + pad
            row_h = 0
        placements[r] = (x, y, rw, rh)
        x += rw + pad
        if rh > row_h:
            row_h = rh

    atlas_h = max(16, y + row_h + pad)
    dst = bytearray(atlas_w * atlas_h * 4)
    for (ox, oy, rw, rh), (nx, ny, _, _) in placements.items():
        for row in range(rh):
            s0 = ((oy + row) * ow + ox) * 4
            d0 = ((ny + row) * atlas_w + nx) * 4
            dst[d0 : d0 + rw * 4] = src[s0 : s0 + rw * 4]

    out_png = encode_png_rgba(atlas_w, atlas_h, bytes(dst))
    return stem, png_name, out_png, placements, (ow, oh), (atlas_w, atlas_h)


def rewrite_font_txt(text: str, rect_maps: dict) -> str:
    # Map layer -> image stem
    layer_img = {}
    for m in re.finditer(r"LayerSetImage\s+(\S+)\s+'([^']+)'", text):
        layer_img[m.group(1)] = m.group(2).lower()

    # Parse all Define *CharList
    charlists = {}
    for m in re.finditer(r"Define\s+(\S+)\s*\((.*?)\)\s*;", text, re.S):
        if "charlist" in m.group(1).lower():
            charlists[m.group(1)] = parse_charlist(m.group(2))

    def _replace_map(m):
        prefix, layer, clname, body, suffix = m.group(1), m.group(2), m.group(3), m.group(4), m.group(5)
        img_stem = layer_img.get(layer)
        rmap = rect_maps.get(img_stem, {})
        cl = charlists.get(clname, [])
        rects = [tuple(map(int, x)) for x in re.findall(r"\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)", body)]
        assert len(cl) == len(rects), f"char/rect count mismatch in layer {layer}: {len(cl)} != {len(rects)}"
        new_rects = []
        for ch, r in zip(cl, rects):
            if r[2] == 0 and r[3] == 0:
                new_rects.append("(0,0,0,0)")
            elif not is_cjk(ch) and r in rmap:
                nx, ny, nw, nh = rmap[r]
                new_rects.append(f"({nx},{ny},{nw},{nh})")
            else:
                new_rects.append("(0,0,0,0)")
        return f"{prefix}({', '.join(new_rects)}){suffix}"

    return re.sub(
        r"(LayerSetImageMap\s+(\S+)\s+(\S+)\s*)\((.*?)\)(\s*;)",
        _replace_map,
        text,
        flags=re.S,
    )


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else SRC_APK
    dst = sys.argv[2] if len(sys.argv) > 2 else DST_APK

    with zipfile.ZipFile(src, "r") as zin:
        infos = zin.infolist()

        # 1. Scan all 26 font .txt files to collect every non-CJK glyph rect needed per PNG
        needed_rects: dict[str, set] = {}
        txt_files = {}
        for info in infos:
            if info.filename.startswith("assets/files/data/") and info.filename.lower().endswith(".txt"):
                raw = zin.read(info.filename)
                has_bom = raw.startswith(b"\xef\xbb\xbf")
                text = raw.decode("utf-8-sig")
                txt_files[info.filename] = (has_bom, text)

                layer_img = {}
                for m in re.finditer(r"LayerSetImage\s+(\S+)\s+'([^']+)'", text):
                    layer_img[m.group(1)] = m.group(2).lower()
                charlists = {}
                for m in re.finditer(r"Define\s+(\S+)\s*\((.*?)\)\s*;", text, re.S):
                    if "charlist" in m.group(1).lower():
                        charlists[m.group(1)] = parse_charlist(m.group(2))
                for m in re.finditer(r"LayerSetImageMap\s+(\S+)\s+(\S+)\s*\((.*?)\)\s*;", text, re.S):
                    layer, clname, body = m.group(1), m.group(2), m.group(3)
                    stem = layer_img.get(layer)
                    if not stem:
                        continue
                    cl = charlists.get(clname, [])
                    rects = [tuple(map(int, x)) for x in re.findall(r"\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)", body)]
                    s = needed_rects.setdefault(stem, set())
                    for ch, r in zip(cl, rects):
                        if not is_cjk(ch) and r[2] > 0 and r[3] > 0:
                            s.add(r)

        # 2. Repack each of the 23 font PNGs at 100% native resolution
        jobs = []
        for info in infos:
            if info.filename.startswith("assets/files/data/") and info.filename.lower().endswith(".png"):
                stem = os.path.splitext(os.path.basename(info.filename))[0].lower()
                jobs.append((stem, info.filename, zin.read(info.filename), needed_rects.get(stem, set())))

        print(f"Repacking {len(jobs)} font PNGs at 100% FULL HD (Latin/symbols only)...")
        repacked_pngs = {}
        rect_maps = {}
        orig_rgba = 0
        new_rgba = 0
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for stem, png_name, out_png, placements, (ow, oh), (nw, nh) in ex.map(repack_font_png, jobs):
                repacked_pngs[png_name] = out_png
                rect_maps[stem] = placements
                orig_rgba += ow * oh * 4
                new_rgba += nw * nh * 4
                print(f"  {os.path.basename(png_name):34s} {ow:4d}x{oh:<4d} -> {nw:3d}x{nh:<3d} ({len(placements)} glyphs @ 100%)")

        # 3. Rewrite all 26 font .txt files with exact new glyph coords (metrics 100% untouched)
        with zipfile.ZipFile(dst, "w") as zout:
            for info in infos:
                name = info.filename
                if name in repacked_pngs:
                    data = repacked_pngs[name]
                elif name in txt_files:
                    has_bom, text = txt_files[name]
                    new_text = rewrite_font_txt(text, rect_maps)
                    data = (b"\xef\xbb\xbf" if has_bom else b"") + new_text.encode("utf-8")
                else:
                    data = zin.read(name)
                zi = zipfile.ZipInfo(name, date_time=info.date_time)
                zi.compress_type = info.compress_type
                zi.external_attr = info.external_attr
                zout.writestr(zi, data)

    print(f"Done -> {dst}")
    print(f"  All {len(repacked_pngs)} fonts at 100% FULL HD: {orig_rgba/1e6:.1f} MB -> {new_rgba/1e6:.1f} MB RGBA (saved {(orig_rgba-new_rgba)/1e6:.1f} MB CPU RAM!)")


if __name__ == "__main__":
    main()
