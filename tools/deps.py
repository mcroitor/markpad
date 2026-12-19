"""Build pinned local checkouts with the active compiler. No network access."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1] / ".work"
os_name = "win" if sys.platform == "win32" else "linux"
pins = {
    "cmark": ("587a12bb54d95ac37241377e6ddc93ea0e45439b",
              ["-DCMAKE_POLICY_VERSION_MINIMUM=3.5", "-DCMARK_TESTS=OFF", "-DCMARK_SHARED=OFF"]),
    # Tag 1.0.6 still defaults to package version 1.0.5 upstream.
    "texrender": ("6db838b8ddc121c40bdf4f2de6ada83a2c324f26",
                  ["-DTEXRENDER_VERSION=1.0.6", "-DBUILD_TESTING=OFF",
                   *(["-DBUILD_SHARED_LIBS=ON", "-DCMAKE_SHARED_LINKER_FLAGS=-static"]
                     if os_name == "win" else ["-DBUILD_SHARED_LIBS=OFF"])]),
}
for name in sys.argv[1:] or pins:
    pin, options = pins[name]
    src = root / name
    # The checkout may be shared with WSL; use the actual commit and tree.
    if subprocess.check_output(["git", "-C", src, "rev-parse", "HEAD"],
                               text=True).strip() != pin:
        sys.exit("Unexpected revision: " + name)
    build = root / (name[0] + os_name)
    subprocess.run(["cmake", "-S", src, "-B", build, "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=Release", "--install-prefix",
                    root / os_name, *options], check=True)
    subprocess.run(["cmake", "--build", build, "--target", "install", "-j", "4"], check=True)
