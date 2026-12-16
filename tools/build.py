"""Configure, build and run CTest in a platform-specific directory."""
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
target = "win" if sys.platform == "win32" else "linux"
config = sys.argv[1] if len(sys.argv) > 1 else "Release"
build = root / "build" / (target + "-" + config)
if target == "win":
    os.environ["PATH"] = r"C:\msys64\ucrt64\bin;" + os.environ["PATH"]
if not (build / "build.ninja").exists():
    subprocess.run(["cmake", "-S", root, "-B", build, "-G", "Ninja",
                    "-DCMAKE_BUILD_TYPE=" + config,
                    "-DCMAKE_PREFIX_PATH=" + str(root / ".work" / target)], check=True)
subprocess.run(["cmake", "--build", build, "-j", "3", *sys.argv[2:]], check=True)
subprocess.run(["ctest", "--test-dir", build, "--no-tests=error",
                "--output-on-failure"], check=True)
