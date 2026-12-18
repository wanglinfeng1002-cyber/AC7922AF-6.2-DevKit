"""Package the original MiSans files as embedded font resources (Medium + Bold)."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import runpy
import struct
import zlib

# MTF2 uses smaller independent blocks to bound decode work on a cache miss.
BLOCK_SIZE = 8192
ROOT = Path(__file__).resolve().parents[1]
FONT_CANDIDATES = (
    ROOT / "assets" / "MiSans-Medium.ttf",
    ROOT / "output" / "aquarium_sd" / "aquarium" / "misans.ttf",
)
BOLD_CANDIDATES = (
    ROOT / "assets" / "MiSans-Bold.ttf",
)
AGREEMENT = ROOT / "assets" / "MiSans-LICENSE.pdf"
INSTALLER = ROOT / "assets" / "font-installer.img"
FONT_ASSET = "ASSETS/MISANS.BIN"
BOLD_OUTPUT = "misans_b.bin"

def resolve_font_path():
    override = os.environ.get("MISANS_TTF") or os.environ.get("COVERDESK_MISANS_TTF")
    if override:
        return Path(override).resolve()
    for candidate in FONT_CANDIDATES:
        if candidate.is_file():
            return candidate.resolve()
    return FONT_CANDIDATES[0]


def resolve_bold_font_path():
    override = os.environ.get("COVERDESK_MISANS_BOLD_TTF")
    if override:
        return Path(override).resolve()
    if os.environ.get("COVERDESK_MISANS_TTF"):
        return None
    for candidate in BOLD_CANDIDATES:
        if candidate.is_file():
            return candidate.resolve()
    return None


def pack_mtf2(source: bytes) -> bytes:
    if not source.startswith(b"\x00\x01\x00\x00") or not BLOCK_SIZE <= len(source) <= 16 * 1024 * 1024:
        raise ValueError("需要有效的 TrueType 轮廓字体数据")
    chunks = [zlib.compress(source[i:i + BLOCK_SIZE], 9) for i in range(0, len(source), BLOCK_SIZE)]
    if any(len(chunk) > BLOCK_SIZE + 128 for chunk in chunks):
        raise ValueError("MiSans compressed block exceeds firmware limit")
    offsets = [8 + 4 * (len(chunks) + 1)]
    for chunk in chunks:
        offsets.append(offsets[-1] + len(chunk))
    if b"".join(zlib.decompress(chunk) for chunk in chunks) != source:
        raise ValueError("MiSans 资源未通过无损校验")
    return struct.pack(f"<4sI{len(offsets)}I", b"MTF2", len(source), *offsets) + b"".join(chunks)


def collect_bold_codepoints() -> set[int]:
    # Only display numbers use the built-in Bold face.
    return set(range(0x20, 0x7F)) | {ord(c) for c in "−—…℃℉‰￥"}


def subset_ttf_keep_gids(raw: bytes, codepoints: set[int]) -> bytes:
    """Prune unused glyf outlines in pure stdlib while preserving original glyph IDs and GPOS kerning."""
    if not raw.startswith(b"\x00\x01\x00\x00"):
        raise ValueError("需要原版 MiSans-Bold TrueType 字体")
    num_tables = struct.unpack_from(">H", raw, 4)[0]
    tables = {}
    for i in range(num_tables):
        tag, _, off, length = struct.unpack_from(">4sIII", raw, 12 + i * 16)
        tables[tag.decode("latin1")] = raw[off:off + length]

    num_glyphs = struct.unpack_from(">H", tables["maxp"], 4)[0]
    idx_to_loc_fmt = struct.unpack_from(">h", tables["head"], 50)[0]
    loca_raw = tables["loca"]
    if idx_to_loc_fmt == 0:
        locs = [x * 2 for x in struct.unpack_from(f">{num_glyphs + 1}H", loca_raw, 0)]
    else:
        locs = list(struct.unpack_from(f">{num_glyphs + 1}I", loca_raw, 0))

    cmap = tables["cmap"]
    n_sub = struct.unpack_from(">H", cmap, 2)[0]
    cp_to_gid = {}
    f4_off = f12_off = None
    for i in range(n_sub):
        pid, eid, sub_off = struct.unpack_from(">HHI", cmap, 4 + i * 8)
        fmt = struct.unpack_from(">H", cmap, sub_off)[0]
        if fmt == 12 and pid in (0, 3):
            f12_off = sub_off
        elif fmt == 4 and pid in (0, 3) and f4_off is None:
            f4_off = sub_off
    if f12_off is not None:
        n_groups = struct.unpack_from(">I", cmap, f12_off + 12)[0]
        for i in range(n_groups):
            sc, ec, sg = struct.unpack_from(">III", cmap, f12_off + 16 + i * 12)
            for c in range(sc, ec + 1):
                if c in codepoints and c < 0xFFFF:
                    cp_to_gid[c] = sg + (c - sc)
    elif f4_off is not None:
        seg_cnt = struct.unpack_from(">H", cmap, f4_off + 6)[0] // 2
        end_c = struct.unpack_from(f">{seg_cnt}H", cmap, f4_off + 14)
        start_c = struct.unpack_from(f">{seg_cnt}H", cmap, f4_off + 16 + 2 * seg_cnt)
        id_delta = struct.unpack_from(f">{seg_cnt}h", cmap, f4_off + 16 + 4 * seg_cnt)
        id_roff_pos = f4_off + 16 + 6 * seg_cnt
        id_roff = struct.unpack_from(f">{seg_cnt}H", cmap, id_roff_pos)
        for i in range(seg_cnt):
            for c in range(start_c[i], end_c[i] + 1):
                if c not in codepoints or c == 0xFFFF:
                    continue
                if id_roff[i] == 0:
                    gid = (c + id_delta[i]) & 0xFFFF
                else:
                    p = id_roff_pos + 2 * i + id_roff[i] + 2 * (c - start_c[i])
                    g = struct.unpack_from(">H", cmap, p)[0]
                    gid = ((g + id_delta[i]) & 0xFFFF) if g else 0
                if gid:
                    cp_to_gid[c] = gid

    wanted = {0} | set(cp_to_gid.values())
    glyf = tables["glyf"]
    queue = list(wanted)
    while queue:
        g = queue.pop()
        s, e = locs[g], locs[g + 1]
        if e <= s:
            continue
        if struct.unpack_from(">h", glyf, s)[0] < 0:
            pos = s + 10
            while True:
                flags, comp_gid = struct.unpack_from(">HH", glyf, pos)
                pos += 4
                if comp_gid not in wanted:
                    wanted.add(comp_gid)
                    queue.append(comp_gid)
                pos += 4 if (flags & 0x0001) else 2
                if flags & 0x0008:
                    pos += 2
                elif flags & 0x0040:
                    pos += 4
                elif flags & 0x0080:
                    pos += 8
                if not (flags & 0x0020):
                    break

    new_glyf = bytearray()
    new_locs = [0]
    for g in range(num_glyphs):
        if g in wanted and locs[g + 1] > locs[g]:
            new_glyf.extend(glyf[locs[g]:locs[g + 1]])
            if len(new_glyf) & 3:
                new_glyf.extend(b"\x00" * (4 - (len(new_glyf) & 3)))
        new_locs.append(len(new_glyf))

    head = bytearray(tables["head"])
    struct.pack_into(">h", head, 50, 1)
    struct.pack_into(">I", head, 8, 0)
    new_loca = struct.pack(f">{len(new_locs)}I", *new_locs)

    items = sorted((c, g) for c, g in cp_to_gid.items() if 0 < c < 0xFFFF and g > 0)
    segs = []
    for c, g in items:
        if segs and c == segs[-1][1] + 1 and (g - c) == segs[-1][2]:
            segs[-1][1] = c
        else:
            segs.append([c, c, g - c])
    segs.append([0xFFFF, 0xFFFF, 1])
    scnt = len(segs)
    sr = 2 * (1 << (scnt.bit_length() - 1))
    es = scnt.bit_length() - 1
    rs = 2 * scnt - sr
    f4 = bytearray()
    f4 += struct.pack(">HHHH", 4, 16 + 8 * scnt, 0, scnt * 2)
    f4 += struct.pack(">HHH", sr, es, rs)
    f4 += struct.pack(f">{scnt}H", *(s[1] for s in segs))
    f4 += struct.pack(">H", 0)
    f4 += struct.pack(f">{scnt}H", *(s[0] for s in segs))
    f4 += struct.pack(f">{scnt}h", *(((s[2] + 0x8000) % 0x10000 - 0x8000) for s in segs))
    f4 += struct.pack(f">{scnt}H", *([0] * scnt))
    new_cmap = struct.pack(">HH", 0, 1) + struct.pack(">HHI", 3, 1, 12) + bytes(f4)

    keep_tables = {
        "cmap": new_cmap,
        "glyf": bytes(new_glyf),
        "head": bytes(head),
        "hhea": tables["hhea"],
        "hmtx": tables["hmtx"],
        "loca": new_loca,
        "maxp": tables["maxp"],
    }
    if "GPOS" in tables:
        keep_tables["GPOS"] = tables["GPOS"]
    if "kern" in tables:
        keep_tables["kern"] = tables["kern"]

    tags = sorted(keep_tables.keys())
    nt = len(tags)
    sr_t = 16 * (1 << (nt.bit_length() - 1))
    es_t = nt.bit_length() - 1
    rs_t = 16 * nt - sr_t
    out = bytearray(struct.pack(">IHHHH", 0x00010000, nt, sr_t, es_t, rs_t))
    dir_pos = 12
    out += b"\x00" * (16 * nt)
    for t in tags:
        data = keep_tables[t]
        pad = (4 - (len(data) & 3)) & 3
        padded = data + b"\x00" * pad
        csum = sum(struct.unpack(f">{len(padded) // 4}I", padded)) & 0xFFFFFFFF
        off = len(out)
        if t == "head":
            head_off = off
        out += padded
        struct.pack_into(">4sIII", out, dir_pos, t.encode("latin1"), csum, off, len(data))
        dir_pos += 16
    checksum = sum(word for (word,) in struct.iter_unpack(">I", out))
    struct.pack_into(">I", out, head_off + 8, (0xB1B0AFBA - checksum) & 0xFFFFFFFF)
    return bytes(out)


def pack_font(output):
    path = resolve_font_path()
    if not path.is_file():
        raise FileNotFoundError(
            f"未找到 MiSans-Medium.ttf，请放入 {FONT_CANDIDATES[0]} 或设置 COVERDESK_MISANS_TTF: {path}"
        )
    source = path.read_bytes()
    if not source.startswith(b"\x00\x01\x00\x00") or not BLOCK_SIZE <= len(source) <= 16 * 1024 * 1024:
        raise ValueError(f"需要原版 MiSans-Medium TrueType 字体: {path}")
    font = pack_mtf2(source)
    iso = runpy.run_path(str(INSTALLER.with_name("pack_disk.py")))
    base = iso["read_files"](INSTALLER.read_bytes())
    names = ("AUTORUN.INF", "CoverDesk.exe", "LUMING.ICO", "NewsFont.txt", "ReadMe.txt")
    names_by_key = {name.upper(): name for name in names}
    files = {names_by_key.get(key, key): value for key, value in base.items()}
    files["Assets/MiSans.bin"] = font
    files["Assets/MiSans.pdf"] = AGREEMENT.read_bytes()
    # The embedded USB CD-ROM does not need the trailing padding for optical media.
    image = iso["make_disc"](files, pad=False)
    start, length = iso["file_extents"](image)[FONT_ASSET]

    output.mkdir(parents=True, exist_ok=True)
    (output / "udisk.img").write_bytes(image)
    (output / "misans.idx").write_bytes(struct.pack("<II", start, length))
    (output / "misans.sha").write_bytes(sha256(source).digest())

    bold_path = resolve_bold_font_path()
    if os.environ.get("COVERDESK_MISANS_BOLD_TTF") and not bold_path.is_file():
        raise FileNotFoundError(f"未找到指定的 MiSans-Bold.ttf: {bold_path}")
    if bold_path and bold_path.is_file():
        bold_subset = subset_ttf_keep_gids(bold_path.read_bytes(), collect_bold_codepoints())
        if len(bold_subset) > 4 * 1024 * 1024:
            raise ValueError("MiSans Bold subset exceeds firmware limit")
        (output / BOLD_OUTPUT).write_bytes(pack_mtf2(bold_subset))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    pack_font(parser.parse_args().output)
