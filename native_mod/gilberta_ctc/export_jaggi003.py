"""Remap validated MHGU Native CTC ARCs into a target armor set (default: Female Jaggi 003)."""
import argparse
import struct
import sys
import zlib
from pathlib import Path

root = Path(__file__).resolve().parent
sys.path.insert(0, str(root / "mt"))
from MT_Framework_Tools import MTframework_MHGU_phys as phys

MRL_MAGIC = b"MRL\x00"

SOURCES = {
    "helm": ("198", root / "mixed" / "198" / "helm.arc"),
    "body": ("390", root / "mixed" / "390" / "body.arc"),
    "arm":  ("390", root / "mixed" / "390" / "arm.arc"),
    "wst":  ("390", root / "mixed" / "390" / "wst.arc"),
    "leg":  ("223", root / "mixed" / "223" / "leg.arc"),
}


def patch_mrl_tex(
    body: bytes,
    src_num: str,
    tgt_num: str,
    part: str,
    src_gender: str = "f",
    tgt_gender: str = "f",
) -> bytes:
    b = bytearray(body)
    cnt = struct.unpack_from("<I", b, 0x0C)[0]
    old_mod = f"\\mod\\{src_gender}\\".encode("ascii")
    new_mod = f"\\mod\\{tgt_gender}\\".encode("ascii")
    old_pl = f"\\pl{src_num}\\".encode("ascii")
    new_pl = f"\\pl{tgt_num}\\".encode("ascii")
    old_base = f"{src_gender}_{part}{src_num}".encode("ascii")
    new_base = f"{tgt_gender}_{part}{tgt_num}".encode("ascii")
    for i in range(min(cnt, 64)):
        off = 0x28 + i * 76
        if off + 64 > len(b):
            break
        s = bytes(b[off:off + 64]).split(b"\x00", 1)[0]
        ns = s.replace(old_mod, new_mod).replace(old_pl, new_pl).replace(old_base, new_base)
        if ns != s:
            ns = ns[:63]
            b[off:off + 64] = ns + b"\x00" + b"\xcd" * (63 - len(ns))
    return bytes(b)


def remap_arc(
    src_path: Path,
    src_num: str,
    tgt_num: str,
    part: str,
    dst_path: Path,
    src_gender: str = "f",
    tgt_gender: str = "f",
) -> None:
    entries = phys.arc_entries(src_path.read_bytes())
    old_mod = f"\\mod\\{src_gender}\\"
    new_mod = f"\\mod\\{tgt_gender}\\"
    old_pl = f"\\pl{src_num}\\"
    new_pl = f"\\pl{tgt_num}\\"
    old_base = f"{src_gender}_{part}{src_num}"
    new_base = f"{tgt_gender}_{part}{tgt_num}"

    out_entries = []
    for e in entries:
        body = e["body"]
        name = (
            e["name"]
            .replace(old_mod, new_mod)
            .replace(old_pl, new_pl)
            .replace(old_base, new_base)
        )
        if body[:4] == MRL_MAGIC:
            body = patch_mrl_tex(body, src_num, tgt_num, part, src_gender, tgt_gender)
        raw = zlib.compress(body, 9)
        flag = (e["flag"] & 0xFF000000) | (len(body) & 0xFFFFFF)
        out_entries.append(dict(name=name, hash=e["hash"], raw=raw, flag=flag, size=len(body)))

    dst_path.parent.mkdir(parents=True, exist_ok=True)
    dst_path.write_bytes(phys.arc_build(out_entries))
    # Verify round-trip names
    check = phys.arc_entries(dst_path.read_bytes())
    mod = phys.find_entry(check, b"MOD\x00")
    expected = f"player\\mod\\{tgt_gender}\\pl{tgt_num}\\{tgt_gender}_{part}{tgt_num}"
    assert mod["name"] == expected, f"Expected {expected}, got {mod['name']}"
    print(f"[OK] {part}.arc -> {mod['name']} ({dst_path.stat().st_size} bytes, {len(check)} entries)")


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Remap MHGU armor ARCs (and internal MRL texture paths) to another armor set."
    )
    parser.add_argument("--src-gender", choices=("f", "m"), default="f", help="Source gender (default: f)")
    parser.add_argument("--gender", choices=("f", "m"), default=None, help="Target gender (default: same as --src-gender)")
    parser.add_argument("--target", default="003", help="Target 3-digit armor set ID (default: 003)")
    parser.add_argument("--src-dir", default="", help="Optional folder containing source {helm,body,arm,wst,leg}.arc")
    parser.add_argument("--src-num", default="", help="Source 3-digit armor set ID when --src-dir is specified")
    parser.add_argument("--out-dir", default="", help="Output directory (default: jaggi003/003 or remapped_<g><id>/<id>)")
    parser.add_argument(
        "--parts",
        default="helm,body,arm,wst,leg",
        help="Comma-separated parts to remap (default: helm,body,arm,wst,leg)",
    )
    args = parser.parse_args()

    tgt_gender = args.gender or args.src_gender
    tgt_num = args.target.zfill(3)
    parts = [p.strip() for p in args.parts.split(",") if p.strip()]

    if args.src_dir:
        if not args.src_num:
            parser.error("--src-num is required when --src-dir is specified")
        src_dir = Path(args.src_dir)
        src_num_fixed = args.src_num.zfill(3)
        plan = {p: (src_num_fixed, src_dir / f"{p}.arc") for p in parts}
    else:
        plan = {p: SOURCES[p] for p in parts}

    if args.out_dir:
        out_dir = Path(args.out_dir)
    elif tgt_gender == "f" and tgt_num == "003" and not args.src_dir:
        out_dir = root / "jaggi003" / "003"
    else:
        out_dir = root / f"remapped_{tgt_gender}{tgt_num}" / tgt_num

    for part, (src_num, src_path) in plan.items():
        remap_arc(src_path, src_num, tgt_num, part, out_dir / f"{part}.arc", args.src_gender, tgt_gender)


if __name__ == "__main__":
    main()
