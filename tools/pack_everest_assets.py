"""Generate 3D Mount Everest massif terrain (height + normals + snow/rock/AO),
volumetric sea-of-clouds map, and Xiaomi MiSans anti-aliased font atlas for
the Cyber Everest (赛博珠峰) AC7922AF firmware and PC preview.

Outputs into firmware/codex_pet/everest/assets/:
  - everest_terrain.inc  (zlib-compressed 512x256 terrain planes)
  - everest_clouds.inc   (256x128 tileable billowing cloud density + top-light)
  - everest_fonts.inc    (4-bit AA MiSans Medium + Bold glyph atlases)
"""
from __future__ import annotations

import math
import os
import struct
import zlib
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT_DIR = ROOT / "firmware" / "codex_pet" / "everest" / "assets"

TERRAIN_W = 512
TERRAIN_H = 256

CLOUD_W = 256
CLOUD_H = 128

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


MEDIUM_CANDIDATES = _font_candidates("Medium")
BOLD_CANDIDATES = _font_candidates("Bold")

UI_ZH_CHARS = (
    "珠穆朗玛峰赛博世界最高峰海拔气温气压风速云量"
    "北京时间峰顶估算待联网已联网离线刷新中同步失败"
    "日照金山实时天光破晓微光极夜星空蓝调时刻"
    "自动裸眼视差定格拖动旋转轻点显隐数据长按设置"
    "光影氛围模式亮度已开启关闭无线网络状态重置视角"
    "气象显示隐藏巡航手动重置刷新"
    "—·°℃±，。：、（）"
)


def resolve_font(env_name: str, candidates: tuple[Path, ...]) -> Path:
    override = os.environ.get(env_name)
    if override and Path(override).is_file():
        return Path(override)
    for c in candidates:
        if c.is_file():
            return c
    raise FileNotFoundError(f"MiSans font not found for {env_name}: {candidates}")


# --------------------------------------------------------------------------- #
# Deterministic periodic value/gradient noise for geology and clouds          #
# --------------------------------------------------------------------------- #

def _fade(t: np.ndarray) -> np.ndarray:
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def value_noise_2d(xx: np.ndarray, yy: np.ndarray, freq_x: int, freq_y: int, seed: int) -> np.ndarray:
    """Smooth tileable 2D value noise in [0, 1]."""
    rng = np.random.default_rng(seed)
    grid = rng.random((freq_y, freq_x), dtype=np.float32)

    gx = xx * freq_x
    gy = yy * freq_y
    ix = np.floor(gx).astype(np.int32)
    iy = np.floor(gy).astype(np.int32)
    fx = _fade(gx - ix)
    fy = _fade(gy - iy)

    x0 = ix % freq_x
    x1 = (x0 + 1) % freq_x
    y0 = iy % freq_y
    y1 = (y0 + 1) % freq_y

    v00 = grid[y0, x0]
    v10 = grid[y0, x1]
    v01 = grid[y1, x0]
    v11 = grid[y1, x1]

    nx0 = v00 + (v10 - v00) * fx
    nx1 = v01 + (v11 - v01) * fx
    return nx0 + (nx1 - nx0) * fy


def ridged_fbm(xx: np.ndarray, yy: np.ndarray, base_fx: int, base_fy: int,
               octaves: int, seed: int, gain: float = 0.52, sharp: float = 1.65) -> np.ndarray:
    """Sharp Himalayan ridged multifractal noise in [0, 1]."""
    acc = np.zeros_like(xx, dtype=np.float32)
    weight = np.ones_like(xx, dtype=np.float32)
    amp = 1.0
    amp_sum = 0.0
    fx, fy = base_fx, base_fy

    for o in range(octaves):
        # Slight domain twist per octave avoids axis-aligned ridges
        ang = 0.37 * o
        ca, sa = math.cos(ang), math.sin(ang)
        rx = xx * ca - yy * sa
        ry = xx * sa + yy * ca
        n = value_noise_2d(rx, ry, fx, fy, seed + o * 97)
        r = 1.0 - np.abs(2.0 * n - 1.0)
        r = np.power(np.clip(r, 0.0, 1.0), sharp)
        r *= weight
        weight = np.clip(r * 1.45, 0.18, 1.0)
        acc += r * amp
        amp_sum += amp
        amp *= gain
        fx = min(fx * 2, 256)
        fy = min(fy * 2, 256)

    return np.clip(acc / max(amp_sum, 1e-6), 0.0, 1.0)


def fbm(xx: np.ndarray, yy: np.ndarray, base_fx: int, base_fy: int,
        octaves: int, seed: int, gain: float = 0.5) -> np.ndarray:
    acc = np.zeros_like(xx, dtype=np.float32)
    amp = 1.0
    amp_sum = 0.0
    fx, fy = base_fx, base_fy
    for o in range(octaves):
        acc += value_noise_2d(xx, yy, fx, fy, seed + o * 131) * amp
        amp_sum += amp
        amp *= gain
        fx = min(fx * 2, 256)
        fy = min(fy * 2, 256)
    return acc / max(amp_sum, 1e-6)


# --------------------------------------------------------------------------- #
# Everest Massif 3D Geological Heightfield Builder                            #
# --------------------------------------------------------------------------- #

def _ridge_spine(x: np.ndarray, y: np.ndarray, x0: float, y0: float,
                 x1: float, y1: float, h0: float, h1: float,
                 w0: float, w1: float, power: float = 1.25) -> np.ndarray:
    """Create a sharp geological arête (ridge) running from (x0,y0) to (x1,y1)."""
    dx = x1 - x0
    dy = y1 - y0
    len2 = dx * dx + dy * dy + 1e-8
    t = np.clip(((x - x0) * dx + (y - y0) * dy) / len2, 0.0, 1.0)
    px = x0 + t * dx
    py = y0 + t * dy
    dist = np.sqrt((x - px) ** 2 + (y - py) ** 2)
    w = w0 + (w1 - w0) * t
    h = h0 + (h1 - h0) * t
    # Sharp crested ridge profile: exponential-cone blend
    profile = np.maximum(0.0, 1.0 - (dist / w) ** power)
    return h * (profile ** 1.35)


def _pyramidal_peak(x: np.ndarray, y: np.ndarray, cx: float, cy: float,
                    height: float, rx: float, ry: float,
                    angles_deg: tuple[float, ...], sharpness: float = 0.24) -> np.ndarray:
    """Create a dramatic faceted pyramidal summit with radial arêtes."""
    dx = (x - cx) / rx
    dy = (y - cy) / ry
    r = np.sqrt(dx * dx + dy * dy)
    theta = np.arctan2(dy, dx)

    # Boost height along primary arête directions to form iconic Everest pyramidal faces
    arete = np.zeros_like(r)
    for deg in angles_deg:
        a = math.radians(deg)
        d = np.abs(np.arctan2(np.sin(theta - a), np.cos(theta - a)))
        arete = np.maximum(arete, np.exp(-((d / 0.42) ** 2)))

    eff_r = r / (1.0 + sharpness * arete)
    # Steep concave Himalayan glacial-eroded slope
    falloff = np.maximum(0.0, 1.0 - eff_r)
    return height * (falloff ** 1.48)


def build_everest_terrain():
    """Synthesize a high-detail 512x256 Mount Everest massif heightfield & material maps.

    Coordinate convention:
      u in [-1.5, +1.5] (west to east panorama across wide 6.2" screen)
      v in [0.0, 1.0]   (v=0 near foreground viewer side, v=1 far northern backdrop)
    """
    u_lin = np.linspace(-1.5, 1.5, TERRAIN_W, dtype=np.float32)
    v_lin = np.linspace(0.0, 1.0, TERRAIN_H, dtype=np.float32)
    u, v = np.meshgrid(u_lin, v_lin)

    # Normalized [0, 1] noise coords
    nu = (u + 1.5) / 3.0
    nv = v

    # Subtle domain warp so ridges bend organically like real tectonics
    warp_u = (fbm(nu, nv, 4, 3, 3, seed=101) - 0.5) * 0.14
    warp_v = (fbm(nu, nv, 4, 3, 3, seed=202) - 0.5) * 0.08
    uw = u + warp_u
    vw = v + warp_v

    # 1. Hero Mount Everest (8,848.86 m): bold, commanding pyramidal crown centered in the box
    everest = _pyramidal_peak(
        uw, vw,
        cx=0.00, cy=0.58, height=1.06,
        rx=0.78, ry=0.52,
        angles_deg=(-150.0, -30.0, -92.0, 52.0, 138.0),
        sharpness=0.25,
    )

    # Everest's iconic arêtes (broader monumental shoulders like real Everest North/SW face):
    r_west = _ridge_spine(uw, vw, 0.00, 0.58, -0.72, 0.45, 0.98, 0.48, 0.30, 0.34, 1.18)
    r_ne = _ridge_spine(uw, vw, 0.00, 0.58, 0.68, 0.54, 0.96, 0.48, 0.28, 0.32, 1.18)
    r_front = _ridge_spine(uw, vw, 0.00, 0.58, -0.04, 0.24, 0.92, 0.26, 0.24, 0.30, 1.15)
    r_sw = _ridge_spine(uw, vw, -0.14, 0.54, -0.40, 0.26, 0.72, 0.24, 0.20, 0.25, 1.15)

    # 2. Panoramic Flanking Himalayan Peaks (slightly lower so central Everest dominates unmistakably)
    west_shoulder = _pyramidal_peak(
        uw, vw, cx=-0.86, cy=0.56, height=0.56,
        rx=0.48, ry=0.38, angles_deg=(-155.0, -40.0, 35.0), sharpness=0.22
    )
    pumori = _pyramidal_peak(
        uw, vw, cx=-1.26, cy=0.66, height=0.48,
        rx=0.44, ry=0.36, angles_deg=(-135.0, -50.0, 45.0), sharpness=0.20
    )
    lhotse = _pyramidal_peak(
        uw, vw, cx=0.84, cy=0.60, height=0.62,
        rx=0.48, ry=0.40, angles_deg=(-142.0, -25.0, -85.0, 60.0), sharpness=0.24
    )
    nuptse_wall = _ridge_spine(uw, vw, 0.58, 0.46, 1.26, 0.54, 0.48, 0.40, 0.24, 0.28, 1.18)
    far_east = _pyramidal_peak(
        uw, vw, cx=1.26, cy=0.68, height=0.46,
        rx=0.42, ry=0.34, angles_deg=(-145.0, -35.0, 50.0), sharpness=0.20
    )

    bg_ridge_l = _ridge_spine(uw, vw, -1.45, 0.87, -0.35, 0.85, 0.38, 0.44, 0.24, 0.22, 1.2)
    bg_ridge_r = _ridge_spine(uw, vw, 0.35, 0.86, 1.45, 0.85, 0.44, 0.38, 0.22, 0.24, 1.2)
    fg_left = _ridge_spine(uw, vw, -1.30, 0.22, -0.58, 0.26, 0.22, 0.26, 0.24, 0.26, 1.25)
    fg_right = _ridge_spine(uw, vw, 0.56, 0.24, 1.32, 0.20, 0.24, 0.20, 0.24, 0.26, 1.25)

    # Smooth-max combination preserves crisp ridges without muddy averaging
    def smax(a: np.ndarray, b: np.ndarray, k: float = 0.055) -> np.ndarray:
        h = np.clip(0.5 + 0.5 * (b - a) / k, 0.0, 1.0)
        return a * (1.0 - h) + b * h + k * h * (1.0 - h)

    h = everest
    for feat in (r_west, r_ne, r_front, r_sw, west_shoulder, pumori, lhotse,
                 nuptse_wall, far_east, bg_ridge_l, bg_ridge_r, fg_left, fg_right):
        h = smax(h, feat, k=0.045)

    # 3. Multi-scale Alpine Ridged Erosion & Gullies (Couloirs)
    r_macro = ridged_fbm(nu, nv, 7, 5, octaves=5, seed=31415, gain=0.52, sharp=1.70)
    r_mid = ridged_fbm(nu * 1.15, nv * 1.15, 18, 12, octaves=4, seed=27182, gain=0.50, sharp=1.55)
    r_fine = fbm(nu, nv, 48, 32, octaves=3, seed=16180, gain=0.55)

    # Carve radial gullies radiating downward from the Everest summit
    ang_ev = np.arctan2(v - 0.58, u - 0.00)
    dist_ev = np.sqrt((u - 0.00) ** 2 + ((v - 0.58) * 1.35) ** 2)
    gullies = (0.5 + 0.5 * np.sin(ang_ev * 17.0 + r_macro * 4.2)) * np.exp(-((dist_ev - 0.26) / 0.26) ** 2)

    # Modulate amplitude by elevation so valleys stay low and cliffs become razor-craggy
    relief_mask = np.clip(h * 1.35, 0.0, 1.0)
    h = h + relief_mask * (
        (r_macro - 0.36) * 0.22 +
        (r_mid - 0.42) * 0.085 +
        (r_fine - 0.50) * 0.025 -
        gullies * 0.045
    )

    # Keep a broad majestic pyramidal summit cap right at Everest peak (0, 0.58)
    spire = 0.065 * np.exp(-(((u - 0.00) / 0.14) ** 2 + ((v - 0.58) / 0.10) ** 2))
    h = h + spire

    # Taper cleanly to 0 at near foreground edge (v -> 0) and far edge (v -> 1)
    edge_v = np.clip(v / 0.10, 0.0, 1.0) * np.clip((1.0 - v) / 0.08, 0.0, 1.0)
    h = np.clip(h * (0.18 + 0.82 * edge_v), 0.0, None)
    h = h / max(float(h.max()), 1e-6)

    # Subtle elevation curve: broad dramatic base, towering steep upper pyramid
    h = np.power(np.clip(h, 0.0, 1.0), 0.94)

    # 4. Compute Surface Normals (central differences with physical aspect scaling)
    # World span: X = 3.0 units, Y(depth) = 1.0*1.45 units, Z(height) = 0.68 units
    dx_step = 3.0 / TERRAIN_W
    dy_step = 1.45 / TERRAIN_H
    z_scale = 0.72

    dz_du = np.zeros_like(h)
    dz_dv = np.zeros_like(h)
    dz_du[:, 1:-1] = (h[:, 2:] - h[:, :-2]) * (z_scale / (2.0 * dx_step))
    dz_du[:, 0] = (h[:, 1] - h[:, 0]) * (z_scale / dx_step)
    dz_du[:, -1] = (h[:, -1] - h[:, -2]) * (z_scale / dx_step)

    dz_dv[1:-1, :] = (h[2:, :] - h[:-2, :]) * (z_scale / (2.0 * dy_step))
    dz_dv[0, :] = (h[1, :] - h[0, :]) * (z_scale / dy_step)
    dz_dv[-1, :] = (h[-1, :] - h[-2, :]) * (z_scale / dy_step)

    nx = -dz_du
    ny = -dz_dv
    nz = np.ones_like(h)
    nlen = np.sqrt(nx * nx + ny * ny + nz * nz) + 1e-8
    nx /= nlen
    ny /= nlen
    nz /= nlen

    # 5. Realistic Snow vs. Dark Granite Cliff Mask (captures final_step_49.png speckled rock-snow look!)
    # Steep faces shed snow -> exposed dark Himalayan granite; ridges, ledges & high snowfields hold snow
    slope = 1.0 - nz  # 0 = flat, ~0.6 = very steep cliff
    micro_rock = ridged_fbm(nu * 1.4, nv * 1.4, 36, 24, octaves=4, seed=7777, gain=0.58, sharp=1.4)
    speckle = fbm(nu, nv, 96, 64, octaves=3, seed=9999, gain=0.62)

    # Famous Everest "Yellow Band" / dark metamorphic cliff strata around 75%..86% elevation
    strata = np.sin(h * 34.0 + r_macro * 3.5) * 0.5 + 0.5
    yellow_band = np.exp(-(((h - 0.76) / 0.08) ** 2)) * 0.22

    # High-contrast crisp snow/rock boundary (bright ice-white snow patches vs dark charcoal granite!)
    snow_raw = (
        0.84
        - slope * 1.38
        + h * 0.28
        + (micro_rock - 0.46) * 0.62
        + (speckle - 0.48) * 0.52
        - strata * 0.18
        - yellow_band
    )
    snow = np.clip((snow_raw - 0.28) * 3.1, 0.0, 1.0)
    # Broad golden-ready summit snow crown
    snow = np.clip(snow + np.clip((h - 0.72) * 2.0, 0.0, 0.58) * (0.35 + 0.65 * speckle), 0.0, 1.0)

    # 6. Multi-scale Ambient Occlusion & Self-Shadowing (couloirs dark, exposed ridges bright)
    # Estimate local convexity via box-blurred elevation difference
    def blur2d(arr: np.ndarray, radius: int) -> np.ndarray:
        pad = np.pad(arr, ((radius, radius), (radius, radius)), mode="edge")
        # Separable box blur
        cs_x = np.cumsum(pad, axis=1)
        bx = (cs_x[:, 2 * radius:] - cs_x[:, :-2 * radius]) / (2 * radius)
        cs_y = np.cumsum(bx, axis=0)
        by = (cs_y[2 * radius:, :] - cs_y[:-2 * radius, :]) / (2 * radius)
        return by[: arr.shape[0], : arr.shape[1]]

    avg_s = blur2d(h, 4)
    avg_l = blur2d(h, 14)
    cavity = np.clip((h - avg_s) * 4.5 + (h - avg_l) * 2.2, -0.5, 0.5)
    ao = np.clip(0.58 + cavity * 0.72 + (r_fine - 0.5) * 0.16, 0.15, 1.0)

    # Pack into compact uint8/uint16 planes for lossless zlib compression
    h_u16 = np.clip(np.rint(h * 65535.0), 0, 65535).astype(np.uint16)
    nx_i8 = np.clip(np.rint(nx * 127.0), -127, 127).astype(np.int8)
    ny_i8 = np.clip(np.rint(ny * 127.0), -127, 127).astype(np.int8)
    snow_u8 = np.clip(np.rint(snow * 255.0), 0, 255).astype(np.uint8)
    ao_u8 = np.clip(np.rint(ao * 255.0), 0, 255).astype(np.uint8)

    # Horizontal delta-encode height high/low bytes separately for huge zlib compression win
    h_hi = (h_u16 >> 8).astype(np.uint8)
    h_lo = (h_u16 & 0xFF).astype(np.uint8)

    def delta_row(plane: np.ndarray) -> bytes:
        out = np.empty_like(plane)
        out[:, 0] = plane[:, 0]
        out[:, 1:] = (plane[:, 1:].astype(np.int16) - plane[:, :-1].astype(np.int16)) & 0xFF
        return out.tobytes()

    raw_payload = (
        delta_row(h_hi)
        + delta_row(h_lo)
        + delta_row(nx_i8.view(np.uint8))
        + delta_row(ny_i8.view(np.uint8))
        + snow_u8.tobytes()
        + ao_u8.tobytes()
    )
    comp = zlib.compress(raw_payload, level=9)
    print(f"[Everest Terrain] {TERRAIN_W}x{TERRAIN_H}: raw={len(raw_payload)} B, zlib={len(comp)} B "
          f"({len(comp)/1024:.1f} KiB)")

    lines = [
        "/* Auto-generated by tools/pack_everest_assets.py. Do not edit manually. */",
        "#ifndef EVEREST_TERRAIN_INC",
        "#define EVEREST_TERRAIN_INC",
        "#include <stdint.h>",
        "",
        f"#define EVEREST_TERRAIN_W {TERRAIN_W}",
        f"#define EVEREST_TERRAIN_H {TERRAIN_H}",
        f"#define EVEREST_TERRAIN_RAW_LEN {len(raw_payload)}u",
        f"#define EVEREST_TERRAIN_ZLIB_LEN {len(comp)}u",
        "",
        f"static const uint8_t everest_terrain_zlib[{len(comp)}] = {{",
    ]
    for i in range(0, len(comp), 16):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in comp[i:i + 16]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("#endif /* EVEREST_TERRAIN_INC */")
    (OUT_DIR / "everest_terrain.inc").write_text("\n".join(lines) + "\n", encoding="utf-8")


# --------------------------------------------------------------------------- #
# Tileable Volumetric Sea-of-Clouds Map (256x128)                             #
# --------------------------------------------------------------------------- #

def build_cloud_map():
    u = np.linspace(0.0, 1.0, CLOUD_W, endpoint=False, dtype=np.float32)
    v = np.linspace(0.0, 1.0, CLOUD_H, endpoint=False, dtype=np.float32)
    uu, vv = np.meshgrid(u, v)

    # Billowing cumulus cloud density using multi-octave domain-warped fBm
    wu = (fbm(uu, vv, 4, 3, 3, seed=4001) - 0.5) * 0.16
    wv = (fbm(uu, vv, 4, 3, 3, seed=4002) - 0.5) * 0.12
    base = fbm(uu + wu, vv + wv, 4, 3, 5, seed=4010, gain=0.56)
    puffs = fbm(uu * 2.0 - wu, vv * 2.0 + wv, 7, 5, 4, seed=4020, gain=0.54)

    density = np.clip((base * 0.66 + puffs * 0.34 - 0.16) * 2.15, 0.0, 1.0)
    density = np.power(density, 0.92)

    # Compute upward/sunward top-lighting factor (warm sunlit crests, cool shadowed troughs)
    shift_v = np.roll(density, 2, axis=0)
    shift_u = np.roll(density, 2, axis=1)
    top_lit = np.clip(0.55 + (density - shift_v) * 2.2 + (density - shift_u) * 1.4, 0.0, 1.0)

    dens_u8 = np.clip(np.rint(density * 255.0), 0, 255).astype(np.uint8)
    lit_u8 = np.clip(np.rint(top_lit * 255.0), 0, 255).astype(np.uint8)

    # Interleave [density, top_lit] -> 256*128*2 = 64 KB
    interleaved = np.stack([dens_u8, lit_u8], axis=-1).tobytes()
    print(f"[Everest Clouds] {CLOUD_W}x{CLOUD_H}: {len(interleaved)} B ({len(interleaved)/1024:.1f} KiB)")

    lines = [
        "/* Auto-generated by tools/pack_everest_assets.py. Do not edit manually. */",
        "#ifndef EVEREST_CLOUDS_INC",
        "#define EVEREST_CLOUDS_INC",
        "#include <stdint.h>",
        "",
        f"#define EVEREST_CLOUD_W {CLOUD_W}",
        f"#define EVEREST_CLOUD_H {CLOUD_H}",
        "",
        f"static const uint8_t everest_cloud_map[{len(interleaved)}] = {{",
    ]
    for i in range(0, len(interleaved), 16):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in interleaved[i:i + 16]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("#endif /* EVEREST_CLOUDS_INC */")
    (OUT_DIR / "everest_clouds.inc").write_text("\n".join(lines) + "\n", encoding="utf-8")


# --------------------------------------------------------------------------- #
# Xiaomi MiSans 4-bit Anti-Aliased Font Atlas                                 #
# --------------------------------------------------------------------------- #

def rasterize_font(ttf_path: Path, size: int, codepoints: list[int]):
    font = ImageFont.truetype(str(ttf_path), size=size)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent
    glyphs = []
    bitmap_bytes = bytearray()

    for cp in sorted(set(codepoints)):
        ch = chr(cp)
        bbox = font.getbbox(ch, anchor="ls")
        adv = int(round(font.getlength(ch)))
        if bbox is None or bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
            glyphs.append((cp, adv, 0, 0, 0, 0, 0))
            continue
        x0, y0, x1, y1 = bbox
        gw = x1 - x0
        gh = y1 - y0
        img = Image.new("L", (gw, gh), 0)
        draw = ImageDraw.Draw(img)
        draw.text((-x0, -y0), ch, fill=255, font=font, anchor="ls")
        arr = np.asarray(img, dtype=np.uint8)
        offset = len(bitmap_bytes)
        flat = ((arr.astype(np.uint16).reshape(-1) + 8) // 17).astype(np.uint8)
        if len(flat) & 1:
            flat = np.append(flat, np.uint8(0))
        packed = ((flat[0::2] << 4) | flat[1::2]).astype(np.uint8)
        bitmap_bytes.extend(packed.tobytes())
        glyphs.append((cp, adv, gw, gh, x0, y0, offset))

    return {
        "ascent": ascent,
        "descent": descent,
        "line_height": line_height,
        "glyphs": glyphs,
        "bitmap": bytes(bitmap_bytes),
    }


def build_fonts():
    med = resolve_font("COVERDESK_MISANS_TTF", MEDIUM_CANDIDATES)
    bold = resolve_font("COVERDESK_MISANS_BOLD_TTF", BOLD_CANDIDATES)
    print(f"[Everest Fonts] Medium={med.name}, Bold={bold.name}")

    ascii_cps = list(range(0x20, 0x7F))
    # Auto-scan everest_engine.c so zero non-ASCII UI glyphs can ever be missed
    extra_chars = set(UI_ZH_CHARS)
    eng_path = ROOT / "firmware" / "codex_pet" / "everest" / "everest_engine.c"
    if eng_path.is_file():
        for ch in eng_path.read_text(encoding="utf-8", errors="ignore"):
            if ord(ch) >= 0x80 and not ch.isspace():
                extra_chars.add(ch)
    zh_cps = [ord(c) for c in sorted(extra_chars)]
    hero_cps = [ord(c) for c in "0123456789., mM-+"]
    metric_cps = [ord(c) for c in "0123456789.,-+°C hPa m/s%"]

    fonts = [
        ("title", rasterize_font(med, 22, ascii_cps + zh_cps)),
        ("hero", rasterize_font(bold, 44, hero_cps)),
        ("metric", rasterize_font(bold, 25, metric_cps)),
        ("sub", rasterize_font(med, 18, ascii_cps + zh_cps)),
    ]

    lines = [
        "/* Auto-generated by tools/pack_everest_assets.py from Xiaomi MiSans TTF. */",
        "#ifndef EVEREST_FONTS_INC",
        "#define EVEREST_FONTS_INC",
        "#include <stdint.h>",
        "",
        "typedef struct {",
        "    uint32_t cp;",
        "    int16_t adv;",
        "    uint8_t w;",
        "    uint8_t h;",
        "    int8_t ox;",
        "    int8_t oy;",
        "    uint32_t offset;",
        "} ev_glyph_t;",
        "",
        "typedef struct {",
        "    int16_t ascent;",
        "    int16_t descent;",
        "    int16_t line_height;",
        "    uint16_t count;",
        "    const ev_glyph_t *glyphs;",
        "    const uint8_t *bitmap;",
        "} ev_font_t;",
        "",
    ]

    total_bytes = 0
    for name, f in fonts:
        bmp = f["bitmap"]
        total_bytes += len(bmp)
        lines.append(f"static const uint8_t ev_font_{name}_bmp[{len(bmp)}] = {{")
        for i in range(0, len(bmp), 16):
            lines.append("    " + ", ".join(f"0x{b:02X}" for b in bmp[i:i + 16]) + ",")
        lines.append("};")
        lines.append(f"static const ev_glyph_t ev_font_{name}_glyphs[{len(f['glyphs'])}] = {{")
        for cp, adv, gw, gh, ox, oy, off in f["glyphs"]:
            lines.append(f"    {{0x{cp:04X}u, {adv}, {gw}, {gh}, {ox}, {oy}, {off}u}},")
        lines.append("};")
        lines.append(f"static const ev_font_t ev_font_{name} = {{")
        lines.append(f"    {f['ascent']}, {f['descent']}, {f['line_height']}, "
                     f"{len(f['glyphs'])}u, ev_font_{name}_glyphs, ev_font_{name}_bmp")
        lines.append("};")
        lines.append("")

    lines.append("#endif /* EVEREST_FONTS_INC */")
    (OUT_DIR / "everest_fonts.inc").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"[Everest Fonts] Total 4-bit AA glyph bitmaps: {total_bytes} B ({total_bytes/1024:.1f} KiB)")


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    build_everest_terrain()
    build_cloud_map()
    build_fonts()
    print("[Everest Assets] Done.")


if __name__ == "__main__":
    main()
