#!/usr/bin/env python3
"""Pack official-style Plants vs. Zombies sprites, UI chrome, and backgrounds for 1280x452.

Combines character/lawn assets from ref_pvz (marblexu/PythonPlantsVsZombies) and
official interface chrome from ref_pvzjs (studyzy/pvzjs) into:
  - firmware/codex_pet/pvz/assets/pvz_bg.bin      (3x 1280x452 RGB565: Day, Night, MainMenu)
  - firmware/codex_pet/pvz/assets/pvz_sprites.bin (tight-cropped RGB565+A8 atlas)
  - firmware/codex_pet/pvz/pvz_assets_ids.h       (generated C enum)
"""

from __future__ import annotations

import argparse
from collections import deque
import math
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
from PIL import Image, ImageDraw, ImageFilter


W, H = 1280, 452
# Official-proportioned widescreen layout on 1280x452:
#   Top official SeedBank: y=2..68 (66px tall, matching original 87/600 = 14.5% ratio)
#   Left full Dave house & porch: x=0..246 (unobstructed!)
#   Lawn grid (5 rows x 9 cols): x=246..1101 (9 x 95px), y=70..440 (5 x 74px)
#   Right zombie road: x=1101..1280 (179px), FlagMeter tucked cleanly at bottom-right
LAWN_X0, LAWN_X1 = 246, 1101
LAWN_Y0, LAWN_Y1 = 70, 440

# Official top SeedBank geometry (10 slots in one row, zero page-flipping!)
BANK_W, BANK_H = 636, 66
CARD_W, CARD_H = 48, 56


def build_aligned_lawn(src_path: Path) -> Image.Image:
    """Piecewise-resample 1400x600 official lawn to align 5x9 grass exactly to LAWN_X0..X1, LAWN_Y0..Y1."""
    im = Image.open(src_path).convert("RGB")
    sw, sh = im.size
    sx0, sx1 = round(sw * 250 / 1400), round(sw * 996 / 1400)
    sy0, sy1 = round(sh * 70 / 600), round(sh * 575 / 600)

    mid = Image.new("RGB", (W, sh))
    left_strip = im.crop((0, 0, sx0, sh)).resize((LAWN_X0, sh), Image.Resampling.LANCZOS)
    grass_strip = im.crop((sx0, 0, sx1, sh)).resize((LAWN_X1 - LAWN_X0, sh), Image.Resampling.LANCZOS)
    road_end = min(sw, sx1 + round((sw - sx1) * 0.78))
    right_strip = im.crop((sx1, 0, road_end, sh)).resize((W - LAWN_X1, sh), Image.Resampling.LANCZOS)
    mid.paste(left_strip, (0, 0))
    mid.paste(grass_strip, (LAWN_X0, 0))
    mid.paste(right_strip, (LAWN_X1, 0))

    out = Image.new("RGB", (W, H))
    top_band = mid.crop((0, 0, W, sy0)).resize((W, LAWN_Y0), Image.Resampling.LANCZOS)
    lawn_band = mid.crop((0, sy0, W, sy1)).resize((W, LAWN_Y1 - LAWN_Y0), Image.Resampling.LANCZOS)
    bot_band = mid.crop((0, sy1, W, sh)).resize((W, H - LAWN_Y1), Image.Resampling.LANCZOS)
    out.paste(top_band, (0, 0))
    out.paste(lawn_band, (0, LAWN_Y0))
    out.paste(bot_band, (0, LAWN_Y1))
    return out


def build_widescreen_main_menu(src_menu: Path, src_day_bg: Path) -> Image.Image:
    """Compose an authentic 1280x452 widescreen PvZ MainMenu from MainMenu.png + sky/lawn panorama."""
    menu = Image.open(src_menu).convert("RGB")  # 900x600
    # Crop slightly from top/bottom (y=36..588) to match wide feel while keeping house + giant tombstone intact
    cropped = menu.crop((0, 32, menu.width, menu.height - 16))
    # Preserve aspect ratio of tombstone & house: height=452 -> width ~ 736
    mw = round(cropped.width * H / cropped.height)
    main_scaled = cropped.resize((mw, H), Image.Resampling.LANCZOS)

    # Create lush panoramic 1280x452 backdrop extending the blue sky & sunny lawn cleanly on the left/right
    out = Image.new("RGB", (W, H))
    # Left scenic extension from stretched sky/tree left edge of MainMenu
    left_w = (W - mw) // 2 + 40
    left_ext = main_scaled.crop((0, 0, 180, H)).resize((left_w, H), Image.Resampling.LANCZOS)
    left_ext = left_ext.filter(ImageFilter.GaussianBlur(radius=1.2))
    out.paste(left_ext, (0, 0))

    # Right scenic extension from sky & grass right edge of MainMenu
    right_x = left_w + mw - 40
    right_w = W - right_x
    if right_w > 0:
        right_ext = main_scaled.crop((mw - 90, 0, mw, H)).resize((right_w + 40, H), Image.Resampling.LANCZOS)
        out.paste(right_ext, (right_x - 40, 0))

    # Soft-feather paste main_scaled centered-right so tree+house sit on left-center and big tombstone on right-center!
    paste_x = 240
    out.paste(main_scaled, (paste_x, 0))

    # Blend the seam at paste_x over 48px
    mpx = main_scaled.load()
    opx = out.load()
    lpx = left_ext.load()
    for x in range(48):
        a = x / 48.0
        for y in range(H):
            r0, g0, b0 = lpx[min(left_w - 1, paste_x + x), y]
            r1, g1, b1 = mpx[x, y]
            opx[paste_x + x, y] = (
                int(r0 * (1 - a) + r1 * a),
                int(g0 * (1 - a) + g1 * a),
                int(b0 * (1 - a) + b1 * a),
            )
    # Blend right seam
    rx0 = paste_x + mw - 48
    if rx0 + 48 < W:
        for x in range(48):
            a = x / 48.0
            sx = mw - 48 + x
            for y in range(H):
                r0, g0, b0 = mpx[sx, y]
                r1, g1, b1 = opx[min(W - 1, rx0 + 48), y]
                opx[rx0 + x, y] = (
                    int(r0 * (1 - a) + r1 * a),
                    int(g0 * (1 - a) + g1 * a),
                    int(b0 * (1 - a) + b1 * a),
                )
    return out


def build_official_seedbank(chooser_path: Path) -> Image.Image:
    """Build a crisp 10-slot official horizontal wooden SeedBank from ChooserBackground.png (522x87)."""
    im = Image.open(chooser_path).convert("RGBA")  # 522x87
    # Original ChooserBackground.png anatomy (522x87):
    #   x=0..82: Sun orb + cream sun value paper (clear old '50' text from cream paper!)
    #   x=82..508: 8 recessed wooden card slots (~53px each)
    #   x=508..522: right beveled wooden frame cap
    left_sun = im.crop((0, 0, 82, 87)).copy()
    # Wipe printed "50" inside the cream paper (x=13..63, y=62..80) using clean cream color sampled from paper edge
    lpx = left_sun.load()
    cream = lpx[16, 65]
    for y in range(62, 81):
        for x in range(13, 64):
            lpx[x, y] = cream

    slot_tile = im.crop((82, 0, 136, 87))  # 54px wide single recessed slot
    right_cap = im.crop((508, 0, 522, 87))  # 14px wide right wooden edge

    # Assemble 10 slots cleanly at native 87px height: 82 + 10*54 + 14 = 636px!
    full = Image.new("RGBA", (82 + 10 * 54 + 14, 87), (0, 0, 0, 0))
    full.paste(left_sun, (0, 0))
    for i in range(10):
        full.paste(slot_tile, (82 + i * 54, 0))
    full.paste(right_cap, (82 + 10 * 54, 0))

    # Scale smoothly to (BANK_W=636, BANK_H=66) — preserving wood grain and recessed bevels!
    return full.resize((BANK_W, BANK_H), Image.Resampling.LANCZOS)


def build_tombstone_slab(w: int = 178, h: int = 46) -> Image.Image:
    """Build a weathered carved-stone tombstone plaque matching Adventure_0.png."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    draw = ImageDraw.Draw(im)
    # Slightly arched carved stone slab with beveled highlight, deep shadow, and subtle cracks
    outer = [(10, 6), (w // 2, 2), (w - 10, 6), (w - 3, 14), (w - 5, h - 7), (w - 14, h - 3), (14, h - 3), (5, h - 7), (3, 14)]
    draw.polygon(outer, fill=(40, 44, 52, 255))
    inner = [(12, 8), (w // 2, 4), (w - 12, 8), (w - 6, 15), (w - 8, h - 9), (w - 15, h - 6), (15, h - 6), (8, h - 9), (6, 15)]
    draw.polygon(inner, fill=(134, 142, 152, 255))
    # Top-left carved light bevel
    draw.line([(12, 9), (w // 2, 5), (w - 12, 9)], fill=(176, 184, 194, 255), width=2)
    draw.line([(7, 15), (9, h - 9)], fill=(166, 174, 184, 255), width=2)
    # Bottom-right carved dark shadow bevel
    draw.line([(15, h - 7), (w - 15, h - 7), (w - 8, h - 10)], fill=(86, 94, 104, 255), width=2)
    draw.line([(w - 7, 15), (w - 9, h - 10)], fill=(92, 100, 110, 255), width=2)
    # Subtle comic weathered stone crack accents on corners
    draw.line([(18, 9), (23, 16), (20, 20)], fill=(78, 84, 94, 200), width=1)
    draw.line([(w - 22, h - 7), (w - 26, h - 14), (w - 21, h - 18)], fill=(78, 84, 94, 200), width=1)
    return im


_IMA_IDX = (-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8)
_IMA_STEP = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)


def encode_ima_adpcm(samples: list[int]) -> bytes:
    """Encode signed 16-bit mono PCM into standard 4-bit IMA-ADPCM (low nibble first)."""
    pred = 0
    step_idx = 0
    out = bytearray((len(samples) + 1) // 2)
    step_tbl = _IMA_STEP
    idx_tbl = _IMA_IDX
    for i, s in enumerate(samples):
        step = step_tbl[step_idx]
        diff = s - pred
        nib = 0
        if diff < 0:
            nib = 8
            diff = -diff
        vpdiff = step >> 3
        if diff >= step:
            nib |= 4
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            nib |= 2
            diff -= step
            vpdiff += step
        step >>= 1
        if diff >= step:
            nib |= 1
            vpdiff += step
        if nib & 8:
            pred -= vpdiff
        else:
            pred += vpdiff
        if pred > 32767:
            pred = 32767
        elif pred < -32768:
            pred = -32768
        step_idx += idx_tbl[nib]
        if step_idx < 0:
            step_idx = 0
        elif step_idx > 88:
            step_idx = 88
        if i & 1:
            out[i >> 1] |= nib << 4
        else:
            out[i >> 1] = nib
    return bytes(out)


def _ffmpeg_bin() -> str:
    found = shutil.which("ffmpeg")
    if found:
        return found
    for cand in ("/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"):
        if Path(cand).is_file():
            return cand
    return "ffmpeg"


def _decode_mp3_pcm(src_mp3: Path, max_dur_s: float) -> list[int]:
    cmd = [_ffmpeg_bin(), "-v", "error", "-i", str(src_mp3), "-t", str(max_dur_s),
           "-ac", "1", "-ar", "16000", "-f", "s16le", "-"]
    pcm_raw = subprocess.check_output(cmd)
    n = len(pcm_raw) // 2
    return list(struct.unpack(f"<{n}h", pcm_raw))


def _trim_and_norm_sfx(samples: list[int], max_samples: int, target_peak: int) -> list[int]:
    """Trim leading silence (keep 4ms pre-roll), cap duration, normalize, and fade ends."""
    start = 0
    for i, s in enumerate(samples):
        if abs(s) >= 260:
            start = max(0, i - 64)
            break
    seg = samples[start:start + max_samples]
    if not seg:
        return [0] * 64
    peak = max(abs(s) for s in seg)
    if peak > 0:
        gain = target_peak / float(peak)
        seg = [max(-32768, min(32767, int(round(s * gain)))) for s in seg]
    n = len(seg)
    fade_in = min(32, n // 4)
    fade_out = min(192, n // 3)
    for k in range(fade_in):
        seg[k] = int(seg[k] * (k / float(fade_in)))
    for k in range(fade_out):
        seg[n - 1 - k] = int(seg[n - 1 - k] * (k / float(fade_out)))
    return seg


def _synth_tone_pcm(dur_ms: int, layers: list[tuple[int, int, float, float, float, float, float, float]]) -> list[int]:
    """Synthesize crisp 16 kHz mono SFX (for the 3 sounds absent from ref_pvzjs/audio)."""
    rate = 16000
    n = max(64, dur_ms * (rate // 1000))
    buf = [0.0] * n
    rng = random.Random(0x50565A32)
    tau = math.tau
    for start_ms, ldur_ms, f0, f1, amp, decay, harm, n_mix in layers:
        s0 = start_ms * (rate // 1000)
        d = max(1, ldur_ms * (rate // 1000))
        phase = 0.0
        for i in range(d):
            idx = s0 + i
            if idx >= n:
                break
            u = i / float(d)
            env = math.exp(-decay * u)
            if i < 32:
                env *= i / 32.0
            if d - 1 - i < 48:
                env *= (d - 1 - i) / 48.0
            hz = f0 + (f1 - f0) * u
            phase = (phase + tau * hz / rate) % tau
            sig = math.sin(phase)
            if harm > 0.0:
                sig += harm * math.sin(2.0 * phase)
            if n_mix > 0.0:
                sig = sig * (1.0 - n_mix) + (rng.random() * 2.0 - 1.0) * n_mix
            buf[idx] += amp * env * sig
    return [max(-32768, min(32767, int(round(v)))) for v in buf]


def pack_bgm_pack(audio_dir: Path, out_path: Path) -> None:
    """Pack 3 official BGM tracks + 19 official/tailored SFX into PVZM v2 (16 kHz mono 4-bit IMA-ADPCM)."""
    bgm_specs = [
        ("Look up at the Sky.mp3", 36.8, False),
        ("uraniwani.mp3",          58.6, False),
        ("ultimate battle.mp3",    36.0, True),
    ]
    entries: list[tuple[int, int, int]] = []
    payload = bytearray()
    for fname, dur_s, crossfade in bgm_specs:
        src_mp3 = audio_dir / fname
        if not src_mp3.is_file():
            raise FileNotFoundError(f"Missing official BGM source: {src_mp3}")
        samples = _decode_mp3_pcm(src_mp3, dur_s)
        n = len(samples)
        # Gentle 80ms loop-seam fade so looping back to sample 0 (pred=0) is click-free
        xf = min(1280, n // 10)
        if crossfade and n > xf * 3:
            for k in range(xf):
                w = k / float(xf)
                samples[n - xf + k] = int(samples[n - xf + k] * (1.0 - w) + samples[k] * w)
        for k in range(min(256, n)):
            samples[k] = int(samples[k] * (k / 256.0))
            samples[n - 1 - k] = int(samples[n - 1 - k] * (k / 256.0))
        adpcm = encode_ima_adpcm(samples)
        off = len(payload)
        payload.extend(adpcm)
        entries.append((off, len(adpcm), n))

    # 19 SFX in exact pvz_sfx_t order:
    # (mp3_filename_or_None, max_dur_s, target_peak, extra_synth_mode)
    sfx_specs = [
        ("plant_water.mp3",       0.45, 19000, None),        # 0: PLANT
        ("points.mp3",            0.65, 19000, None),        # 1: SUN
        (None,                    0.12, 13500, "shoot"),     # 2: SHOOT
        ("chompsoft.mp3",         0.24, 15000, None),        # 3: SPLAT
        ("frozen.mp3",            0.72, 18000, None),        # 4: ICE
        ("chomp.mp3",             0.42, 17500, None),        # 5: CHOMP
        (None,                    0.24, 16500, "shovel"),    # 6: SHOVEL
        ("cherrybomb.mp3",        1.25, 24000, None),        # 7: BOOM
        ("lawnmower.mp3",         1.50, 22000, None),        # 8: MOWER
        ("hugewave.mp3",          2.10, 23000, None),        # 9: WAVE
        ("groan3.mp3",            1.10, 18000, None),        # 10: GROAN
        ("winmusic.mp3",          2.50, 23000, None),        # 11: WIN
        ("losemusic.mp3",         2.30, 23000, None),        # 12: LOSE
        ("bowlingimpact2.mp3",    0.34, 18500, "metal"),     # 13: ARMOR_METAL (Buckethead)
        ("bowlingimpact.mp3",     0.26, 17500, None),        # 14: ARMOR_PLASTIC (Conehead)
        ("newspaper_rarrgh2.mp3", 1.10, 21000, None),        # 15: NEWS_MAD
        (None,                    0.22, 17500, "buzzer"),    # 16: BUZZER
        ("buttonclick.mp3",       0.22, 16000, None),        # 17: CLICK
        ("readysetplant.mp3",     2.25, 22500, None),        # 18: READY_SET
    ]
    for fname, max_s, peak, mode in sfx_specs:
        max_samples = int(round(max_s * 16000))
        if fname is not None:
            src_mp3 = audio_dir / fname
            if not src_mp3.is_file():
                raise FileNotFoundError(f"Missing official SFX source: {src_mp3}")
            raw_pcm = _decode_mp3_pcm(src_mp3, max_s + 0.5)
            samples = _trim_and_norm_sfx(raw_pcm, max_samples, peak)
            if mode == "metal":
                # Layer bright inharmonic tin-bucket ring onto bowlingimpact2 for unmistakable Buckethead clang
                ring = _synth_tone_pcm(int(max_s * 1000), [
                    (0, 180, 920,  890,  7000, 6.5, 0.20, 0.04),
                    (0, 140, 1480, 1450, 5600, 7.5, 0.15, 0.03),
                    (0, 100, 2340, 2280, 4200, 9.0, 0.10, 0.02),
                ])
                for k in range(min(len(samples), len(ring))):
                    samples[k] = max(-32768, min(32767, samples[k] + ring[k]))
                samples = _trim_and_norm_sfx(samples, max_samples, peak)
        elif mode == "shoot":
            samples = _synth_tone_pcm(120, [
                (0, 68, 560, 195, 11000, 5.8, 0.18, 0.10),
                (10, 45, 290, 140, 5500, 6.5, 0.10, 0.16),
            ])
            samples = _trim_and_norm_sfx(samples, max_samples, peak)
        elif mode == "shovel":
            samples = _synth_tone_pcm(240, [
                (0, 130, 980, 360, 8200, 4.4, 0.40, 0.32),
                (45, 150, 240, 110, 7600, 4.0, 0.20, 0.45),
            ])
            samples = _trim_and_norm_sfx(samples, max_samples, peak)
        elif mode == "buzzer":
            samples = _synth_tone_pcm(220, [
                (0, 90, 155, 148, 12500, 2.2, 0.65, 0.08),
                (95, 115, 132, 122, 13500, 2.5, 0.65, 0.08),
            ])
            samples = _trim_and_norm_sfx(samples, max_samples, peak)
        else:
            samples = [0] * 64
        adpcm = encode_ima_adpcm(samples)
        off = len(payload)
        payload.extend(adpcm)
        entries.append((off, len(adpcm), len(samples)))

    with out_path.open("wb") as f:
        f.write(struct.pack("<4sIIII", b"PVZM", 2, 16000, len(bgm_specs), len(sfx_specs)))
        for off, blen, scnt in entries:
            f.write(struct.pack("<III", off, blen, scnt))
        f.write(payload)
    print(f"Wrote {out_path} ({out_path.stat().st_size:,} bytes, {len(bgm_specs)} BGM + {len(sfx_specs)} SFX)")


def image_to_rgb565_bytes(im: Image.Image) -> bytes:
    rgb = im.convert("RGB").tobytes()
    out = bytearray((len(rgb) // 3) * 2)
    j = 0
    for i in range(0, len(rgb), 3):
        val = ((rgb[i] & 0xF8) << 8) | ((rgb[i + 1] & 0xFC) << 3) | (rgb[i + 2] >> 3)
        out[j] = val & 0xFF
        out[j + 1] = val >> 8
        j += 2
    return bytes(out)


def clean_colorkey_if_needed(im: Image.Image, force_white: bool = False) -> Image.Image:
    rgba = im.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()

    corners = [px[0, 0], px[w - 1, 0], px[0, h - 1], px[w - 1, h - 1]]
    opaque_white = sum(1 for r, g, b, a in corners if a > 235 and r > 240 and g > 240 and b > 240)
    opaque_black = sum(1 for r, g, b, a in corners if a > 235 and r < 12 and g < 12 and b < 12)

    if not force_white and opaque_white < 3 and opaque_black < 3:
        return rgba

    is_white = force_white or opaque_white >= 3

    def matches_bg(r: int, g: int, b: int, a: int) -> bool:
        if a < 16:
            return True
        if is_white:
            return r >= 232 and g >= 232 and b >= 232 and max(r, g, b) - min(r, g, b) <= 22
        return r <= 18 and g <= 18 and b <= 18

    visited = bytearray(w * h)
    q: deque[tuple[int, int]] = deque()
    for x in range(w):
        for y in (0, h - 1):
            if matches_bg(*px[x, y]):
                visited[y * w + x] = 1
                q.append((x, y))
    for y in range(1, h - 1):
        for x in (0, w - 1):
            if matches_bg(*px[x, y]):
                visited[y * w + x] = 1
                q.append((x, y))

    while q:
        cx, cy = q.popleft()
        px[cx, cy] = (0, 0, 0, 0)
        for nx, ny in ((cx - 1, cy), (cx + 1, cy), (cx, cy - 1), (cx, cy + 1)):
            if 0 <= nx < w and 0 <= ny < h:
                idx = ny * w + nx
                if not visited[idx] and matches_bg(*px[nx, ny]):
                    visited[idx] = 1
                    q.append((nx, ny))

    if is_white:
        # Clear small enclosed pure-white background gaps in the lower foot/base band (e.g. between shoes)
        bb = rgba.getchannel("A").point(lambda a: 255 if a >= 10 else 0).getbbox()
        if bb is not None:
            low_y0 = bb[1] + int((bb[3] - bb[1]) * 0.80)
            seen_hole = bytearray(w * h)
            for sy in range(low_y0, bb[3]):
                for sx in range(bb[0], bb[2]):
                    idx = sy * w + sx
                    if seen_hole[idx]:
                        continue
                    r, g, b, a = px[sx, sy]
                    if a < 200 or not (r >= 242 and g >= 242 and b >= 242 and max(r, g, b) - min(r, g, b) <= 14):
                        continue
                    comp: list[tuple[int, int]] = []
                    hq: deque[tuple[int, int]] = deque([(sx, sy)])
                    seen_hole[idx] = 1
                    min_cy = sy
                    while hq:
                        cx, cy = hq.popleft()
                        comp.append((cx, cy))
                        if cy < min_cy:
                            min_cy = cy
                        for nx, ny in ((cx - 1, cy), (cx + 1, cy), (cx, cy - 1), (cx, cy + 1)):
                            if bb[0] <= nx < bb[2] and bb[1] <= ny < bb[3]:
                                nidx = ny * w + nx
                                if not seen_hole[nidx]:
                                    nr, ng, nb, na = px[nx, ny]
                                    if na >= 200 and nr >= 240 and ng >= 240 and nb >= 240 and max(nr, ng, nb) - min(nr, ng, nb) <= 16:
                                        seen_hole[nidx] = 1
                                        hq.append((nx, ny))
                    # Only clear small pure-white islands wholly inside the lower foot band (preserves eyes/underwear)
                    if len(comp) <= 280 and min_cy >= low_y0:
                        for cx, cy in comp:
                            px[cx, cy] = (0, 0, 0, 0)

        for y in range(h):
            for x in range(w):
                r, g, b, a = px[x, y]
                if a == 0:
                    continue
                if r >= 200 and g >= 200 and b >= 200 and max(r, g, b) - min(r, g, b) <= 28:
                    adj = any(
                        0 <= nx < w and 0 <= ny < h and px[nx, ny][3] == 0
                        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1))
                    )
                    if adj:
                        lum = (r + g + b) // 3
                        new_a = max(0, min(255, int((248 - lum) * 3.5)))
                        px[x, y] = (r // 2, g // 2, b // 2, new_a)
    return rgba


def natural_key(path: Path):
    return [int(tok) if tok.isdigit() else tok.lower() for tok in re.split(r"(\d+)", path.stem)]


def subsample(paths: list[Path], max_frames: int, loop: bool = True) -> list[Path]:
    if len(paths) <= max_frames:
        return paths
    n = len(paths)
    if max_frames <= 1:
        return [paths[0]]
    if loop:
        # Circular uniform sampling avoids duplicating the wrap-around seam (0 and n-1).
        return [paths[int(round(i * n / max_frames)) % n] for i in range(max_frames)]
    return [paths[int(round(i * (n - 1) / (max_frames - 1)))] for i in range(max_frames)]


def compute_foot_anchor_x(images: list[Image.Image], scale: float, first_only: bool = False) -> int:
    """Compute a stable per-animation horizontal foot centroid from the bottom 14px band."""
    sample = images[:1] if first_only else images
    xs_all: list[float] = []
    for im in sample:
        w, h = im.size
        px = im.load()
        band_y0 = max(0, h - 14)
        xs = [x for y in range(band_y0, h) for x in range(w) if px[x, y][3] >= 20]
        if not xs:
            bb = im.getchannel("A").point(lambda a: 255 if a >= 10 else 0).getbbox()
            if bb:
                xs = [(bb[0] + bb[2]) // 2]
        if xs:
            xs_all.append(sum(xs) / len(xs))
    if not xs_all:
        return round(images[0].width * scale / 2)
    return round((sum(xs_all) / len(xs_all)) * scale)


def compute_head_anchor(images: list[Image.Image], scale: float) -> tuple[int, int]:
    """Anchor ZombieHead on frame-0 neck (oy ~ -84px above foot line); landing frames clamp to grass."""
    ax = compute_foot_anchor_x(images, scale, first_only=True)
    bb0 = images[0].getchannel("A").point(lambda a: 255 if a >= 10 else 0).getbbox()
    y0_scaled = round(bb0[1] * scale) if bb0 else 10
    ay = y0_scaled + 84
    return ax, ay


def pack_rgba_frame(
    im: Image.Image,
    scale: float,
    anchor_mode: str,
    fixed_size: tuple[int, int] | None = None,
    force_white: bool = False,
    cleaned_override: Image.Image | None = None,
    anchor_x_override: int | None = None,
    anchor_y_override: int | None = None,
) -> tuple[int, int, int, int, bytes]:
    cleaned = cleaned_override if cleaned_override is not None else clean_colorkey_if_needed(im, force_white=force_white)
    if fixed_size is not None:
        scaled = cleaned.resize(fixed_size, Image.Resampling.LANCZOS)
    else:
        nw = max(4, round(cleaned.width * scale))
        nh = max(4, round(cleaned.height * scale))
        scaled = cleaned.resize((nw, nh), Image.Resampling.LANCZOS)

    sw, sh = scaled.size
    alpha = scaled.getchannel("A")
    bbox = alpha.point(lambda a: 255 if a >= 10 else 0).getbbox()
    if bbox is None:
        bbox = (0, 0, min(sw, 4), min(sh, 4))
    x0, y0, x1, y1 = bbox
    cropped = scaled.crop(bbox)
    cw, ch = cropped.size

    if anchor_mode == "bottom_center":
        ax, ay = sw // 2, sh - 2
    elif anchor_mode in ("zombie_foot", "zombie_die_foot", "zombie_head_foot", "newspaper_foot", "plant_foot"):
        ax = anchor_x_override if anchor_x_override is not None else int(sw * 0.62)
        if anchor_y_override is not None:
            ay = anchor_y_override
        else:
            ay = int(sh * 0.94) if anchor_mode != "plant_foot" else sh - 2
    elif anchor_mode == "squash_foot":
        ax, ay = sw // 2, int(sh * 0.94)
    elif anchor_mode == "top_left":
        ax, ay = 0, 0
    else:
        ax, ay = sw // 2, sh // 2

    ox, oy = x0 - ax, y0 - ay
    if anchor_mode == "zombie_head_foot" and oy + ch > 4:
        oy = 4 - ch
    raw = cropped.tobytes()
    buf = bytearray(cw * ch * 3)
    j = 0
    for i in range(0, len(raw), 4):
        r, g, b, a = raw[i], raw[i + 1], raw[i + 2], raw[i + 3]
        if a < 8:
            a = r = g = b = 0
        c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        buf[j] = c & 0xFF
        buf[j + 1] = c >> 8
        buf[j + 2] = a
        j += 3
    return cw, ch, ox, oy, bytes(buf)


# Gameplay sprites (official PopCap cycle durations & stride-matched FPS; total sprites.bin <= 4.7 MiB)
# Tuple: (enum_name, rel_path, max_frames, fps_x10, scale, anchor_mode, fixed_size, force_white, loop)
ANIM_SPECS = [
    # Plants (official ~100ms/src-frame idle sway -> ~1.2-1.8s smooth cycles)
    ("PVZ_ANIM_SUNFLOWER",      "Plants/SunFlower",                      9,  55, 0.90, "bottom_center", None, False, True),
    ("PVZ_ANIM_PEASHOOTER",     "Plants/Peashooter",                     8,  65, 0.90, "bottom_center", None, False, True),
    ("PVZ_ANIM_WALLNUT",        "Plants/WallNut/WallNut",                8,  55, 0.88, "bottom_center", None, False, True),
    ("PVZ_ANIM_WALLNUT_CRACK1", "Plants/WallNut/WallNut_cracked1",       6,  55, 0.88, "bottom_center", None, False, True),
    ("PVZ_ANIM_WALLNUT_CRACK2", "Plants/WallNut/WallNut_cracked2",       7,  50, 0.88, "bottom_center", None, False, True),
    ("PVZ_ANIM_SNOWPEA",        "Plants/SnowPea",                        8,  55, 0.90, "bottom_center", None, False, True),
    ("PVZ_ANIM_REPEATER",       "Plants/RepeaterPea",                    8,  55, 0.90, "bottom_center", None, False, True),
    ("PVZ_ANIM_POTATO_INIT",    "Plants/PotatoMine/PotatoMineInit",      1,  10, 0.84, "bottom_center", None, True,  False),
    ("PVZ_ANIM_POTATO_ARMED",   "Plants/PotatoMine/PotatoMine",          6,  65, 0.84, "bottom_center", None, True,  True),
    ("PVZ_ANIM_POTATO_BOOM",    "Plants/PotatoMine/PotatoMineExplode",   1,  10, 0.90, "bottom_center", None, True,  False),
    ("PVZ_ANIM_CHERRYBOMB",     "Plants/CherryBomb",                     7, 105, 0.90, "bottom_center", None, False, False),
    ("PVZ_ANIM_JALAPENO",       "Plants/Jalapeno/Jalapeno",              8, 120, 0.84, "bottom_center", None, True,  False),
    ("PVZ_ANIM_JALAPENO_FIRE",  "Plants/Jalapeno/JalapenoExplode",       6,  85, 0.68, "center",        None, True,  False),
    ("PVZ_ANIM_CHOMPER_IDLE",   "Plants/Chomper/Chomper",                7,  50, 0.78, "plant_foot",    None, False, True),
    ("PVZ_ANIM_CHOMPER_BITE",   "Plants/Chomper/ChomperAttack",          7, 130, 0.78, "plant_foot",    None, False, False),
    ("PVZ_ANIM_CHOMPER_DIGEST", "Plants/Chomper/ChomperDigest",          6,  60, 0.78, "plant_foot",    None, False, True),
    ("PVZ_ANIM_SQUASH_IDLE",    "Plants/Squash/Squash",                  8,  50, 0.72, "squash_foot",   None, True,  True),
    ("PVZ_ANIM_SQUASH_ATTACK",  "Plants/Squash/SquashAttack",            4,  75, 0.72, "squash_foot",   None, True,  False),

    # Sun, Bullets, Lawnmower, Boom
    ("PVZ_ANIM_SUN",            "Plants/Sun",                           10,  50, 0.68, "center",        None, False, True),
    ("PVZ_ANIM_PEA_NORMAL",     "Bullets/PeaNormal",                     1,  10, 0.64, "center",        None, False, False),
    ("PVZ_ANIM_PEA_ICE",        "Bullets/PeaIce",                        1,  10, 0.64, "center",        None, False, False),
    ("PVZ_ANIM_PEA_SPLASH",     "Bullets/PeaNormalExplode",              1,  10, 0.68, "center",        None, False, False),
    ("PVZ_ANIM_LAWNMOWER",      "Screen/car.png",                        1,  10, 0.90, "bottom_center", None, False, False),
    ("PVZ_ANIM_BOOM",           "Screen/Boom.png",                       1,  10, 0.96, "center",        None, False, False),

    # Zombies (stride-matched to walk velocity ~21px/s => ~2.1-2.2s full 2-step stride; exact foot-centroid anchored)
    ("PVZ_ANIM_ZOMBIE_WALK",    "Zombies/NormalZombie/Zombie",          11,  50, 0.73, "zombie_foot",     None, False, True),
    ("PVZ_ANIM_ZOMBIE_EAT",     "Zombies/NormalZombie/ZombieAttack",     9,  55, 0.73, "zombie_foot",     None, False, True),
    ("PVZ_ANIM_ZOMBIE_DIE",     "Zombies/NormalZombie/ZombieDie",       10,  85, 0.73, "zombie_die_foot", None, False, False),
    ("PVZ_ANIM_ZOMBIE_BOOM",    "Zombies/NormalZombie/BoomDie",          8,  60, 0.73, "zombie_foot",     None, False, False),
    ("PVZ_ANIM_ZOMBIE_HEAD",    "Zombies/NormalZombie/ZombieHead",       8,  90, 0.73, "zombie_head_foot", None, False, False),
    ("PVZ_ANIM_CONE_WALK",      "Zombies/ConeheadZombie/ConeheadZombie", 10, 48, 0.73, "zombie_foot",     None, False, True),
    ("PVZ_ANIM_CONE_EAT",       "Zombies/ConeheadZombie/ConeheadZombieAttack", 7, 60, 0.73, "zombie_foot", None, False, True),
    ("PVZ_ANIM_BUCKET_WALK",    "Zombies/BucketheadZombie/BucketheadZombie", 10, 48, 0.73, "zombie_foot",  None, False, True),
    ("PVZ_ANIM_BUCKET_EAT",     "Zombies/BucketheadZombie/BucketheadZombieAttack", 7, 60, 0.73, "zombie_foot", None, False, True),
    ("PVZ_ANIM_FLAG_WALK",      "Zombies/FlagZombie/FlagZombie",         9,  55, 0.73, "zombie_foot",     None, False, True),
    ("PVZ_ANIM_FLAG_EAT",       "Zombies/FlagZombie/FlagZombieAttack",   6,  60, 0.73, "zombie_foot",     None, False, True),
    ("PVZ_ANIM_NEWS_WALK",      "Zombies/NewspaperZombie/NewspaperZombie", 9, 48, 0.68, "newspaper_foot", None, True,  True),
    ("PVZ_ANIM_NEWS_MAD",       "Zombies/NewspaperZombie/NewspaperZombieNoPaper", 8, 85, 0.68, "newspaper_foot", None, True, True),
    ("PVZ_ANIM_NEWS_EAT",       "Zombies/NewspaperZombie/NewspaperZombieAttack", 6, 65, 0.68, "newspaper_foot", None, True, True),

    # Official-proportioned vertical Seed Cards (48x56 inside the 66px top SeedBank)
    ("PVZ_ANIM_CARD_SUNFLOWER", "Cards/card_sunflower.png",              1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_PEASHOOTER","Cards/card_peashooter.png",             1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_WALLNUT",   "Cards/card_wallnut.png",                1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_SNOWPEA",   "Cards/card_snowpea.png",                1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_REPEATER",  "Cards/card_repeaterpea.png",            1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_POTATO",    "Cards/card_potatomine.png",             1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_CHERRY",    "Cards/card_cherrybomb.png",             1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_JALAPENO",  "Cards/card_jalapeno.png",               1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_CHOMPER",   "Cards/card_chomper.png",                1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
    ("PVZ_ANIM_CARD_SQUASH",    "Cards/card_squash.png",                 1,  10, 1.0, "top_left", (CARD_W, CARD_H), False, False),
]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--src", type=Path, required=True, help="Path to ref_pvz/resources/graphics")
    parser.add_argument("--ui-src", type=Path, required=True, help="Path to ref_pvzjs/images/interface")
    parser.add_argument("--out", type=Path, required=True, help="Output assets directory")
    parser.add_argument("--header", type=Path, required=True, help="Generated C header path")
    args = parser.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    args.header.parent.mkdir(parents=True, exist_ok=True)

    # 1. Pack 3 backgrounds: Day Lawn, Night Lawn, Official Widescreen Main Menu
    day_bg = build_aligned_lawn(args.src / "Items/Background/Background_0.jpg")
    night_bg = build_aligned_lawn(args.src / "Items/Background/Background_1.jpg")
    nb3_menu = Path(__file__).resolve().parent / "art" / "mainmenu_1280x452.png"
    if nb3_menu.is_file():
        menu_bg = Image.open(nb3_menu).convert("RGB").resize((W, H), Image.Resampling.LANCZOS)
    else:
        menu_bg = build_widescreen_main_menu(args.src / "Screen/MainMenu.png", args.src / "Items/Background/Background_0.jpg")
    bg_path = args.out / "pvz_bg.bin"
    with bg_path.open("wb") as f:
        f.write(struct.pack("<4sIIII", b"PVZB", 1, 3, W, H))
        f.write(image_to_rgb565_bytes(day_bg))
        f.write(image_to_rgb565_bytes(night_bg))
        f.write(image_to_rgb565_bytes(menu_bg))
    print(f"Wrote {bg_path} ({bg_path.stat().st_size:,} bytes, 3 scenes)")

    # 2. Pack gameplay animations + official UI chrome sprites
    anim_names: list[str] = []
    anim_entries: list[tuple[int, int, int, int]] = []
    frame_entries: list[tuple[int, int, int, int, int]] = []
    payload = bytearray()

    def add_single_image(enum_name: str, im: Image.Image, anchor: str = "top_left",
                         fixed_size: tuple[int, int] | None = None, force_white: bool = False):
        first = len(frame_entries)
        cw, ch, ox, oy, raw = pack_rgba_frame(im, 1.0, anchor, fixed_size, force_white)
        off = len(payload)
        payload.extend(raw)
        frame_entries.append((off, cw, ch, ox, oy))
        anim_entries.append((first, 1, 10, 0))
        anim_names.append(enum_name)

    for name, rel, max_f, fps_x10, scale, anchor_mode, fixed_size, force_white, loop in ANIM_SPECS:
        p = args.src / rel
        files = subsample(sorted(p.glob("*.png"), key=natural_key), max_f, loop=loop) if p.is_dir() else [p]
        if not files:
            raise RuntimeError(f"No PNGs found for {name} at {p}")
        cleaned_imgs = [clean_colorkey_if_needed(Image.open(fp), force_white=force_white) for fp in files]
        ax_override = None
        ay_override = None
        if anchor_mode in ("zombie_foot", "newspaper_foot", "plant_foot"):
            ax_override = compute_foot_anchor_x(cleaned_imgs, scale, first_only=False)
        elif anchor_mode == "zombie_die_foot":
            ax_override = compute_foot_anchor_x(cleaned_imgs, scale, first_only=True)
        elif anchor_mode == "zombie_head_foot":
            ax_override, ay_override = compute_head_anchor(cleaned_imgs, scale)
        first = len(frame_entries)
        for cim in cleaned_imgs:
            cw, ch, ox, oy, raw = pack_rgba_frame(
                cim, scale, anchor_mode, fixed_size, force_white,
                cleaned_override=cim, anchor_x_override=ax_override, anchor_y_override=ay_override,
            )
            off = len(payload)
            payload.extend(raw)
            frame_entries.append((off, cw, ch, ox, oy))
        anim_entries.append((first, len(files), fps_x10, 0))
        anim_names.append(name)

    # Official UI Chrome Sprites
    ui = args.ui_src
    add_single_image("PVZ_ANIM_UI_SEEDBANK", build_official_seedbank(args.src / "Screen/ChooserBackground.png"), "top_left")
    add_single_image("PVZ_ANIM_UI_SHOVEL_BACK", Image.open(ui / "ShovelBack.png"), "top_left", (78, 42))
    add_single_image("PVZ_ANIM_UI_SHOVEL", Image.open(ui / "Shovel/0.gif"), "center", (78, 36))
    add_single_image("PVZ_ANIM_UI_STONE_BTN", Image.open(ui / "Button.png"), "top_left", (108, 40))
    add_single_image("PVZ_ANIM_UI_FLAG_EMPTY", Image.open(ui / "FlagMeterEmpty.png"), "top_left", (184, 24))
    add_single_image("PVZ_ANIM_UI_FLAG_FULL", Image.open(ui / "FlagMeterFull.png"), "top_left", (184, 24))
    add_single_image("PVZ_ANIM_UI_FLAG_HEAD", Image.open(ui / "FlagMeterParts1.png"), "center", (26, 26))
    add_single_image("PVZ_ANIM_UI_FLAG_RED", Image.open(ui / "FlagMeterParts2.png"), "center", (22, 20))
    add_single_image("PVZ_ANIM_UI_FLAG_LABEL", Image.open(ui / "FlagMeterLevelProgress.png"), "top_left", (92, 15))
    add_single_image("PVZ_ANIM_UI_LARGE_WAVE", Image.open(ui / "LargeWave.gif"), "center", (340, 36))
    add_single_image("PVZ_ANIM_UI_FINAL_WAVE", Image.open(ui / "FinalWave.gif"), "center", (286, 80))
    add_single_image("PVZ_ANIM_UI_TOMBSTONE_MENU", Image.open(ui / "OptionsMenuback32.png"), "center", (306, 358))
    add_single_image("PVZ_ANIM_UI_VICTORY_CARD", Image.open(args.src / "Screen/GameVictory.png"), "center", (340, 240), force_white=True)
    add_single_image("PVZ_ANIM_UI_LOSE_CARD", Image.open(args.src / "Screen/GameLoose.png"), "center", (340, 268), force_white=True)
    add_single_image("PVZ_ANIM_UI_ADVENTURE_BTN", Image.open(args.src / "Screen/Adventure_0.png"), "center", (196, 74))
    add_single_image("PVZ_ANIM_UI_TOMB_SLAB", build_tombstone_slab(178, 46), "center")
    add_single_image("PVZ_ANIM_UI_TROPHY", Image.open(ui / "trophy.png"), "center", (78, 86))
    # Official 3-beat stage opening ("准备… 安放… 植物！") from PrepareGrowPlants.png (255x324 = 3x 255x108)
    prep_sheet = Image.open(ui / "PrepareGrowPlants.png").convert("RGBA")
    pw, ph = prep_sheet.size
    step_h = ph // 3
    for idx, ename in enumerate(("PVZ_ANIM_UI_PREPARE_READY", "PVZ_ANIM_UI_PREPARE_SET", "PVZ_ANIM_UI_PREPARE_PLANT")):
        sub = prep_sheet.crop((0, idx * step_h, pw, (idx + 1) * step_h))
        add_single_image(ename, sub, "center", (228, 96))

    spr_path = args.out / "pvz_sprites.bin"
    with spr_path.open("wb") as f:
        f.write(struct.pack("<4sIII", b"PVZS", 1, len(anim_entries), len(frame_entries)))
        for first, cnt, fps_x10, flags in anim_entries:
            f.write(struct.pack("<HHHH", first, cnt, fps_x10, flags))
        for off, cw, ch, ox, oy in frame_entries:
            f.write(struct.pack("<IHHhh", off, cw, ch, ox, oy))
        f.write(payload)
    print(f"Wrote {spr_path} ({spr_path.stat().st_size:,} bytes, {len(anim_entries)} anims, {len(frame_entries)} frames)")

    lines = [
        "#ifndef DEVKIT_PVZ_ASSETS_IDS_H",
        "#define DEVKIT_PVZ_ASSETS_IDS_H",
        "",
        "/* Auto-generated by tools/pvz/pack_pvz.py */",
        "typedef enum {",
    ]
    for i, name in enumerate(anim_names):
        lines.append(f"    {name} = {i},")
    lines.extend([
        f"    PVZ_ANIM_COUNT = {len(anim_names)}",
        "} pvz_anim_id_t;",
        "",
        "#endif",
        "",
    ])
    args.header.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {args.header}")

    # 3. Pack official PopCap BGM (3 tracks, 16 kHz mono 4-bit IMA-ADPCM)
    audio_dir = args.ui_src.parent.parent / "audio"
    if audio_dir.is_dir():
        pack_bgm_pack(audio_dir, args.out / "pvz_bgm.bin")


if __name__ == "__main__":
    main()
