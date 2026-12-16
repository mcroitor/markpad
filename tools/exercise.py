"""Run a desktop exercise explicitly, with isolated output files."""
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
os.chdir(root)
os_name = "win" if sys.platform == "win32" else "linux"
folder = root / ".work" / ("capture-" + os_name)
folder.mkdir(exist_ok=True)
env = dict(os.environ, MARKPAD_SHOTS=str(folder), MARKPAD_BENCH="1",
           MARKPAD_CAPTURE=str(folder), QT_FORCE_STDERR_LOGGING="1")
if os_name == "win":
    env["PATH"] = r"C:\msys64\ucrt64\bin;" + env["PATH"]
exe = root / "build" / (os_name + "-Release")
if "bench" in sys.argv:
    subprocess.run([exe / "workflow", root / "fixtures"], env=env, check=True, timeout=240)
if "print" in sys.argv:
    prefix = [] if os_name == "win" else ["bash", "prototype/queue.sh"]
    subprocess.run([*prefix, exe / "output_check", ".work/fixtures/pages.md", folder],
                   env=env, check=True)
