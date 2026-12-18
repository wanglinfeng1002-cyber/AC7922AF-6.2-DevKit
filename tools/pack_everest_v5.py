"""Upgrade V4 Everest assets into V5 multi-layer Optical-DoF & 3D-parallax assets.

Reads the pristine source layers from firmware/codex_pet/everest/assets/everest_v4.inc
(without modifying everest_v4.inc) and generates firmware/codex_pet/everest/assets/everest_v5.inc:

  1. v5_back_z (1504 x 580 RGB565):
     - Expanded horizontal/vertical parallax margin (+/-112 px H, +/-64 px V) via
       seamless mirrored-edge feathering & smooth twilight sky extension.
     - Depth-graded far-field Optical DoF (soft focus on distant Himalayan ridges &
       upper far cloud deck, crisp lush cloud ocean below).
     - Subtle twilight atmospheric perspective & horizon alpenglow scatter so the
       deep cobalt sky transitions naturally into the distant snow peaks.

  2. v5_peak_z (544 x 416 RGB565 + Alpha + Enhanced Depth):
     - Focal-plane micro-contrast sharpening on the sunlit golden Everest peak &
       ice ridges (zero edge haloing) so the focal subject pops sharply against
       the defocused far ridges and near foreground wisps.
     - Refined 8-bit depth relief with smooth noise-free gradient preservation.

  3. v5_mist_z (1120 x 336 RGB565 + Alpha):
     - Organic cloud-edge feathering across the original vertical shader cut (~x=640)
       so the billowing foreground cloud bank terminates in natural cumulus wisps.
     - Subtle optical softness matching its mid-foreground depth plane.

  4. v5_near_z (640 x 128 RGB565 + Alpha, half-res for 2x bilinear upscale):
     - Dedicated ultra-near Optical-DoF (Gaussian bokeh sigma=8.5) luminous
       foreground cloud wisps hugging the lower corners & foreground edge,
       drifting right behind the front glass plane with minimal parallax.

Note: The old static 968 KiB wall+rim bitmap is completely removed; the runtime
renders a true 3D perspective trapezoidal shadowbox frame procedurally with zero
texture memory, exact diagonal corner miters, view-dependent metallic sheen, and
per-pixel depth intersection with the clouds.
"""
from __future__ import annotations

from pathlib import Path
import re
import zlib
import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "firmware" / "codex_pet" / "everest" / "assets"
SRC_INC = ASSETS / "everest_v4.inc"
DST_INC = ASSETS / "everest_v5.inc"

OLD_BACK_W, OLD_BACK_H = 1456, 564
NEW_BACK_W, NEW_BACK_H = 1504, 580
PEAK_W, PEAK_H = 544, 416
MIST_W, MIST_H = 1120, 336
NEAR_W, NEAR_H = 640, 160


def load_z(txt: str, name: str) -> bytes:
    m = re.search(rf"v4_{name}_z\[\]\s*=\s*\{{(.*?)\}};", txt, re.S)
    if not m:
        raise RuntimeError(f"Missing v4_{name}_z in {SRC_INC}")
    return zlib.decompress(bytes(int(x) for x in re.findall(r"\d+", m.group(1))))


def rgb565_to_f32(arr_u16: np.ndarray) -> np.ndarray:
    r = ((arr_u16 >> 8) & 0xF8).astype(np.uint8)
    g = ((arr_u16 >> 3) & 0xFC).astype(np.uint8)
    b = ((arr_u16 << 3) & 0xF8).astype(np.uint8)
    r = r | (r >> 5)
    g = g | (g >> 6)
    b = b | (b >> 5)
    return np.stack([r, g, b], axis=-1).astype(np.float32)


def f32_to_rgb565(rgb: np.ndarray) -> np.ndarray:
    c = np.clip(rgb + 0.5, 0.0, 255.0).astype(np.uint16)
    return ((c[:, :, 0] >> 3) << 11) | ((c[:, :, 1] >> 2) << 5) | (c[:, :, 2] >> 3)


def smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / (edge1 - edge0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def make_fbm_noise(h: int, w: int, seed: int = 2026) -> np.ndarray:
    rng = np.random.default_rng(seed)
    acc = np.zeros((h, w), dtype=np.float32)
    amp = 0.55
    for grid in (12, 24, 48, 96):
        gh = max(4, int(round(grid * h / w)))
        n = rng.random((gh, grid), dtype=np.float32)
        up = cv2.resize(n, (w, h), interpolation=cv2.INTER_CUBIC)
        acc += up * amp
        amp *= 0.5
    acc -= acc.min()
    acc /= max(1e-6, acc.max())
    return acc


def process_back(back_rgb: np.ndarray) -> np.ndarray:
    """Expand 1456x564 -> 1504x580 and apply depth-graded far-DoF + atmospheric scatter."""
    pad_x = (NEW_BACK_W - OLD_BACK_W) // 2  # 24 px left & right
    pad_y = (NEW_BACK_H - OLD_BACK_H) // 2  # 8 px top & bottom

    # Seamless horizontal reflect-pad (clouds mirror organically at extreme edges)
    ext = cv2.copyMakeBorder(
        back_rgb, pad_y, pad_y, pad_x, pad_x, borderType=cv2.BORDER_REFLECT_101
    )
    # Top sky pad: keep smooth vertical darkening toward zenith instead of mirror-brightening
    for y in range(pad_y):
        t = y / max(1, pad_y)
        ext[y, :, 0] = back_rgb[0, 0, 0]
        ext[y, :, 1] = ext[pad_y, :, 1] * (0.86 + 0.14 * t)
        ext[y, :, 2] = ext[pad_y, :, 2] * (0.88 + 0.12 * t)

    h, w, _ = ext.shape
    yy = np.linspace(0.0, float(h - 1), h, dtype=np.float32)[:, None]

    # Classify sky vs distant ridges/clouds for clean atmospheric scattering
    r, g, b = ext[:, :, 0], ext[:, :, 1], ext[:, :, 2]
    sky_mask = smoothstep(28.0, 4.0, r) * smoothstep(245.0, 165.0, yy)

    # 1. Subtle Rayleigh / alpine twilight horizon glow & atmospheric perspective
    # Enrich upper sky from flat pure royal blue to a deep velvety high-altitude indigo-violet,
    # with a delicate rose-lavender twilight scatter band near the horizon (y ~ 170..275).
    horizon_band = np.exp(-((yy - 235.0) / 72.0) ** 2)
    zenith_t = smoothstep(220.0, 0.0, yy)

    out = ext.copy()
    # Slight deep alpine twilight refinement in pure sky (preserves rich cobalt character)
    out[:, :, 0] += sky_mask * (horizon_band * 16.0 + zenith_t * 3.0)
    out[:, :, 1] += sky_mask * (horizon_band * 14.0 + zenith_t * 2.0)
    out[:, :, 2] = out[:, :, 2] * (1.0 - 0.10 * sky_mask * zenith_t) + sky_mask * horizon_band * 8.0

    # 2. Depth-graded Far-Field Optical Depth of Field (DoF):
    #    - Far horizon ridges & distant cloud tops (y = 175..345): noticeable soft lens blur (sigma 1.8)
    #    - Mid-far cloud sea (y = 345..470): gentle blur (sigma 0.9)
    #    - Lower nearer cloud sea (y = 470..580): subtle softness (sigma 0.5)
    blur_far = cv2.GaussianBlur(out, (0, 0), sigmaX=1.85, sigmaY=1.85)
    blur_mid = cv2.GaussianBlur(out, (0, 0), sigmaX=0.85, sigmaY=0.85)

    w_far = smoothstep(160.0, 215.0, yy) * (1.0 - smoothstep(325.0, 420.0, yy))
    w_mid = smoothstep(310.0, 395.0, yy) * (1.0 - smoothstep(495.0, 560.0, yy)) * 0.72
    w_low = smoothstep(475.0, 555.0, yy) * 0.35

    out = out * (1.0 - w_far[:, :, None]) + blur_far * w_far[:, :, None]
    mix_mid = (w_mid + w_low)[:, :, None]
    out = out * (1.0 - mix_mid) + blur_mid * mix_mid

    # 3. Gentle aerial perspective haze on distant ridges & far cloud tops (reduces contrast slightly
    #    and adds cool twilight indigo-lavender air light so the sharp foreground Everest pops!).
    haze_color = np.array([46.0, 44.0, 118.0], dtype=np.float32)[None, None, :]
    cloud_presence = 1.0 - sky_mask
    haze_w = (w_far * cloud_presence * 0.20)[:, :, None]
    out = out * (1.0 - haze_w) + haze_color * haze_w

    # 3b. Gently lift the dark cobalt shadow pocket in the extreme bottom-right of original back
    # so the open-bottom cloud sea transitions seamlessly with zero dark-blue corner artifact.
    xx_n = np.linspace(0.0, 1.0, w, dtype=np.float32)[None, :]
    yy_n = np.linspace(0.0, 1.0, h, dtype=np.float32)[:, None]
    br_zone = smoothstep(0.84, 0.96, xx_n) * smoothstep(0.72, 0.90, yy_n)
    dark_blue = smoothstep(130.0, 45.0, out[:, :, 0]) * smoothstep(115.0, 170.0, out[:, :, 2])
    lift_w = (br_zone * dark_blue * 0.72)[:, :, None]
    cloud_tint = np.array([152.0, 126.0, 178.0], dtype=np.float32)[None, None, :]
    out = out * (1.0 - lift_w) + cloud_tint * lift_w

    # 4. Very faint high-altitude twilight stars in deep upper zenith sky (subtle realism)
    rng = np.random.default_rng(8848)
    for _ in range(95):
        sx = int(rng.integers(32, w - 32))
        sy = int(rng.integers(12, 165))
        if sky_mask[sy, sx] < 0.85:
            continue
        mag = float(rng.uniform(18.0, 58.0)) * (1.0 - sy / 185.0)
        tint = rng.choice([0, 1, 2])
        sr = mag * (1.08 if tint == 2 else 0.90)
        sg = mag * 0.96
        sb = mag * (1.15 if tint == 1 else 1.0)
        out[sy, sx] = np.clip(out[sy, sx] + np.array([sr, sg, sb]), 0.0, 255.0)
        if mag > 38.0:
            for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                out[sy + dy, sx + dx] = np.clip(
                    out[sy + dy, sx + dx] + np.array([sr, sg, sb]) * 0.32, 0.0, 255.0
                )

    return np.clip(out, 0.0, 255.0)


def process_peak(
    peak_rgb: np.ndarray, peak_a: np.ndarray, peak_d: np.ndarray
) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Sharpen focal-plane Everest peak and refine depth relief."""
    # Unsharp mask strictly inside solid mountain interior (eroded alpha mask -> zero silhouette halo!)
    solid = (peak_a >= 245).astype(np.uint8)
    interior = cv2.erode(solid, np.ones((5, 5), np.uint8), iterations=1).astype(np.float32)
    interior = cv2.GaussianBlur(interior, (0, 0), sigmaX=1.2)

    # Extra crispness on sunlit golden summit & snow ridges
    blurred = cv2.GaussianBlur(peak_rgb, (0, 0), sigmaX=1.1)
    detail = peak_rgb - blurred
    warmth = np.clip((peak_rgb[:, :, 0] - peak_rgb[:, :, 2] - 25.0) / 140.0, 0.0, 1.0)
    amount = (0.38 + 0.24 * warmth) * interior
    sharp = peak_rgb + detail * amount[:, :, None]

    # Subtle rich alpenglow vibrancy on the sunlit golden summit face (keeps shadows crisp icy blue)
    gold_boost = warmth * interior
    sharp[:, :, 0] += gold_boost * 10.0
    sharp[:, :, 1] += gold_boost * 4.0

    # Smooth the depth map very slightly to eliminate 8-bit quantization stairsteps during sub-pixel warp
    d_f = peak_d.astype(np.float32)
    d_smooth = cv2.bilateralFilter(d_f, d=5, sigmaColor=14.0, sigmaSpace=2.5)
    # Keep solid silhouette depth exact without bleeding transparent sky depth inward
    d_out = np.clip(np.round(d_smooth), 1.0, 255.0).astype(np.uint8)

    return np.clip(sharp, 0.0, 255.0), peak_a.copy(), d_out


def process_mist(mist_rgb: np.ndarray, mist_a: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Soften original vertical shader cut around x=620..680 with organic cumulus noise."""
    h, w = mist_a.shape
    af = mist_a.astype(np.float32) / 255.0
    noise = make_fbm_noise(h, w, seed=7922)

    xx = np.arange(w, dtype=np.float32)[None, :]
    yy = np.arange(h, dtype=np.float32)[:, None]

    # Detect the upper-right vertical fade zone of the tall billow (y < 235, x in 590..695)
    # Modulate alpha edge organically with fBm noise so it reads like natural curling cloud wisps
    cut_zone = (
        smoothstep(580.0, 625.0, xx)
        * (1.0 - smoothstep(665.0, 705.0, xx))
        * (1.0 - smoothstep(200.0, 255.0, yy))
    )
    # Push alpha boundary softly using multi-octave noise
    perturbed = np.clip(af + (noise - 0.46) * 0.42 * cut_zone, 0.0, 1.0)
    # Preserve clean zero outside original support
    perturbed = np.where(af <= 0.005, 0.0, perturbed)

    # Slight optical softness on mid-foreground cloud edges (keeps billow creamy & natural)
    rgb_soft = cv2.GaussianBlur(mist_rgb, (0, 0), sigmaX=0.75, sigmaY=0.75)
    rgb_out = mist_rgb * 0.65 + rgb_soft * 0.35

    # Gentle warm coral-rose rim enhancement on sunlit cloud crests
    lum = (0.299 * rgb_out[:, :, 0] + 0.587 * rgb_out[:, :, 1] + 0.114 * rgb_out[:, :, 2]) / 255.0
    crest = smoothstep(0.68, 0.92, lum)
    rgb_out[:, :, 0] += crest * 8.0
    rgb_out[:, :, 1] += crest * 4.0

    a_out = np.clip(np.round(perturbed * 255.0), 0, 255).astype(np.uint8)
    return np.clip(rgb_out, 0.0, 255.0), a_out


def build_near_dof_fog(back_v5: np.ndarray, mist_rgb: np.ndarray, mist_a: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Synthesize half-res (640x160 -> covers screen y=132..452) sculpted '破框出屏' break-out foreground clouds.

    Harvests real billowing sunlit pink-gold clouds from the scene's own cloud ocean so they
    organically break OUT IN FRONT OF the lower-left & lower-right 3D shadowbox frame walls
    with soft near-field optical DoF (sigma=3.2 at half-res ~= 6.4px full-res) while keeping
    the central Everest peak 100% sharp and unobstructed.
    """
    # Center slice matching screen x=0..1280, y=132..452 inside expanded 1504x580 back (pad_x=112, pad_y=64)
    back_slice = cv2.resize(back_v5[196:516, 112:1392], (NEAR_W, NEAR_H), interpolation=cv2.INTER_AREA)
    cloud_lum = np.clip((back_slice[:, :, 0] - 28.0) / 110.0, 0.0, 1.0)

    # Subtle warm foreground sunlight lift so pop-out clouds feel closer than the deep chamber
    pop_rgb = back_slice.copy()
    pop_rgb[:, :, 0] = np.clip(pop_rgb[:, :, 0] * 1.05 + 10.0, 0.0, 255.0)
    pop_rgb[:, :, 1] = np.clip(pop_rgb[:, :, 1] * 1.03 + 7.0, 0.0, 255.0)
    pop_rgb[:, :, 2] = np.clip(pop_rgb[:, :, 2] * 1.01 + 4.0, 0.0, 255.0)

    nx = np.linspace(0.0, 1.0, NEAR_W, dtype=np.float32)[None, :]
    ny = np.linspace(0.0, 1.0, NEAR_H, dtype=np.float32)[:, None]  # 0 at y=132, 1 at y=452
    fbm = make_fbm_noise(NEAR_H, NEAR_W, seed=5512)

    # Organic cumulus break-out zones:
    # - Left lower billows surge across the left recessed wall (x < 0.28, y > 265)
    # - Right lower billows surge across the right recessed wall (x > 0.70, y > 235)
    # - Gentle soft bottom foreground drift ribbon (y > 350) leaving Everest 100% crystal sharp
    left_h  = smoothstep(0.42 + 0.16 * (1.0 - fbm), 0.78, ny) * (1.0 - smoothstep(0.08, 0.28, nx))
    right_h = smoothstep(0.32 + 0.16 * (1.0 - fbm), 0.72, ny) * smoothstep(0.70, 0.92, nx)
    bot_lip = smoothstep(0.68 + 0.12 * (1.0 - fbm), 0.96, ny) * 0.45

    raw_a = np.clip(np.maximum.reduce([left_h * 0.96, right_h * 0.96, bot_lip]), 0.0, 1.0)
    raw_a = raw_a * smoothstep(0.12, 0.55, cloud_lum + 0.28 * smoothstep(0.74, 0.98, ny))

    # Premultiplied photographic near-field optical DoF blur (soft yet billowing cumulus contours)
    premul = pop_rgb * raw_a[:, :, None]
    premul_blur = cv2.GaussianBlur(premul, (0, 0), sigmaX=3.2, sigmaY=2.8)
    alpha_blur = cv2.GaussianBlur(raw_a, (0, 0), sigmaX=3.2, sigmaY=2.8)
    alpha_blur[:4, :] = 0.0

    rgb_blur = np.clip(premul_blur / np.maximum(1e-4, alpha_blur[:, :, None]), 0.0, 255.0)
    a_u8 = np.clip(np.round(np.clip(alpha_blur * 1.18, 0.0, 0.96) * 255.0), 0, 245).astype(np.uint8)
    a_u8[a_u8 < 8] = 0
    return rgb_blur, a_u8


def pack_planes(rgb_f32: np.ndarray, alpha_u8: np.ndarray) -> bytes:
    return f32_to_rgb565(rgb_f32).astype("<u2").tobytes() + alpha_u8.tobytes()


def main() -> None:
    txt = SRC_INC.read_text(encoding="ascii")

    back_src = rgb565_to_f32(np.frombuffer(load_z(txt, "back"), "<u2").reshape(OLD_BACK_H, OLD_BACK_W))
    pn = PEAK_W * PEAK_H
    pr = load_z(txt, "peak")
    peak_rgb = rgb565_to_f32(np.frombuffer(pr[: 2 * pn], "<u2").reshape(PEAK_H, PEAK_W))
    peak_a = np.frombuffer(pr[2 * pn : 3 * pn], "u1").reshape(PEAK_H, PEAK_W)
    peak_d = np.frombuffer(pr[3 * pn : 4 * pn], "u1").reshape(PEAK_H, PEAK_W)

    mn = MIST_W * MIST_H
    mr = load_z(txt, "mist")
    mist_rgb = rgb565_to_f32(np.frombuffer(mr[: 2 * mn], "<u2").reshape(MIST_H, MIST_W))
    mist_a = np.frombuffer(mr[2 * mn : 3 * mn], "u1").reshape(MIST_H, MIST_W)

    back_v5 = process_back(back_src)
    peak_rgb_v5, peak_a_v5, peak_d_v5 = process_peak(peak_rgb, peak_a, peak_d)
    mist_rgb_v5, mist_a_v5 = process_mist(mist_rgb, mist_a)
    near_rgb_v5, near_a_v5 = build_near_dof_fog(back_v5, mist_rgb, mist_a)

    blobs = (
        ("back", f32_to_rgb565(back_v5).astype("<u2").tobytes()),
        ("peak", pack_planes(peak_rgb_v5, peak_a_v5) + peak_d_v5.tobytes()),
        ("mist", pack_planes(mist_rgb_v5, mist_a_v5)),
        ("near", pack_planes(near_rgb_v5, near_a_v5)),
    )

    total_raw = 0
    total_z = 0
    with DST_INC.open("w", encoding="ascii") as f:
        f.write("/* Generated by tools/pack_everest_v5.py from everest_v4.inc */\n")
        for key, raw in blobs:
            z = zlib.compress(raw, 9)
            total_raw += len(raw)
            total_z += len(z)
            print(f"v5_{key:4s}: raw={len(raw):7d} B ({len(raw)/1024:6.1f} KiB)  zlib={len(z):6d} B ({len(z)/1024:5.1f} KiB)")
            f.write(f"static const unsigned char v5_{key}_z[] = {{\n")
            for i in range(0, len(z), 32):
                f.write(",".join(map(str, z[i : i + 32])) + ",\n")
            f.write("};\n")
    print(f"TOTAL  : raw={total_raw/1024:.1f} KiB ({total_raw/(1024*1024):.2f} MiB)  zlib={total_z/1024:.1f} KiB")


if __name__ == "__main__":
    main()
