"""将芯萌 512px 透明源视频转为 6.2 寸工作台的 TF 卡素材。"""

import argparse
import hashlib
import json
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


# 每个角色的 21 段共用同一取景，坐标基于 512×512 母版。
# 包含全套动作与过渡的可见范围，待机人物高度对齐 Gemini。
FRAMING = {
    "deepseek": (462, 28, 20, "d9f0fb"),
    "glm": (440, 38, 20, "e4e3e1"),
    "kimi": (440, 44, 20, "e9e5f6"),
    "minimax": (454, 30, 18, "ffe6df"),
    "hunyuan": (458, 44, 8, "dcf1e9"),
}


REQUIRED_CLIPS = frozenset("""
    await_user blocked celebrate complete create execute idle_calm idle_glance idle_read
    idle_stretch idle_tidy listen offline progress retry search sleep sleep_in sleep_out think wake
""".split())


def convert(ffmpeg, source, destination, framing):
    size, x, y, background = framing
    filters = (
        f"color=c=0x{background}:s=400x400:r=24[bg];"
        f"[0:v]settb=1/24,setpts=N,crop={size}:{size}:{x}:{y},"
        "scale=400:400:flags=lanczos,format=yuva420p[actor];"
        "[bg][actor]overlay=shortest=1,format=yuvj420p"
    )
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_suffix(".mjpg.part")
    subprocess.run([
        ffmpeg, "-v", "error", "-nostdin", "-y", "-threads", "2",
        "-c:v", "libvpx-vp9", "-i", str(source), "-filter_complex_threads", "1",
        "-filter_complex", filters, "-an", "-c:v", "mjpeg", "-threads", "1",
        "-q:v", "3", "-f", "mjpeg", str(temporary),
    ], check=True)
    temporary.replace(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", type=Path, help="原始透明视频交付包所在目录")
    parser.add_argument("chipmoe", type=Path, help="输出的 chipmoe 目录")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--models", nargs="+", choices=FRAMING, default=list(FRAMING))
    parser.add_argument("--hunyuan-source", type=Path, help="带动作清单的混元 Flow 成片目录")
    args = parser.parse_args()
    jobs = []
    for model in args.models:
        framing = FRAMING[model]
        if model == "hunyuan" and args.hunyuan_source:
            pack = args.hunyuan_source
        else:
            packs = [p for p in args.sources.glob(f"*_{model}_*") if p.is_dir()]
            if len(packs) != 1:
                parser.error(f"{model} 需要一个透明视频目录，找到了 {len(packs)} 个")
            pack = packs[0]
        clips = [p for folder in ("视频", "过渡") for p in (pack / folder).glob("*.webm")]
        names = {p.stem for p in clips}
        if len(clips) != len(names) or names != REQUIRED_CLIPS:
            parser.error(f"{model} 动作名重复或不完整，缺少 {sorted(REQUIRED_CLIPS - names)}，"
                         f"多出 {sorted(names - REQUIRED_CLIPS)}")
        if model == "hunyuan":
            manifest = pack / "动作清单.json"
            if not manifest.is_file():
                parser.error("混元正式素材需要 Google Flow 动作清单")
            record = json.loads(manifest.read_text(encoding="utf-8-sig"))
            if record.get("id") != model or record.get("source", {}).get("service") != "Google Flow":
                parser.error("动作清单中的角色或生成服务与混元 Flow 素材不符")
            expected = {item["file"]: item["sha256"] for item in record["states"] + record["transitions"]}
            actual = {p.relative_to(pack).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in clips}
            if actual != expected:
                parser.error("混元视频与 Flow 动作清单的文件或哈希不符")
        for source in clips:
            jobs.append((args.ffmpeg, source, args.chipmoe / model / (source.stem + ".mjpg"), framing))
    with ThreadPoolExecutor(max_workers=4) as pool:
        futures = [pool.submit(convert, *job) for job in jobs]
        for future in futures:
            future.result()


if __name__ == "__main__":
    main()
