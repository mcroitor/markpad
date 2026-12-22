"""Exercise the native helper from an unpacked Markpad installation."""
import argparse
import base64
import json
import os
from pathlib import Path
import struct
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path, help="Windows program folder or Linux usr/")
    prefix = parser.parse_args().prefix.resolve()
    env = os.environ.copy()
    if sys.platform == "win32":
        program = prefix / "markpad-merman.exe"
        licenses = prefix / "licenses/merman"
        runtime = prefix / "merman_ffi.dll"
        env["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32")
    else:
        program = prefix / "bin/markpad-merman"
        licenses = prefix / "share/doc/markpad/merman"
        runtime = prefix / "lib/markpad/libmerman_ffi.so"
        env.pop("LD_LIBRARY_PATH", None)
    for path in (program, runtime, licenses / "fonts/OFL.txt",
                 licenses / "fonts/Cousine-Regular.ttf", licenses / "LICENSE-MIT",
                 licenses / "LICENSE-APACHE", licenses / "THIRD_PARTY_NOTICES.md"):
        if not path.is_file():
            raise FileNotFoundError(path)
    cases = Path(__file__).resolve().parents[1] / "fixtures/1.0.7/diagrams"
    for name in ("flow", "sequence", "class", "state", "er"):
        lines = (cases / f"{name}.md").read_text(encoding="utf-8").splitlines(True)
        request = dict(protocol=1, id=name, source="".join(lines[1:-1]),
                       scale=2, format="png", profile="screen", font="Cousine")
        reply = json.loads(subprocess.check_output(
            [program], cwd=prefix, env=env, timeout=10,
            input=json.dumps(request).encode()))
        if (reply.get("id") != name or reply.get("protocol") != 1 or
                reply.get("version") != "0.13.1" or reply.get("abi") != 4 or
                reply.get("format") != "png" or "error" in reply):
            raise RuntimeError(f"{name}: {reply.get('error', 'Unexpected response')}")
        png = base64.b64decode(reply["bytes"], validate=True)
        size = struct.unpack_from(">II", png, 16)
        if (not png.startswith(b"\x89PNG\r\n\x1a\n") or
                size != (reply["width"], reply["height"]) or min(size) <= 0):
            raise ValueError(f"{name}: invalid PNG")
        print(name, *size)


if __name__ == "__main__":
    main()
