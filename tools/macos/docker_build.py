"""macOS host: build offline in Docker, leave USB entirely to the native flasher."""
from contextlib import contextmanager
import hashlib
import sys
from pathlib import Path
import shutil
import subprocess

PLATFORM = "linux/amd64"
DOCKER_DIR = Path(__file__).resolve().parent / "docker"
IMAGE = "ac7922af-devkit-bsp:" + hashlib.sha256((DOCKER_DIR / "Dockerfile").read_bytes()).hexdigest()[:16]


@contextmanager
def build_lock(root):
    import fcntl
    from build import output_directory

    directory = output_directory(root / ".build" / "docker")
    with (directory / "build.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError("此工程已有构建或烧录任务在运行")
        yield


def ensure_image():
    if not shutil.which("docker"):
        raise RuntimeError("找不到 docker，请安装并启动 Docker Desktop 或 OrbStack")
    if subprocess.run(["docker", "version", "--format", "{{.Server.Version}}"], stdout=subprocess.DEVNULL).returncode:
        raise RuntimeError("Docker 未就绪。启动 Docker 后运行 docker info 检查当前上下文")
    inspect = subprocess.run(["docker", "image", "inspect", IMAGE],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if inspect.returncode:
        print("首次准备 Linux 工具链，需联网下载并校验杰理工具包…", flush=True)
        subprocess.run(["docker", "build", "--platform", PLATFORM, "-t", IMAGE, str(DOCKER_DIR)], check=True)
    print(f"Docker {PLATFORM}  {IMAGE}", flush=True)


def container_command(root, work, jobs, target):
    args = ["docker", "run", "--rm", "--pull=never", "--platform", PLATFORM,
            "--network", "none", "--ulimit", "nofile=16384:16384",
            "--cap-drop=ALL", "--security-opt=no-new-privileges"]
    # Do not expose .git, other build outputs or flash backups to vendor tools.
    for name in ("build.py", "tools/sdk_integrity.py", "sdk", "firmware"):
        args += ["-v", f"{root / name}:/work/{name}:ro"]
    args += ["-v", f"{work}:/work/.build/{target}:rw", IMAGE, "python3", "-B", "-c",
             "import build, sys; from pathlib import Path; "
             "build.build_target(Path('/opt/jieli/pi32v2/bin'), int(sys.argv[1]), sys.argv[2], linux=True)",
             str(jobs), target]
    return args


def run_build(root, jobs, target):
    from build import output_directory

    ensure_image()
    work = output_directory(root / ".build" / "docker" / IMAGE.split(":")[1] / target)
    log = work / "build.log"
    print(f"编译并离线打包 {target}  ·  日志 {log.relative_to(root)}", flush=True)
    with log.open("wb", buffering=0) as output:
        with subprocess.Popen(container_command(root, work, jobs, target),
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
            for line in proc.stdout:
                output.write(line)
                if line.startswith(b"+LINK "):
                    print("正在链接 ELF…", flush=True)
            proc.stdout.close()
    if proc.returncode:
        lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
        print("\n".join(lines[-30:]), file=sys.stderr)
        raise RuntimeError(f"容器构建失败，详见 {log.relative_to(root)}")
    return work / "pack"
