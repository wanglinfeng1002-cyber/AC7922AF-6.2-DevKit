"""Extract the static RGB565 skin and reusable controls from the approved PNGs."""
import argparse
from pathlib import Path
import zlib

import cv2
import numpy as np
from PIL import Image, ImageDraw

WIDTH, HEIGHT = 1280, 452
STRIP_ROWS = 64


def source(path):
    with Image.open(path) as image:
        return np.array(image.convert("RGB").resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS))


def erase_text(image, boxes, cut=44):
    # Only erase the bright text inside each slot. Keep the surrounding texture.
    mask = np.zeros(image.shape[:2], np.uint8)
    for x, y, right, bottom in boxes:
        mask[y:bottom, x:right] = (image[y:bottom, x:right].max(axis=2) > cut) * 255
    mask = cv2.dilate(mask, np.ones((5, 5), np.uint8))
    return cv2.inpaint(image, mask, 4, cv2.INPAINT_TELEA)


def dim(image, box, color, threshold=85):
    x, y, right, bottom = box
    tile = image[y:bottom, x:right]
    active = tile.max(axis=2) >= threshold
    tile[active] = color


def music_skin(original):
    pause = original[352:396, 893:935].copy()
    skin = erase_text(original, (
        (845, 5, 967, 54), (846, 54, 968, 82),
        (704, 89, 1018, 190), (613, 313, 685, 341),
        (1173, 313, 1242, 341), (893, 352, 935, 396),
    ))
    dim(skin, (58, 91, 88, 356), (17, 42, 42))
    dim(skin, (526, 91, 557, 356), (25, 31, 42))
    dim(skin, (605, 206, 1244, 301), (20, 28, 26), threshold=35)
    dim(skin, (695, 322, 1159, 333), (40, 73, 62))
    return skin, pause


def monitor_skin(original):
    cleaned = erase_text(original, (
        (220, 140, 373, 243), (843, 30, 946, 90), (1148, 30, 1256, 90),
        (886, 236, 1172, 282), (724, 356, 882, 400), (953, 356, 1106, 400),
        (1174, 358, 1252, 400),
    ))
    skin = cleaned.copy()
    arc = original[66:119, 44:622].copy()
    # Reuse the original scale segment geometry at every temperature, including
    # the two slanted ends of the scale. Inactive segments still retain their tint.
    scale = skin[66:119, 44:622]
    lit = scale.max(axis=2) > 100
    scale[lit] = (scale[lit].astype(np.uint16) * 29 // 100).astype(np.uint8)
    for x in range(arc.shape[1]):
        if x < 385:
            continue
        bright = arc[:, x].max(axis=1) > 36
        arc[bright, x] = (250, max(47, 166 - (x - 385) * 2 // 3), 25)
    # Preserve the extracted axis text and end caps. Clear the sample trace and
    # its fill within the data area so real samples can occupy the same grid.
    x0, y0, x1, y1 = 89, 298, 623, 405
    gradient = np.empty((y1 - y0, x1 - x0, 3), np.uint8)
    gradient[:] = (4, 22, 18)
    for x in (0, 59, 118, 177, 236, 295, 354, 413, 472, 530):
        gradient[::3, x:x+1] = (34, 79, 41)
    for y in (0, 26, 52, 78, 104):
        gradient[y:y+1, ::3] = (17, 73, 47)
    skin[y0:y1, x0:x1] = gradient

    background = (1, 15, 13)
    skin[:, 645:] = background
    skin[31:50, 648:680] = cleaned[31:50, 648:680]
    skin[31:50, 1236:1264] = cleaned[31:50, 1236:1264]
    skin[38:96, 678:1234] = cleaned[31:89, 678:1234]
    skin[46:187, 953:961] = cleaned[42:183, 953:961]
    skin[136:187, 648:680] = cleaned[170:221, 648:680]
    skin[136:187, 1232:1264] = cleaned[170:221, 1232:1264]
    for x, stride, color in ((689, 292, (13, 57, 57)), (993, 297, (14, 57, 56))):
        for col in range(8):
            left = x + stride * col // 10
            for row in range(5):
                bottom = 187 - 18 * row
                skin[bottom - 13:bottom, left:left + 20] = color

    skin[195:206, 648:1264] = cleaned[225:236, 648:1264]
    skin[207:306, 648:1264] = cleaned[234:333, 648:1264]
    skin[266:296, 676:1238] = background
    for i in range(21):
        left = 680 + 265 * i // 10
        skin[269:292, left:left + 22] = (29, 53, 49)
    skin[315:323, 648:1264] = cleaned[340:348, 648:1264]
    skin[406:422, 648:682] = cleaned[404:420, 648:682]
    skin[406:422, 1230:1264] = cleaned[404:420, 1230:1264]

    image = Image.fromarray(skin)
    draw = ImageDraw.Draw(image)
    cyan, red = (0x19, 0xdb, 0xed), (0xff, 0x63, 0x41)
    arrow = ("  ####  ", "  ####  ", "  ####  ", "  ####  ", "########",
             "########", " ###### ", "  ####  ", "   ##   ")
    for bounds, center_x, shape, color in (
        ((662, 337, 912, 401), 694, arrow, cyan),
        ((922, 337, 1160, 401), 954, arrow[::-1], red),
    ):
        draw.rounded_rectangle(bounds, radius=20, fill=(3, 21, 19), outline=color, width=3)
        draw_pixels(draw, center_x, 369, 3, shape, color)
    for y in range(345, 396, 6):
        draw.rectangle((1166, y, 1167, y + 1), fill=(20, 145, 160))
    dot = ("  ###  ", " ##### ", "#######", "#######", "#######", " ##### ", "  ###  ")
    draw_pixels(draw, 1214, 353, 2, dot, (0xbb, 0xff, 0x27))
    skin = np.asarray(image)
    return skin, arc


def draw_pixels(draw, center_x, center_y, size, shape, color):
    x = center_x - len(shape[0]) * size // 2
    y = center_y - len(shape) * size // 2
    for row, line in enumerate(shape):
        for col, pixel in enumerate(line):
            if pixel == "#":
                left, top = x + col * size, y + row * size
                draw.rectangle((left, top, left + size - 1, top + size - 1), fill=color)


def write_asset(output, name, image):
    rgb = image.astype(np.uint16)
    pixels = (((rgb[:, :, 0] >> 3) << 11) | ((rgb[:, :, 1] >> 2) << 5) | (rgb[:, :, 2] >> 3))
    raw = pixels.astype("<u2").tobytes()
    compressed = zlib.compress(raw, 9)
    assert zlib.decompress(compressed) == raw
    output.write(f"static const uint8_t {name}[] = {{\n")
    for i in range(0, len(compressed), 20):
        output.write("    " + ", ".join(f"0x{byte:02x}" for byte in compressed[i:i + 20]) + ",\n")
    output.write("};\n")
    print(name, image.shape[1], image.shape[0], len(compressed))


def write_skin(output, name, skin):
    strips = []
    for y in range(0, HEIGHT, STRIP_ROWS):
        tile_name = f"{name}_{y // STRIP_ROWS}"
        write_asset(output, tile_name, skin[y:y + STRIP_ROWS])
        strips.append(tile_name)
    output.write(f"static const pixel_skin_strip_t {name}[] = {{\n")
    for tile_name in strips:
        output.write(f"    {{{tile_name}, sizeof({tile_name})}},\n")
    output.write("};\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--music", type=Path, required=True)
    parser.add_argument("--monitor", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    music, pause = music_skin(source(args.music))
    monitor, thermal = monitor_skin(source(args.monitor))
    with args.output.open("w", encoding="ascii", newline="\n") as output:
        output.write("/* Extracted from the two approved CoverDesk PNGs. See pack_pixel_deck_art.py. */\n")
        output.write(f"enum {{ PIXEL_SKIN_ROWS = {STRIP_ROWS} }};\n")
        write_skin(output, "music_skin", music)
        write_skin(output, "monitor_skin", monitor)
        write_asset(output, "pause_icon_data", pause)
        write_asset(output, "thermal_scale_data", thermal)


if __name__ == "__main__":
    main()
