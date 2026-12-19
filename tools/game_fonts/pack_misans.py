"""读取 MiSans Medium，生成保留字形编号的恢复字体。"""
import os
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[2]
def _font_candidates(weight: str) -> tuple[Path, ...]:
    env_dir = os.environ.get("COVERDESK_FONT_DIR")
    names = (f"MiSans-{weight}.ttf", f"小米MiSans-{weight}.ttf")
    dirs = [ROOT / "firmware/codex_pet/shared_fonts"]
    if env_dir:
        dirs.insert(0, Path(env_dir))
    local_app = os.environ.get("LOCALAPPDATA")
    if local_app:
        dirs.append(Path(local_app) / "Microsoft/Windows/Fonts")
    windir = os.environ.get("WINDIR", r"C:\Windows")
    dirs.append(Path(windir) / "Fonts")
    return tuple(d / name for d in dirs for name in names)


FONT_CANDIDATES = _font_candidates("Medium")


def resolve_font_path():
    override = os.environ.get("COVERDESK_MISANS_TTF")
    if override:
        return Path(override).resolve()
    for candidate in FONT_CANDIDATES:
        if candidate.is_file():
            return candidate.resolve()
    raise FileNotFoundError("请设置 COVERDESK_MISANS_TTF 指向 MiSans Medium 原版 TTF 文件")


def subset_ttf_keep_gids(raw: bytes, codepoints: set[int]) -> bytes:
    """Prune unused glyf outlines in pure stdlib while preserving original glyph IDs and GPOS kerning."""
    if not raw.startswith(b"\x00\x01\x00\x00"):
        raise ValueError("需要原版 MiSans TrueType 字体")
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
