#!/usr/bin/env python3
"""Compile the two RGBA model sheets into the aquarium's AQDV2 TF asset.

Run with Python 3 + Pillow. Frame order is shared with aquarium_dave.c.
The palette has 256 little-endian RGB565 entries. Index zero is transparent.
Each crop has 12 bytes of metadata followed (after all records) by its pixels.
"""
import argparse
from math import cos, sin, radians
from pathlib import Path
from struct import pack

from PIL import Image

ART = Path(__file__).resolve().with_suffix("")
SIZE = 144
C = SIZE // 2
# Cell-local torso pivot, mouth, leading glove and display scale.
# The chest clasp stays fixed through the eight alternating kicks.
KICKS = [((298, 178), (398, 113), (490, 157), .211)] * 8
ACTIONS = [
    ((289, 185), (394, 124), (493, 157), .211),
    ((289, 185), (394, 124), (508, 148), .211),
    ((289, 185), (403, 122), (451, 79), .211),
    ((289, 185), (387, 109), (472, 60), .211),
    ((283, 188), (357, 116), (460, 189), .211),
    ((272, 182), (271, 116), (464, 162), .211),
    ((289, 184), (393, 98), (451, 165), .211),
    ((289, 176), (394, 176), (466, 279), .211),
]


def cells(name, landmarks):
    with Image.open(ART / (name + ".png")) as sheet:
        if sheet.mode != "RGBA" or sheet.size != (1086, 1448):
            raise ValueError(f"{name}: expected a 1086 x 1448 RGBA atlas")
        for i, marks in enumerate(landmarks):
            y, x = divmod(i, 2)
            box = (sheet.width*x//2, sheet.height*y//4,
                   sheet.width*(x+1)//2, sheet.height*(y+1)//4)
            yield (sheet.crop(box), *marks)


def timeline():
    # Pitch relative to the resting trim in each cell, in degrees.
    swim = list(cells("diver", KICKS))
    reach, extend, think, cheer, quarter, front, hover, scoop = cells("actions", ACTIONS)
    for i, angle in enumerate([0, 1, 0, -1, 0, 1, 0, -1]):
        yield swim[i], angle, False
    for i in [0, 2, 3, 4, 6, 7]:
        yield swim[i], 5, False
    for i, angle in enumerate([76, 71, 63, 52, 34, 10]):
        yield swim[i], angle, False
    for i, angle in enumerate([-3, -10, -21, -31, -38, -43]):
        yield swim[i], angle, False
    # Turn frames have absolute orientation. All other poses flip at runtime.
    yield swim[1], -9, False
    yield quarter, 4, False
    yield front, 0, False
    yield quarter, 4, True
    yield swim[1], -9, True
    for key, angles in [
        (hover, [-13, -10, -9, -12, -15, -16]),
        (think, [-20, -17, -20, -23]),
        (reach, [0, 3]), (extend, [6, 4, 1]), (reach, [-2]),
        (cheer, [-8, -12, -9, -5]),
    ]:
        for angle in angles:
            yield key, angle, False
    for i in [1, 2, 5, 6]:
        yield swim[i], 4, False
    # Reach, pull, scoop, reserved legacy pair, signal.
    for key, angle in [(reach, 0), (extend, 0), (extend, -8), (reach, -16),
                       (scoop, 0), (scoop, -9), (reach, 2), (extend, 2),
                       (reach, -4), (extend, -4)]:
        yield key, angle, False


def encode_pose(key, pitch, mirror):
    cell, (x, y), mouth, palm, scale = key
    a, b = cos(radians(pitch)), sin(radians(pitch))
    sign = -1 if mirror else 1

    def offset(p):
        u, v = p[0]-x, p[1]-y
        return round(sign*scale*(a*u-b*v)), round(scale*(b*u+a*v))

    # Sample premultiplied coverage before reducing to one transparency bit.
    k = 4
    step = 1/(k*scale)
    inverse = (sign*a*step, b*step, x-C*(sign*a+b)/scale,
               -sign*b*step, a*step, y-C*(a-sign*b)/scale)
    raster = cell.convert("RGBa").transform((SIZE*k, SIZE*k), Image.Transform.AFFINE,
                                            inverse, Image.Resampling.BILINEAR)
    raster = raster.resize((SIZE, SIZE), Image.Resampling.BOX).convert("RGBA")
    mask = raster.getchannel("A").point(lambda v: 255 if v >= 116 else 0)
    left, top, right, bottom = box = mask.getbbox()
    if min(left, top, SIZE-right, SIZE-bottom) < 1:
        raise ValueError(f"clipped diver at {pitch}: {box}")
    meta = pack("<bbBBbbbbb3x", left-C, top-C, right-left, bottom-top,
                *offset(palm), *offset(mouth), top-C)
    return meta, raster.convert("RGB").crop(box), mask.crop(box)


def bake():
    frames = [encode_pose(*entry) for entry in timeline()]
    # Learn one shared palette from visible pixels only to keep colours stable.
    samples = bytearray()
    for _, image, mask in frames:
        rgb = image.tobytes()
        for i, visible in enumerate(mask.tobytes()):
            if visible:
                samples.extend(rgb[3*i:3*i+3])
    indexed = Image.frombytes("RGB", (len(samples)//3, 1), bytes(samples)).quantize(colors=255)
    colors = indexed.getpalette()
    palette = bytearray(512)
    for i in range(0, min(765, len(colors)), 3):
        r, g, b = colors[i:i+3]
        j = 2 + 2*(i//3)
        palette[j:j+2] = pack("<H", ((r>>3)<<11) | ((g>>2)<<5) | (b>>3))
    indices = iter(indexed.tobytes())
    pixels = bytes(next(indices)+1 if alpha else 0 for _, _, m in frames for alpha in m.tobytes())
    data = palette + b"".join(meta for meta, _, _ in frames) + pixels
    if len(frames) != 65 or len(data)+20 > 640*1024:
        raise ValueError("AQDV2 frame count or storage limit")
    return pack("<4sHHBB6xI", b"AQDV", SIZE, SIZE, len(frames), 2, len(data)) + data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path, nargs="?", default=ART.parents[1] /
                         "firmware/codex_pet/aquarium/assets/aq_dave.bin")
    args = parser.parse_args()
    args.out.write_bytes(bake())
    print(args.out, args.out.stat().st_size)
