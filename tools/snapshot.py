"""Identify the complete Markpad review inputs, excluding transient build files."""
import hashlib
from pathlib import Path

root = Path(__file__).resolve().parents[1]
files = [p for p in root.iterdir() if p.is_file() and
         (p.suffix in (".md", ".cmd") or p.name in (".gitignore", "CMakeLists.txt"))]
for directory in ("fixtures", "src", "tests", "prototype", "tools"):
    files.extend(p for p in (root / directory).rglob("*")
                 if p.is_file() and "__pycache__" not in p.parts)
lines = [hashlib.sha256(p.read_bytes()).hexdigest() + "  " +
         p.relative_to(root).as_posix() for p in sorted(files, key=lambda x: x.as_posix())]
manifest = ("\n".join(lines) + "\n").encode()
print(hashlib.sha256(manifest).hexdigest(), len(lines), "files")
if __name__ == "__main__":
    import sys
    if "--save" in sys.argv:
        (root / ".work").mkdir(exist_ok=True)
        (root / ".work" / "snapshot.sha256").write_bytes(manifest)
