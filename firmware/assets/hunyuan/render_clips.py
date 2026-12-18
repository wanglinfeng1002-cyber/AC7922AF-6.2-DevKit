"""将混元透明姿态图集渲染成芯萌播放器使用的 19 个状态与休眠过渡。"""

import argparse
import math
from pathlib import Path
import subprocess

import cv2
import numpy as np
from PIL import Image


# 图集从左到右、从上到下：平静、闭眼、挥手、阅读、思考、搜索、操作、庆祝、困惑。
# 每段有自己的动作节奏。清醒状态均从平静帧出发，再回到同一帧。
# 各项依次为姿态、左右倾角、上下位移、五秒内摆动次数。
MOTION = {
    "idle_calm":   (0, 0.5, 2, 1),
    "idle_glance": (4, 2.5, 1, 1),
    "idle_read":   (3, 0.8, 2, 1),
    "idle_stretch":(7, 1.4, 4, 1),
    "idle_tidy":   (6, 1.2, 2, 1),
    "wake":        (2, 2.0, 4, 2),
    "listen":      (4, 3.2, 1, 1),
    "think":       (4, 1.0, 2, 2),
    "search":      (5, 3.5, 2, 2),
    "execute":     (6, 1.1, 3, 3),
    "create":      (3, 1.4, 3, 2),
    "progress":    (6, 2.3, 4, 2),
    "await_user":  (8, 1.2, 1, 1),
    "complete":    (2, 1.2, 3, 1),
    "celebrate":   (7, 2.8, 8, 2),
    "retry":       (6, 2.7, 3, 3),
    "blocked":     (8, 2.8, 1, 2),
    "offline":     (1, 0.8, 1, 1),
    "sleep":       (1, 0.3, 2, 1),
}
SIZE = 512


def load_poses():
    sheet = np.asarray(Image.open(Path(__file__).with_name("poses.png")).convert("RGBA"))
    h, w = sheet.shape[:2]
    poses = []
    for idx in range(9):
        row, col = divmod(idx, 3)
        cell = sheet[row*h//3:(row+1)*h//3, col*w//3:(col+1)*w//3].copy()
        y, x = np.where(cell[:, :, 3] > 100)
        bottom = y.max()
        foot = x[y >= bottom - 12].mean()
        zoom = 456 / (bottom - y.min() + 1)
        # 预乘后做亚像素插值，保留抗锯齿透明边缘。
        cell[:, :, :3] = ((cell[:, :, :3].astype(np.uint16) * cell[:, :, 3:4] + 127) // 255).astype(np.uint8)
        matrix = np.float32([[zoom, 0, 256 - foot*zoom], [0, zoom, 496 - bottom*zoom]])
        poses.append(cv2.warpAffine(cell, matrix, (SIZE, SIZE)))
    return poses


def transition(a, b, grid):
    flow = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
    def gray(pose):
        return cv2.add(cv2.cvtColor(pose[:, :, :3], cv2.COLOR_RGB2GRAY), (255 - pose[:, :, 3]) // 2)
    af, bf = gray(a), gray(b)
    forward = flow.calc(af, bf, None)
    backward = flow.calc(bf, af, None)
    frames = [a]
    for i in range(1, 16):
        t = i / 16
        t = t*t*(3-2*t)
        left = cv2.remap(a, grid + t*backward, None, cv2.INTER_LINEAR)
        right = cv2.remap(b, grid + (1-t)*forward, None, cv2.INTER_LINEAR)
        frames.append(cv2.addWeighted(left, 1-t, right, t, 0))
    return frames + [b]


def straight_rgba(frame):
    alpha = frame[:, :, 3:4].astype(np.uint16)
    rgb = (frame[:, :, :3].astype(np.uint16)*255 + alpha//2) // np.maximum(alpha, 1)
    return np.concatenate((np.minimum(rgb, 255).astype(np.uint8), frame[:, :, 3:4]), axis=2)


def render(ffmpeg, output):
    cv2.setNumThreads(2)
    poses = load_poses()
    y, x = np.mgrid[:SIZE, :SIZE]
    grid = np.stack((x, y), axis=2).astype(np.float32)
    paths = [[poses[0]]*17] + [transition(poses[0], pose, grid) for pose in poses[1:]]
    for name in [*MOTION, "sleep_in", "sleep_out"]:
        asleep = name == "sleep"
        handoff = name in ("sleep_in", "sleep_out")
        pose, angle, lift, cycles = MOTION.get(name, (1, 0, 0, 1))
        count = 17 if handoff else 120
        target = output / ("过渡" if handoff else "视频") / (name + ".webm")
        target.parent.mkdir(parents=True, exist_ok=True)
        tmp = target.with_suffix(".part.webm")
        cmd = [ffmpeg, "-v", "error", "-y", "-f", "rawvideo", "-s", "512x512",
               "-pix_fmt", "rgba", "-r", "24", "-i", "pipe:0", "-an", "-c:v", "libvpx-vp9",
               "-pix_fmt", "yuva420p", "-auto-alt-ref", "0", "-lag-in-frames", "0", "-deadline", "good",
               "-cpu-used", "6", "-threads", "3", "-lossless", "1", "-b:v", "0", str(tmp)]
        with subprocess.Popen(cmd, stdin=subprocess.PIPE) as encoder:
            for i in range(count):
                t = i/(count-1)
                index = (16-i if name == "sleep_out" else i) if handoff else min(i, count-1-i, 16)
                frame = poses[1] if asleep else paths[pose][index]
                if not handoff and 0 < i < count-1:
                    envelope = math.sin(math.pi*t)**2
                    phase = 2*math.pi*cycles*t
                    matrix = cv2.getRotationMatrix2D((256, 496), angle*math.sin(phase)*envelope, 1)
                    matrix[1, 2] -= lift*(1-math.cos(phase))*envelope
                    frame = cv2.warpAffine(frame, matrix, (SIZE, SIZE))
                encoder.stdin.write(straight_rgba(frame).tobytes())
            encoder.stdin.close()
            if encoder.wait():
                raise RuntimeError(f"{name} 编码失败")
        tmp.replace(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    render(args.ffmpeg, args.output)
