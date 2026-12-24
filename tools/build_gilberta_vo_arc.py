#!/usr/bin/env python3
"""
Build native MHGU Switch voice ARCs from Gilberta's own 48kHz WAV clips.
Reads the game's original voice ARCs (f/vo/*.arc and m/vo/*.arc) to preserve
each voice's exact SBKR/SRQR bank tables, replaces every rSoundSourceADPCM
entry with Gilberta's DSPADPCM-encoded clips, and deploys into Gilberta's
Wardrobe skin folder so ANY current save voice (Male/Female 1-20, 51-54)
works automatically with zero save editing and zero conflict with other skins.
"""
import argparse
import base64
import json
import os
import struct
import sys
import wave
import zlib

GAME_ROOT = r"D:\Games\V0.20.0"
VANILLA_COM_DIR = os.path.join(GAME_ROOT, r"runtime\data\romfs\nativeNX\arc\player\com")
VOICES_DIR = os.path.join(
    GAME_ROOT,
    r"mods\MHGU_Wardrobe_Forge\romfs\nativeNX\skin\mods\Gilberta\romfs\nativeNX\gilberta\voices",
)
WARDROBE_GILBERTA_COM_DIR = os.path.join(
    GAME_ROOT,
    r"mods\MHGU_Wardrobe_Forge\romfs\nativeNX\skin\mods\Gilberta\romfs\nativeNX\arc\player\com",
)
GLOBAL_VFX_COM_DIR = os.path.join(
    GAME_ROOT,
    r"mods\Gilberta_Valor_VFX\romfs\nativeNX\arc\player\com",
)

EXT_ADPCM = 0x79C47B59

# Tiny silent rSoundSourceADPCM placeholder (zero speech audio)
SILENT_ADPCM_B64 = "eJxjYmBgYAQiPSDNdV3Z5iE7BxMPizYDtUAAEDvII/j+VDN5aAMAxAIDng=="

# 8 balanced 2-tap Nintendo DSPADPCM speech predictor pairs (Q11 fixed point)
SPEECH_COEFS = [
    (0, 0),
    (2048, 0),
    (3686, -1638),
    (3150, -1100),
    (2458, -512),
    (3890, -1843),
    (1536, 0),
    (2867, -1024),
]

# Voice clip suffix -> Gilberta WAV file
SUFFIX_TO_WAV = {
    "_00": "light_01.wav",
    "_01": "slash_01.wav",
    "_02": "heavy_01.wav",
    "_03": "evade_01.wav",
    "_04": "hurt_01.wav",
    "_05": "hurt_02.wav",
    "_06": "hurt_01.wav",
    "_07": "evade_02.wav",
    "_08": "air_01.wav",
    "_09": "light_02.wav",
    "_10": "gp_01.wav",
    "_11": "gp_02.wav",
    "_12": None,  # silent
    "_13": None,  # silent
    "_05rev": "art_01.wav",
}


def load_wav_pcm16_48k(path: str):
    with wave.open(path, "rb") as w:
        ch = w.getnchannels()
        sw = w.getsampwidth()
        sr = w.getframerate()
        n = w.getnframes()
        raw = w.readframes(n)
    if ch != 1 or sw != 2 or sr != 48000:
        raise ValueError(f"{path}: expected 48kHz 16-bit mono WAV, got {sr}Hz {sw*8}-bit {ch}ch")
    return list(struct.unpack(f"<{n}h", raw))


def encode_dspadpcm_frame(samples14, yn1, yn2):
    best_err = 1 << 62
    best_hdr = 0
    best_nibs = None
    best_yn1 = yn1
    best_yn2 = yn2

    for pred_idx, (c1, c2) in enumerate(SPEECH_COEFS):
        ty1, ty2 = yn1, yn2
        max_res = 0
        for s in samples14:
            pred = (c1 * ty1 + c2 * ty2 + 1024) >> 11
            res = abs(s - pred)
            if res > max_res:
                max_res = res
            ty2, ty1 = ty1, s

        shift = 0
        while shift < 12 and (max_res >> shift) > 7:
            shift += 1

        for cand_shift in (shift, min(12, shift + 1)) if shift < 12 else (shift,):
            scale = 1 << cand_shift
            cy1, cy2 = yn1, yn2
            err = 0
            nibs = []
            for s in samples14:
                pred = (c1 * cy1 + c2 * cy2 + 1024) >> 11
                diff = s - pred
                q = int(round(diff / scale))
                if q > 7:
                    q = 7
                elif q < -8:
                    q = -8
                dec = ((q * scale) << 11) + 1024 + (c1 * cy1 + c2 * cy2)
                dec >>= 11
                if dec > 32767:
                    dec = 32767
                elif dec < -32768:
                    dec = -32768
                e = s - dec
                err += e * e
                if err >= best_err:
                    break
                nibs.append(q & 0xF)
                cy2, cy1 = cy1, dec
            if len(nibs) == 14 and err < best_err:
                best_err = err
                best_hdr = (pred_idx << 4) | cand_shift
                best_nibs = nibs
                best_yn1 = cy1
                best_yn2 = cy2

    frame = bytearray(8)
    frame[0] = best_hdr
    for i in range(7):
        frame[1 + i] = (best_nibs[i * 2] << 4) | best_nibs[i * 2 + 1]
    return bytes(frame), best_yn1, best_yn2


def encode_r_sound_source_adpcm(samples):
    orig_n = len(samples)
    padded = list(samples) + [0] * 14
    rem = len(padded) % 14
    if rem:
        padded.extend([0] * (14 - rem))

    n_frames = len(padded) // 14
    adpcm = bytearray()
    yn1 = 0
    yn2 = 0
    for f in range(n_frames):
        chunk = padded[f * 14 : (f + 1) * 14]
        fr, yn1, yn2 = encode_dspadpcm_frame(chunk, yn1, yn2)
        adpcm.extend(fr)

    dsize = len(adpcm)
    dur = orig_n / 48000.0

    hdr = bytearray(0x78)
    struct.pack_into("<IHHIf", hdr, 0x00, 2, 1, 0x0100, dsize, dur)
    hdr[0x10:0x18] = bytes([0xE1, 0x07, 0x08, 0x02, 0x0C, 0x04, 0x2A, 0x00])
    flat_coefs = [v for pair in SPEECH_COEFS for v in pair]
    struct.pack_into("<16h", hdr, 0x18, *flat_coefs)
    struct.pack_into("<IIII", hdr, 0x60, orig_n, 48000, 0, 0)
    struct.pack_into("<II", hdr, 0x70, max(0, orig_n - 1), 0)

    return bytes(hdr) + bytes(adpcm[:-4])


def parse_arc_v17(data: bytes):
    magic, ver, cnt = struct.unpack_from("<4sHH", data, 0)
    if magic != b"ARC\x00" or ver != 17:
        raise ValueError(f"Unsupported ARC header: magic={magic!r}, ver={ver}")
    entries = []
    for i in range(cnt):
        e_off = 12 + i * 80
        name = data[e_off : e_off + 64].split(b"\x00", 1)[0].decode("ascii")
        ext_hash, csize, flags_raw, foff = struct.unpack_from("<IIII", data, e_off + 64)
        zdata = data[foff : foff + csize]
        entries.append((name, ext_hash, flags_raw, zdata))
    return entries


def build_arc_v17(entries):
    cnt = len(entries)
    data_start = 0x8000
    assert 12 + cnt * 80 <= data_start

    out = bytearray(data_start)
    struct.pack_into("<4sHH", out, 0, b"ARC\x00", 17, cnt)

    cur_off = data_start
    for i, (path_str, ext_hash, flags_raw, zdata) in enumerate(entries):
        path_b = path_str.encode("ascii")
        assert len(path_b) < 64
        e_off = 12 + i * 80
        out[e_off : e_off + len(path_b)] = path_b
        struct.pack_into("<IIII", out, e_off + 64, ext_hash, len(zdata), flags_raw, cur_off)
        out.extend(zdata)
        cur_off += len(zdata)

    return bytes(out)


def pick_wav_for_entry(name: str, suffix_map: dict, rev_fallback, default_fallback):
    base = name.rsplit("\\", 1)[-1].lower()
    for suf in sorted(suffix_map.keys(), key=len, reverse=True):
        if base.endswith(suf):
            return suffix_map[suf]
    if "rev" in base:
        return rev_fallback
    return default_fallback


def main():
    parser = argparse.ArgumentParser(description="Build native MHGU Switch voice ARCs from 48kHz mono WAVs.")
    parser.add_argument(
        "--global-out",
        action="store_true",
        help="Also write patched voice ARCs to mods/Gilberta_Valor_VFX (global override).",
    )
    parser.add_argument(
        "--only",
        default="",
        help="Optional single voice selector, e.g. f05 or m03 (default: all f/vo and m/vo ARCs).",
    )
    parser.add_argument(
        "--map",
        dest="map_path",
        default="",
        help="Optional JSON file mapping clip suffixes (e.g. '_00', '_10', '_05rev') to WAV filenames or null.",
    )
    parser.add_argument(
        "--dump-map",
        nargs="?",
        const="-",
        default=None,
        help="Dump the default suffix-to-WAV JSON template to stdout (or a file path) and exit.",
    )
    parser.add_argument(
        "--wav-dir",
        default=VOICES_DIR,
        help=f"Source directory containing 48kHz 16-bit mono WAV files (default: {VOICES_DIR}).",
    )
    parser.add_argument(
        "--out-dir",
        default=WARDROBE_GILBERTA_COM_DIR,
        help=f"Output player/com directory where {{f,m}}/vo/*.arc are written (default: {WARDROBE_GILBERTA_COM_DIR}).",
    )
    parser.add_argument(
        "--vanilla-dir",
        default=VANILLA_COM_DIR,
        help=f"Vanilla game arc/player/com directory (default: {VANILLA_COM_DIR}).",
    )
    args = parser.parse_args()

    if args.dump_map is not None:
        template = dict(SUFFIX_TO_WAV)
        template["_rev_default"] = "art_01.wav"
        template["_default"] = "slash_01.wav"
        text = json.dumps(template, ensure_ascii=False, indent=2)
        if args.dump_map == "-":
            print(text)
        else:
            with open(args.dump_map, "w", encoding="utf-8") as f:
                f.write(text + "\n")
            print(f"[OK] Wrote voice map template to {args.dump_map}")
        return

    if args.map_path:
        with open(args.map_path, "r", encoding="utf-8") as f:
            raw_map = json.load(f)
        suffix_map = {k.lower(): v for k, v in raw_map.items() if k not in ("_default", "_rev_default")}
        non_null = [v for v in suffix_map.values() if v is not None]
        first_wav = non_null[0] if non_null else None
        default_fallback = raw_map.get("_default", first_wav)
        rev_fallback = raw_map.get("_rev_default", default_fallback)
    else:
        suffix_map = dict(SUFFIX_TO_WAV)
        rev_fallback = "art_01.wav"
        default_fallback = "slash_01.wav"

    voices_dir = args.wav_dir
    vanilla_com_dir = args.vanilla_dir

    if not os.path.isdir(voices_dir):
        print(f"[ERROR] Voices dir not found: {voices_dir}", file=sys.stderr)
        sys.exit(1)
    if not os.path.isdir(vanilla_com_dir):
        print(f"[ERROR] Vanilla com dir not found: {vanilla_com_dir}", file=sys.stderr)
        sys.exit(1)

    silent_z = base64.b64decode(SILENT_ADPCM_B64)
    silent_raw_len = len(zlib.decompress(silent_z))

    # Pre-encode all unique WAV clips ONCE
    print("[1/2] Encoding 48kHz WAV clips to Switch DSPADPCM...")
    wav_cache = {}
    unique_wavs = sorted({
        w for w in list(suffix_map.values()) + [rev_fallback, default_fallback] if w is not None
    })
    for wav_name in unique_wavs:
        full_wav = wav_name if os.path.isabs(wav_name) else os.path.join(voices_dir, wav_name)
        pcm = load_wav_pcm16_48k(full_wav)
        raw = encode_r_sound_source_adpcm(pcm)
        zdata = zlib.compress(raw, 6)
        wav_cache[wav_name] = (len(raw), zdata)
        print(f"  [ENCODED] {wav_name:14s} ({len(pcm)/48000.0:.2f}s, {len(raw)} -> {len(zdata)} B)")

    # Determine target voice ARCs
    targets = []
    for gender in ("f", "m"):
        vo_dir = os.path.join(vanilla_com_dir, gender, "vo")
        if not os.path.isdir(vo_dir):
            continue
        for fname in sorted(os.listdir(vo_dir)):
            if not fname.lower().endswith(".arc"):
                continue
            vid = f"{gender}{fname[:-4]}"
            if args.only and vid.lower() != args.only.lower():
                continue
            targets.append((gender, fname, os.path.join(vo_dir, fname)))

    if not targets:
        print(f"[ERROR] No matching vanilla voice ARCs found (filter={args.only!r})", file=sys.stderr)
        sys.exit(1)

    out_roots = [args.out_dir]
    if args.global_out and GLOBAL_VFX_COM_DIR not in out_roots:
        out_roots.append(GLOBAL_VFX_COM_DIR)

    print(f"[2/2] Repacking {len(targets)} native voice ARCs...")
    for gender, fname, src_arc in targets:
        with open(src_arc, "rb") as f:
            raw_arc = f.read()
        orig_entries = parse_arc_v17(raw_arc)
        new_entries = []
        for name, ext_hash, flags_raw, zdata in orig_entries:
            if ext_hash == EXT_ADPCM:
                wav_name = pick_wav_for_entry(name, suffix_map, rev_fallback, default_fallback)
                if wav_name is None:
                    new_entries.append((name, ext_hash, 0x40000000 | silent_raw_len, silent_z))
                else:
                    rlen, cz = wav_cache[wav_name]
                    new_entries.append((name, ext_hash, 0x40000000 | rlen, cz))
            else:
                new_entries.append((name, ext_hash, flags_raw, zdata))
        rebuilt = build_arc_v17(new_entries)
        for root in out_roots:
            dst = os.path.join(root, gender, "vo", fname)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as f:
                f.write(rebuilt)
    print(f"[OK] Deployed {len(targets)} native voice ARCs to:")
    for root in out_roots:
        print(f"     {root}\\{{f,m}}\\vo\\*.arc")


if __name__ == "__main__":
    main()
