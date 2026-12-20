#!/usr/bin/env python3
"""Restore Qiguang's pinned C5 dependencies. LVGL uses prepare_lvgl.py.

Online:   python3 tools/prepare_components.py --cache /path/to/cache
Offline:  python3 tools/prepare_components.py --cache /path/to/cache --offline
An existing component is verified in place. Local edits are never overwritten.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import tarfile
from tempfile import TemporaryDirectory
import urllib.request
import zipfile


ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads(Path(__file__).with_name("components.lock.json").read_text())


def digest(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def tree_hash(root):
    result = hashlib.sha256()
    for path in sorted(root.rglob("*")):
        if path.is_symlink():
            raise SystemExit(f"Unexpected symlink: {path}")
        if path.is_file() and path.name != ".DS_Store":
            result.update(path.relative_to(root).as_posix().encode() + b"\0")
            result.update(bytes.fromhex(digest(path)))
    return result.hexdigest()


def archive(dep, cache, offline):
    path = cache / dep["file"]
    if not path.exists():
        if offline:
            raise SystemExit(f"Missing offline archive: {path}")
        cache.mkdir(exist_ok=True, parents=True)
        print("Fetching", dep["url"], flush=True)
        with TemporaryDirectory(dir=cache) as temp:
            part = Path(temp) / "download"
            with urllib.request.urlopen(dep["url"], timeout=150) as src, part.open("wb") as out:
                shutil.copyfileobj(src, out)
            if digest(part) != dep["sha256"]:
                raise SystemExit(f"Download checksum mismatch: {path}")
            part.replace(path)
    if digest(path) != dep["sha256"]:
        raise SystemExit(f"Cache checksum mismatch: {path}")
    return path


def unpack_waveshare(path, stage, deps):
    # Only regular files from these exact component roots are extracted.
    prefix = (f"ESP32-C5-Touch-LCD-3.5-{LOCK['waveshare']['commit']}",
              "examples", "factory", "components")
    names = {dep["source"]: name for name, dep in deps.items()}
    with tarfile.open(path, "r:gz") as src:
        for member in src:
            parts = Path(member.name).parts
            if len(parts) < 6 or parts[:4] != prefix or parts[4] not in names:
                continue
            if member.isdir():
                continue
            if not member.isfile() or ".." in parts:
                raise SystemExit(f"Unexpected archive entry: {member.name}")
            target = stage / names[parts[4]] / Path(*parts[5:])
            target.parent.mkdir(exist_ok=True, parents=True)
            with src.extractfile(member) as data, target.open("xb") as out:
                shutil.copyfileobj(data, out)
    for name in ("esp_xiaozhi", "mcp-c-sdk"):
        if name in deps:
            # IDF 5.5 exports the cJSON component under its old name.
            cmake = stage / name / "CMakeLists.txt"
            text, n = re.subn(r"\bcjson\b", "json", cmake.read_text())
            if n != 1:
                raise SystemExit(f"Unexpected dependency in {cmake}")
            cmake.write_text(text)


def verify(path, dep):
    manifest = path / "idf_component.yml"
    version = re.search(r"^version:\s*(\S+)", manifest.read_text(), re.M) if manifest.is_file() else None
    if not version or version[1] != dep["version"] or tree_hash(path) != dep["tree_sha256"]:
        raise SystemExit(f"Unmanaged, incomplete or modified component, left untouched: {path}")


def install(dest, cache, offline):
    dest.mkdir(exist_ok=True, parents=True)
    pending = {}
    for name, dep in LOCK["components"].items():
        if (dest / name).exists():
            verify(dest / name, dep)
        else:
            pending[name] = dep
    if pending:
        with TemporaryDirectory(dir=dest) as tmp:
            stage = Path(tmp)
            cache = cache or stage
            vendor = {k: d for k, d in pending.items() if "source" in d}
            if vendor:
                unpack_waveshare(archive(LOCK["waveshare"], cache, offline), stage, vendor)
            for name, dep in pending.items():
                if name not in vendor:
                    with zipfile.ZipFile(archive(dep, cache, offline)) as src:
                        src.extractall(stage / name)
                verify(stage / name, dep)
            for name in pending:
                (stage / name).rename(dest / name)
    print(f"Verified {len(LOCK['components'])} components in {dest}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cache", type=Path, help="directory for verified source archives")
    parser.add_argument("--offline", action="store_true", help="never access the network")
    parser.add_argument("--dest", default=ROOT / "components", type=Path)
    args = parser.parse_args()
    install(args.dest, args.cache, args.offline)
