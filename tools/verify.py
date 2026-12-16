"""Verify one host against a frozen manifest without modifying its sources."""
import os
import hashlib
from pathlib import Path
import subprocess
import sys
import snapshot

root = snapshot.root
os.chdir(root)
host = "win" if sys.platform == "win32" else "linux"
manifest = root / ".work" / "snapshot.sha256"
if snapshot.manifest != manifest.read_bytes():
    sys.exit("Snapshot differs before verification")
for config in ("Debug", "Release"):
    log = root / ".work" / f"{host}-{config}.log"
    with log.open("w") as f:
        p = subprocess.run([sys.executable, "tools/build.py", config], stdout=f,
                           stderr=subprocess.STDOUT)
    report = log.read_text(errors="replace").splitlines()
    print(host, config, p.returncode, log)
    print("\n".join(report[-8:] if not p.returncode else report[-35:]))
    if p.returncode:
        sys.exit(p.returncode)
if subprocess.check_output([sys.executable, "tools/snapshot.py"]).split()[0] != \
        hashlib.sha256(snapshot.manifest).hexdigest().encode():
    sys.exit("Snapshot differs after verification")
