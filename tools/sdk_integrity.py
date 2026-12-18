"""Check immutable JieLi SDK input, without depending on a second checkout."""
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import stat

SDK_COMMIT = "8551f8a7b26cfc763e5101cf99cb03b740048f6b"
SDK_TREE = "75005f33e271ae5dda3afae407d3239534b5c36b"
MANIFEST_DIGEST = "04788b458ab0e8fb08c2bed1d3f2ff2f3b3e240c8416feab3555302ac53fe301"


def _link(info):
    return stat.S_ISLNK(info.st_mode) or bool(
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    )


def verify(sdk: Path, manifest: Path, manifest_digest: str = MANIFEST_DIGEST):
    """Raise on any unexpected file, directory, link, or changed byte."""
    if _link(manifest.lstat()) or not manifest.is_file():
        raise RuntimeError("SDK manifest must be a regular file")
    data = manifest.read_bytes()
    if hashlib.sha256(data).hexdigest() != manifest_digest:
        raise RuntimeError("SDK manifest does not match the pinned V3.1.9 baseline")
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
                    if hashlib.sha256(Path(entry.path).read_bytes()).hexdigest() != expected[name]:
                        mismatches.append(f"modified {name}")
                else:
                    mismatches.append(f"extra {name}")
    mismatches.extend(f"missing {name}" for name in sorted(expected.keys() - seen))
    if mismatches:
        sample = "; ".join(mismatches[:8])
        raise RuntimeError(f"SDK {SDK_COMMIT[:9]} integrity check failed ({len(mismatches)}): {sample}")
    return len(expected)
