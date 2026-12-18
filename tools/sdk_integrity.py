"""Check immutable JieLi SDK input, without depending on a second checkout."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import stat

SDK_COMMIT = "39b494862b7edbaca560523f10066cd8e0dd6be3"
SDK_TREE = "d06beefee6b0731e0ff9840c44addb5752a0e070"
MANIFEST_DIGEST = "df802f9a7c1a0b6193ab4760d0e59d796f4d895c8e848fbc37dc3d4a821af1ed"


def _link(info):
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def _verify_batch(batch):
    bad = []
    buf = bytearray(256 * 1024)
    view = memoryview(buf)
    for path, name, digest in batch:
        h = hashlib.sha256()
        with open(path, "rb", buffering=0) as f:
            while n := f.readinto(buf):
                h.update(view[:n])
        if h.hexdigest() != digest:
            bad.append(f"modified {name}")
    return bad


def verify(sdk: Path, manifest: Path, manifest_digest: str = MANIFEST_DIGEST):
    """Raise on any unexpected file, directory, link, or changed byte."""
    if _link(manifest.lstat()) or not manifest.is_file():
        raise RuntimeError("SDK manifest must be a regular file")
    data = manifest.read_bytes()
    if hashlib.sha256(data).hexdigest() != manifest_digest:
        raise RuntimeError("SDK manifest does not match the pinned V3.2.0 baseline")
    expected = {}
    directories = set()
    for line in data.decode("utf-8").splitlines():
        digest, delimiter, name = line.partition("  ")
        path = PurePosixPath(name)
        if (not delimiter or not re.fullmatch(r"[0-9a-f]{64}", digest) or not name
                or "\\" in name or ":" in name or path.is_absolute() or ".." in path.parts
                or path.as_posix() != name or name in expected or name == "."):
            raise RuntimeError("Invalid SDK manifest entry")
        expected[name] = digest
        directories.update(p.as_posix() for p in path.parents if p != PurePosixPath("."))

    root = sdk.lstat()
    if _link(root) or not stat.S_ISDIR(root.st_mode):
        raise RuntimeError("SDK root must be a real directory")
    mismatches = []
    seen = set()
    to_hash = []
    stack = [(sdk, "")]
    while stack:
        directory, prefix = stack.pop()
        with os.scandir(directory) as entries:
            for entry in entries:
                name = prefix + entry.name
                info = entry.stat(follow_symlinks=False)
                if _link(info):
                    mismatches.append(f"link {name}")
                elif stat.S_ISDIR(info.st_mode) and name in directories:
                    stack.append((entry.path, name + "/"))
                elif stat.S_ISREG(info.st_mode) and name in expected:
                    seen.add(name)
                    to_hash.append((entry.path, name, expected[name]))
                else:
                    mismatches.append(f"extra {name}")

    if len(to_hash) <= 64:
        mismatches.extend(_verify_batch(to_hash))
    else:
        workers = min(16, max(2, os.cpu_count() or 4))
        batch_size = max(64, (len(to_hash) + workers * 4 - 1) // (workers * 4))
        batches = [to_hash[i:i + batch_size] for i in range(0, len(to_hash), batch_size)]
        with ThreadPoolExecutor(max_workers=workers) as pool:
            for bad in pool.map(_verify_batch, batches):
                mismatches.extend(bad)

    mismatches.extend(f"missing {name}" for name in sorted(expected.keys() - seen))
    if mismatches:
        sample = "; ".join(mismatches[:8])
        raise RuntimeError(f"SDK {SDK_COMMIT[:9]} integrity check failed ({len(mismatches)}): {sample}")
    return len(expected)
