"""Install the pinned native Standard SDK under .work (build time only)."""
import hashlib
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1] / ".work"
root.mkdir(exist_ok=True)
if sys.platform == "win32":
    target = "pc-windows-msvc.zip"
    digest = "7632bbac81a254f268086a00f7e17098853678430645a4e958e7bd491d0a6c98"
    dest = root / "merman-win"
    archive = root / "merman.zip"
elif sys.platform.startswith("linux"):
    target = "unknown-linux-gnu.tar.xz"
    digest = "d3d099e6932117dd7edaa190c16c89f8349ee874ac40745b50917fe93fc7f6c8"
    dest = root / "merman-linux"
    archive = root / "merman.tar.xz"
else:
    sys.exit("Unsupported Merman platform")
url = ("https://github.com/Latias94/merman/releases/download/v0.13.1/"
       "merman-sdk-native-standard-x86_64-" + target)
if not archive.exists() or hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
    subprocess.run(["curl", "-fsSL", "--retry", "3", url, "-o", archive], check=True)
if hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
    sys.exit("Merman archive checksum mismatch")
dest.mkdir(exist_ok=True)
subprocess.run(["tar", "-xf", archive, "-C", dest] +
               ([] if sys.platform == "win32" else ["--strip-components=1"]), check=True)
print(dest)
