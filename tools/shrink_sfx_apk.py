#!/usr/bin/env python3
"""Convert short SFX .ogg/.wav files (assets/files/sounds/* except
ZombiesOnYourLawn.ogg, plus assets/files/addonFiles/**/*; leaving
music/*.ogg and *.xm untouched) to 16000 Hz mono 16-bit PCM .wav (ZIP_STORED)
so AudiereSoundManager loads them with zero Vorbis CPU decoding and ~27% less
RAM on PS Vita."""
import argparse
import concurrent.futures
import os
import subprocess
import sys
import tempfile
import zipfile

TARGET_APK = "ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk"


def is_sfx_audio(fn: str) -> bool:
    fl = fn.lower()
    if not (fl.endswith(".ogg") or fl.endswith(".wav")):
        return False
    if fl == "assets/files/sounds/zombiesonyourlawn.ogg":
        return False
    return fl.startswith("assets/files/sounds/") or fl.startswith("assets/files/addonfiles/")


def transcode_to_wav(item):
    name, raw, rate = item
    wav_name = name[:-4] + ".wav"
    ext = ".wav" if name.lower().endswith(".wav") else ".ogg"
    with tempfile.TemporaryDirectory() as td:
        inp = os.path.join(td, "in" + ext)
        out = os.path.join(td, "out.wav")
        with open(inp, "wb") as f:
            f.write(raw)
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-i", inp,
             "-ar", str(rate), "-ac", "1", "-c:a", "pcm_s16le", out],
            check=True,
        )
        with open(out, "rb") as f:
            out_bytes = f.read()
    return name, wav_name, out_bytes, len(raw), len(out_bytes)


def main():
    ap = argparse.ArgumentParser(description="Convert PvZ SFX to mono PCM .wav (ZIP_STORED) for PS Vita.")
    ap.add_argument("apk", nargs="?", default=TARGET_APK, help="Target APK path (modified in-place)")
    ap.add_argument("--rate", type=int, default=16000, help="Output sample rate in Hz (default: 16000)")
    args = ap.parse_args()
    target = args.apk
    with zipfile.ZipFile(target, "r") as zin:
        infos = zin.infolist()
        items = [(i.filename, zin.read(i.filename), args.rate) for i in infos if is_sfx_audio(i.filename)]
        print(f"Converting {len(items)} SFX files to {args.rate} Hz mono PCM .wav...")
        done = {}
        old_b = new_b = 0
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
            for name, wav_name, out_bytes, ob, nb in ex.map(transcode_to_wav, items):
                done[name] = (wav_name, out_bytes)
                old_b += ob
                new_b += nb

        tmp = target + ".tmp"
        with zipfile.ZipFile(tmp, "w") as zout:
            for info in infos:
                name = info.filename
                if name in done:
                    wav_name, data = done[name]
                    zi = zipfile.ZipInfo(wav_name, date_time=info.date_time)
                    zi.compress_type = zipfile.ZIP_STORED
                    zi.external_attr = info.external_attr
                    zout.writestr(zi, data)
                else:
                    zi = zipfile.ZipInfo(name, date_time=info.date_time)
                    zi.compress_type = info.compress_type
                    zi.external_attr = info.external_attr
                    zout.writestr(zi, zin.read(name))

    os.replace(tmp, target)
    print(f"Done -> {target} (SFX .ogg -> .wav: {old_b/1e6:.2f} MB -> {new_b/1e6:.2f} MB)")


if __name__ == "__main__":
    main()
