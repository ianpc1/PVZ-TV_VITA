#!/usr/bin/env python3
"""Extract English menu button PNGs from PvZTouchTVFix 4.0.5's SEXYTEX atlas
(assets/files/reanim/mainmenu3/menu-atlas1.tex + menu-atlas.xml) AND all
translated English images listed by assets/paks/2.ChangeGameChina.zip
(mail, zombie notes, store signs, Zombatar, StartReady/Set/Plant, FinalWave,
ZombiesWon, etc., mirroring pvz_english.c) and inject them into
ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk without needing a second APK on Vita."""
import io
import os
import re
import struct
import sys
import zipfile
import zlib

EN_APK = "APK/PvZTouchTVFix 4.0.5 [28-08-24].apk"
CN_APK = "APK/PvZ-TV-v1.1.5-261124-release.apk"
TARGET_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk"

IMG_EXTS = (".png", ".jpg", ".jpeg", ".gif", ".tga", ".bmp")

# Same overrides as pvz_english.c (k_take_en / k_keep_game):
TAKE_EN = {
    "assets/files/reanim/finalwave.png",
    "assets/files/reanim/zombieswon.png",
    "assets/files/reanim/mainmenu3/pvz_logo.png",
    "assets/files/images/pvz_logo.png",
    "assets/files/reanim/mainmenu3/survival button.png",
    "assets/files/reanim/mainmenu3/survival pressed.png",
    "assets/files/reanim/mainmenu3/survival selected.png",
    "assets/files/images/survival_button.png",
    "assets/files/reanim/mainmenu3/almanac plant 10.png",
    "assets/files/images/guide.png",
}
KEEP_GAME = {
    "assets/files/images/store_speechbubble2.png",
}

# Authentic thick PopCap English bitmap fonts from PvZTouchTVFix 4.0.5 (all <= 4096px wide,
# ~3.4 MB RGBA total). Replaces the thin CJK-style Latin glyphs from the Chinese APK
# (notably ContinuumBold14 for the sun counter and Pico129 for seed packet costs).
EN_FONT_STEMS = {
    "continuumbold14",
    "continuumbold14outback",
    "pico129",
    "pix118bold",
    "briannetod12",
    "briannetod16",
    "dwarventodcraft12",
    "dwarventodcraft15",
    "dwarventodcraft18",
    "dwarventodcraft18brightgreeninset",
    "dwarventodcraft18greeninset",
    "dwarventodcraft18yellow",
    "dwarventodcraft24",
    "houseofterror16",
    "houseofterror16outline",
    "houseofterror20",
    "houseofterror20outline",
}


def encode_png_rgba(w: int, h: int, rgba: bytes) -> bytes:
    """Minimal pure-Python RGBA PNG encoder (zlib level 1 for fast Vita decode)."""
    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    stride = w * 4
    raw = bytearray((stride + 1) * h)
    for y in range(h):
        raw[y * (stride + 1)] = 0  # filter type None
        raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)] = rgba[y * stride : (y + 1) * stride]

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=1)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def decode_sexytex_rgba(raw: bytes) -> tuple[int, int, bytearray]:
    assert len(raw) >= 48 and raw[:8] == b"SEXYTEX\x00", "not a SEXYTEX file"
    tw, th, fmt = struct.unpack_from("<3I", raw, 12)
    assert fmt == 2, f"unsupported SEXYTEX format {fmt}"
    px = bytearray(zlib.decompress(raw[48:]))
    assert len(px) == tw * th * 4, f"size mismatch {len(px)} != {tw*th*4}"
    # B G R A -> R G B A
    px[0::4], px[2::4] = px[2::4], px[0::4]
    return tw, th, px


def extract_atlas_pngs(zen: zipfile.ZipFile, xml_path: str) -> dict[str, bytes]:
    txt = zen.read(xml_path).decode("utf-8", "replace")
    out = {}
    m_atlas = re.search(r'<atlas\s+[^>]*base="([^"]+)"[^>]*path="([^"]+)"', txt)
    assert m_atlas, "missing <atlas> tag"
    base = m_atlas.group(1).strip("/")
    tex_name = m_atlas.group(2)
    tex_path = f"assets/files/{base}/{tex_name}.tex"
    tw, th, px = decode_sexytex_rgba(zen.read(tex_path))
    for m in re.finditer(r'<image\s+name="([^"]+)"\s+x="(\d+)"\s+y="(\d+)"\s+w="(\d+)"\s+h="(\d+)"', txt):
        name = m.group(1)
        x, y, w, h = (int(m.group(i)) for i in range(2, 6))
        if w <= 0 or h <= 0 or x + w > tw or y + h > th:
            continue
        sub = bytearray(w * h * 4)
        for row in range(h):
            s0 = ((y + row) * tw + x) * 4
            sub[row * w * 4 : (row + 1) * w * 4] = px[s0 : s0 + w * 4]
        full_key = f"assets/files/{base}/{name}".lower()
        out[full_key] = encode_png_rgba(w, h, bytes(sub))
    return out


def main():
    en_apk = sys.argv[1] if len(sys.argv) > 1 else EN_APK
    target = sys.argv[2] if len(sys.argv) > 2 else TARGET_APK
    cn_apk = sys.argv[3] if len(sys.argv) > 3 else CN_APK

    with zipfile.ZipFile(en_apk, "r") as zen, zipfile.ZipFile(cn_apk, "r") as zcn:
        replacements = extract_atlas_pngs(zen, "assets/files/reanim/mainmenu3/menu-atlas.xml")
        en_names = {n.lower(): n for n in zen.namelist()}
        cn_names = {n.lower(): n for n in zcn.namelist()}
        # Mirror pvz_english.c: take every translated image in 2.ChangeGameChina.zip
        # whose Chinese original matches game.apk (plus TAKE_EN, minus KEEP_GAME & data/ fonts).
        pak_added = 0
        with zipfile.ZipFile(io.BytesIO(zen.read("assets/paks/2.ChangeGameChina.zip")), "r") as zpak:
            for p in zpak.namelist():
                if p.endswith("/"):
                    continue
                rel = p.lower()
                if rel.startswith("files/"):
                    rel = rel[len("files/"):]
                if rel.startswith("data/") or not rel.endswith(IMG_EXTS):
                    continue
                full = "assets/files/" + rel
                if full in KEEP_GAME or full not in en_names or full not in cn_names:
                    continue
                if full in TAKE_EN or zpak.read(p) == zcn.read(cn_names[full]):
                    replacements[full] = zen.read(en_names[full])
                    pak_added += 1
        # Collect authentic PopCap English fonts (and drop matching CN sheets so
        # SexyApp never mixes a CN NAME.png with an EN NAME_.png / NAME_.gif).
        en_fonts = {}
        drop_cn_fonts = set()
        for stem in EN_FONT_STEMS:
            drop_cn_fonts.add(f"assets/files/data/{stem}.png")
            drop_cn_fonts.add(f"assets/files/data/{stem}_.png")
            drop_cn_fonts.add(f"assets/files/data/{stem}_.gif")
            drop_cn_fonts.add(f"assets/files/data/{stem}.txt")
            for suf in (".txt", ".png", "_.png", "_.gif"):
                k = f"assets/files/data/{stem}{suf}"
                if k in en_names:
                    en_fonts[en_names[k]] = zen.read(en_names[k])
        print(f"Prepared {len(replacements)} English textures (menu atlas + {pak_added} from 2.ChangeGameChina.zip) "
              f"+ {len(en_fonts)} PopCap English font files")

    tmp = target + ".tmp"
    replaced = []
    with zipfile.ZipFile(target, "r") as zin, zipfile.ZipFile(tmp, "w") as zout:
        for info in zin.infolist():
            k = info.filename.lower()
            if k in drop_cn_fonts:
                continue
            if k in replacements:
                data = replacements[k]
                replaced.append(os.path.basename(info.filename))
            else:
                data = zin.read(info.filename)
            zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            zi.compress_type = info.compress_type
            zi.external_attr = info.external_attr
            zout.writestr(zi, data)
        for fn, data in sorted(en_fonts.items()):
            zi = zipfile.ZipInfo(fn)
            zi.compress_type = zipfile.ZIP_DEFLATED
            zout.writestr(zi, data)

    os.replace(tmp, target)
    print(f"Injected {len(replaced)} English menu PNGs into {target}:")
    for n in sorted(replaced)[:15]:
        print(" ", n)
    if len(replaced) > 15:
        print(f"  ... (+{len(replaced) - 15} more)")


if __name__ == "__main__":
    main()
