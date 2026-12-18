"""从 LVGL 输出的 RGB565 帧导出无声演示和三张截图。"""
from pathlib import Path
import subprocess
import imageio_ffmpeg
import shutil

project = Path(__file__).resolve().parents[2]
build = project / ".build" / "cat-live"
out = project / "output" / "AngryCat-LVGL"
out.mkdir(exist_ok=True)
exe = build / "AngryCatPreview.exe"
subprocess.run([exe, "--check"], cwd=build, check=True)
subprocess.run([exe, "--capture"], cwd=build, check=True)
raw = build / "frames.rgb565"
assert raw.stat().st_size == 1280 * 452 * 2 * 480
ff = [imageio_ffmpeg.get_ffmpeg_exe(), "-y", "-loglevel", "error"]
source = ["-f", "rawvideo", "-pix_fmt", "rgb565le", "-video_size", "1280x452", "-framerate", "30"]
video = out / "AngryCat-LVGL.mp4"
subprocess.run(ff + source + ["-i", raw, "-an", "-c:v", "libx264", "-crf", "15", "-pix_fmt", "yuv420p",
                             "-movflags", "+faststart", video], check=True)
with raw.open("rb") as stream:
    for frame, layout in [(39, "blue-red"), (329, "blue-gold"), (460, "unicorn")]:
        stream.seek(frame * 1280 * 452 * 2)
        subprocess.run(ff + source + ["-i", "pipe:0", "-frames:v", "1", out / f"cat-{layout}.png"],
                       input=stream.read(1280 * 452 * 2), check=True)
assert imageio_ffmpeg.count_frames_and_secs(str(video)) == (480, 16.0)
subprocess.run(ff + ["-xerror", "-i", video, "-f", "null", "-"], check=True)
target = out / "AngryCat87Preview.exe"
shutil.copyfile(exe, target)
assert target.read_bytes() == exe.read_bytes()
print("LVGL 9.3.0 RGB565 1280x452 / 480 frames verified / 16 s")
