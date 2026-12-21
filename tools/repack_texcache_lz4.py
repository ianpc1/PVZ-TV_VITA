#!/usr/bin/env python3
"""repack_texcache_lz4.py -- Convert PVZ2 (raw RGBA32) texcache -> PVZ3 (LZ4) offline.

Converts an existing ux0:data/pvztv/texcache.{bin,idx} pair (PVZ2) into the
compressed PVZ3 format used by PVZTV-Vita, preserving exact load order and apk_sz.
Uses python-lz4 if installed, otherwise falls back to a built-in pure-Python LZ4 block codec.

Usage:
  python3 tools/repack_texcache_lz4.py path/to/texcache_dir [--out path/to/out_dir]
  python3 tools/repack_texcache_lz4.py --verify path/to/pvz3_dir
"""
import argparse
import os
import struct
import sys

MAGIC_PVZ2 = 0x50565A32  # "PVZ2"
MAGIC_PVZ3 = 0x50565A33  # "PVZ3"

HDR_FMT = struct.Struct("<II")           # magic, apk_sz
PVZ2_ENT_24 = struct.Struct("<QQIHH")    # 8+8+4+2+2 = 24 bytes (exact ARM32 sizeof)
PVZ3_ENT = struct.Struct("<QQIIHHI")     # hash, rel_hash, off, comp_sz, w, h, flags (32 bytes)

try:
    import lz4.block as _lz4_fast  # type: ignore
except ImportError:
    _lz4_fast = None


def lz4_compress_block(src: bytes) -> bytes:
    """Compress raw bytes into standard LZ4 block format (no size prefix)."""
    if _lz4_fast is not None:
        return _lz4_fast.compress(src, store_size=False)

    n = len(src)
    out = bytearray()
    if n < 13:
        _emit_literals(out, src, 0, n)
        return bytes(out)

    htab = [-1] * 4096
    ip = 0
    anchor = 0
    mflimit = n - 12
    matchlimit = n - 5

    def h4(p: int) -> int:
        v = int.from_bytes(src[p:p + 4], "little")
        return ((v * 2654435761) & 0xFFFFFFFF) >> 20

    htab[h4(0)] = 0
    ip = 1
    while ip <= mflimit:
        step = 1
        search = 64
        ref = -1
        while True:
            next_ip = ip + step
            if next_ip > mflimit:
                ref = -1
                break
            h = h4(ip)
            cand = htab[h]
            htab[h] = ip
            if cand >= 0 and (ip - cand) <= 65535 and src[cand:cand + 4] == src[ip:ip + 4]:
                ref = cand
                break
            ip = next_ip
            step = search >> 6
            search += 1
        if ref < 0:
            break

        while ip > anchor and ref > 0 and src[ip - 1] == src[ref - 1]:
            ip -= 1
            ref -= 1

        lit_len = ip - anchor
        tok_pos = len(out)
        out.append(0)
        if lit_len >= 15:
            out[tok_pos] = 0xF0
            rem = lit_len - 15
            while rem >= 255:
                out.append(255)
                rem -= 255
            out.append(rem)
        else:
            out[tok_pos] = lit_len << 4
        if lit_len:
            out.extend(src[anchor:ip])

        out.extend(struct.pack("<H", ip - ref))
        ip += 4
        ref += 4
        mstart = ip
        while ip < matchlimit and src[ip] == src[ref]:
            ip += 1
            ref += 1
        mlen = ip - mstart
        if mlen >= 15:
            out[tok_pos] |= 0x0F
            rem = mlen - 15
            while rem >= 255:
                out.append(255)
                rem -= 255
            out.append(rem)
        else:
            out[tok_pos] |= mlen

        anchor = ip
        if ip <= mflimit:
            htab[h4(ip - 2)] = ip - 2

    _emit_literals(out, src, anchor, n - anchor)
    return bytes(out)


def _emit_literals(out: bytearray, src: bytes, start: int, lit_len: int) -> None:
    if lit_len >= 15:
        out.append(0xF0)
        rem = lit_len - 15
        while rem >= 255:
            out.append(255)
            rem -= 255
        out.append(rem)
    else:
        out.append(lit_len << 4)
    if lit_len:
        out.extend(src[start:start + lit_len])


def lz4_decompress_block(src: bytes, expected_len: int) -> bytes:
    if _lz4_fast is not None:
        return _lz4_fast.decompress(src, uncompressed_size=expected_len)

    out = bytearray()
    ip = 0
    n = len(src)
    while ip < n:
        tok = src[ip]
        ip += 1
        lit_len = tok >> 4
        if lit_len == 15:
            while True:
                s = src[ip]
                ip += 1
                lit_len += s
                if s != 255:
                    break
        out.extend(src[ip:ip + lit_len])
        ip += lit_len
        if ip >= n:
            break
        off = struct.unpack_from("<H", src, ip)[0]
        ip += 2
        if off == 0 or off > len(out):
            raise ValueError(f"invalid LZ4 offset {off}")
        mlen = (tok & 0x0F) + 4
        if (tok & 0x0F) == 15:
            while True:
                s = src[ip]
                ip += 1
                mlen += s
                if s != 255:
                    break
        start = len(out) - off
        if off >= mlen:
            out.extend(out[start:start + mlen])
        else:
            for i in range(mlen):
                out.append(out[start + i])
    if len(out) != expected_len:
        raise ValueError(f"decompressed {len(out)} != expected {expected_len}")
    return bytes(out)


def repack_pvz2_to_pvz3(in_dir: str, out_dir: str) -> None:
    in_idx = os.path.join(in_dir, "texcache.idx")
    in_bin = os.path.join(in_dir, "texcache.bin")
    if not os.path.isfile(in_idx) or not os.path.isfile(in_bin):
        sys.exit(f"Error: texcache.idx / texcache.bin not found in {in_dir}")

    with open(in_idx, "rb") as f:
        idx_data = f.read()
    magic, apk_sz = HDR_FMT.unpack_from(idx_data, 0)
    if magic != MAGIC_PVZ2:
        sys.exit(f"Error: expected PVZ2 magic (0x{MAGIC_PVZ2:08x}), got 0x{magic:08x}")

    os.makedirs(out_dir, exist_ok=True)
    out_idx = os.path.join(out_dir, "texcache.idx.tmp")
    out_bin = os.path.join(out_dir, "texcache.bin.tmp")

    total_raw = 0
    total_disk = 0
    count = 0
    raw_fallback = 0
    cur_off = 0

    with open(in_bin, "rb") as fb_in, open(out_bin, "wb") as fb_out, open(out_idx, "wb") as fi_out:
        fi_out.write(HDR_FMT.pack(MAGIC_PVZ3, apk_sz))
        pos = HDR_FMT.size
        while pos + PVZ2_ENT_24.size <= len(idx_data):
            h, rel_h, off, w, hgt = PVZ2_ENT_24.unpack_from(idx_data, pos)
            pos += PVZ2_ENT_24.size
            nbytes = w * hgt * 4
            if w == 0 or hgt == 0:
                continue
            fb_in.seek(off)
            raw = fb_in.read(nbytes)
            if len(raw) != nbytes:
                continue
            comp = lz4_compress_block(raw) if nbytes >= 64 else b""
            if comp and len(comp) <= nbytes - (nbytes >> 3):
                fb_out.write(comp)
                comp_sz = len(comp)
                disk_sz = comp_sz
            else:
                fb_out.write(raw)
                comp_sz = 0
                disk_sz = nbytes
                raw_fallback += 1
            fi_out.write(PVZ3_ENT.pack(h, rel_h, cur_off, comp_sz, w, hgt, 0))
            cur_off += disk_sz
            total_raw += nbytes
            total_disk += disk_sz
            count += 1

    os.replace(out_bin, os.path.join(out_dir, "texcache.bin"))
    os.replace(out_idx, os.path.join(out_dir, "texcache.idx"))
    ratio = (total_disk / total_raw * 100.0) if total_raw else 0.0
    print(f"Repacked {count} textures (PVZ2 -> PVZ3): "
          f"{total_raw / 1048576:.1f} MB -> {total_disk / 1048576:.1f} MB ({ratio:.1f}%, {raw_fallback} raw)")


def verify_pvz3(d: str) -> None:
    idx_p = os.path.join(d, "texcache.idx")
    bin_p = os.path.join(d, "texcache.bin")
    with open(idx_p, "rb") as f:
        idx_data = f.read()
    magic, apk_sz = HDR_FMT.unpack_from(idx_data, 0)
    if magic != MAGIC_PVZ3:
        sys.exit(f"Error: expected PVZ3 magic, got 0x{magic:08x}")
    count = 0
    total_raw = 0
    total_disk = 0
    with open(bin_p, "rb") as fb:
        pos = HDR_FMT.size
        while pos + PVZ3_ENT.size <= len(idx_data):
            _, _, off, comp_sz, w, hgt, _ = PVZ3_ENT.unpack_from(idx_data, pos)
            pos += PVZ3_ENT.size
            nbytes = w * hgt * 4
            disk_sz = comp_sz if comp_sz else nbytes
            fb.seek(off)
            blob = fb.read(disk_sz)
            assert len(blob) == disk_sz, f"truncated entry {count}"
            if comp_sz:
                dec = lz4_decompress_block(blob, nbytes)
                assert len(dec) == nbytes
            count += 1
            total_raw += nbytes
            total_disk += disk_sz
    print(f"Verified {count} PVZ3 entries (apk_sz={apk_sz}): "
          f"{total_raw / 1048576:.1f} MB raw -> {total_disk / 1048576:.1f} MB on disk")


def main() -> None:
    ap = argparse.ArgumentParser(description="Convert PVZ2 texcache to LZ4-compressed PVZ3.")
    ap.add_argument("dir", help="Directory containing texcache.bin and texcache.idx")
    ap.add_argument("--out", default=None, help="Output directory (defaults to in-place)")
    ap.add_argument("--verify", action="store_true", help="Verify an existing PVZ3 cache")
    args = ap.parse_args()
    if args.verify:
        verify_pvz3(args.dir)
    else:
        repack_pvz2_to_pvz3(args.dir, args.out or args.dir)


if __name__ == "__main__":
    main()
