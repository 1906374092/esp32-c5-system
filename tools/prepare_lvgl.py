"""Install LVGL into this checkout, using the pinned upstream release or an offline archive."""
import hashlib
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile
import urllib.request

VERSION = "9.6.0"
ARCHIVE_SHA256 = "b20ee3acc1bba13c62d854f9ebd62e4c51e0b443b1e0225892e86442defa84df"
ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / "components" / "lvgl"
URL = f"https://codeload.github.com/lvgl/lvgl/tar.gz/refs/tags/v{VERSION}"


def install():
    if DEST.exists():
        stamp = DEST / ".archive-sha256"
        if stamp.is_file() and stamp.read_text().strip() == ARCHIVE_SHA256:
            return
        raise SystemExit(f"Unmanaged or stale LVGL directory: {DEST}")
    DEST.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=DEST.parent) as tmp:
        if len(sys.argv) > 1:
            archive = Path(sys.argv[1])
        else:
            archive = Path(tmp) / "lvgl.tar.gz"
            with urllib.request.urlopen(URL, timeout=90) as src, archive.open('wb') as out:
                shutil.copyfileobj(src, out)
        with archive.open('rb') as src:
            if hashlib.file_digest(src, "sha256").hexdigest() != ARCHIVE_SHA256:
                raise SystemExit("LVGL archive checksum mismatch")
        with tarfile.open(archive, "r:gz") as tf:
            for m in tf:
                parts = Path(m.name).parts
                if len(parts) < 2 or parts[0] != f"lvgl-{VERSION}":
                    continue
                if len(parts) > 2 and parts[1] not in ("src", "include", "env_support", "configs"):
                    continue
                if m.isfile() or m.isdir():
                    tf.extract(m, tmp, filter='data')
        root = Path(tmp) / f"lvgl-{VERSION}"
        for sub in ("demos", "examples"):
            (root / sub).mkdir(exist_ok=True)
        (root / ".archive-sha256").write_text(ARCHIVE_SHA256 + "\n")
        root.rename(DEST)


if __name__ == "__main__":
    install()
