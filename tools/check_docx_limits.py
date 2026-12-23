"""Exercise DOCX package boundaries using the built docx_check --inspect."""
import os
import struct
import zlib
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile, ZIP_STORED, ZIP_DEFLATED


def main():
    build = Path(sys.argv[1]).resolve()
    program = build / ("docx_check.exe" if os.name == "nt" else "docx_check")
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_FORCE_STDERR_LOGGING="1")
    mib = 1024 * 1024
    with ZipFile(build / "basic.expected.docx") as doc:
        base = {name: doc.read(name) for name in doc.namelist()}

    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "check.docx"

        def inspect(label, valid, warning=None):
            p = subprocess.run([program, "--inspect", path], env=env,
                               capture_output=True, timeout=120)
            if p.returncode != (0 if valid else 1) or (
                    warning is not None and (b"I-IMAGE" in p.stderr) != warning):
                raise RuntimeError((label, p.returncode, p.stderr[:512]))
            print("OK", label)

        def create(parts, compression=ZIP_DEFLATED):
            with ZipFile(path, "w", compression=compression, compresslevel=1) as z:
                for name, data in base.items():
                    z.writestr(name, data)
                for name, data in parts:
                    z.writestr(name, data)

        path.write_bytes(b"not a ZIP")
        inspect("invalid ZIP", False)
        create([])
        path.write_bytes(path.read_bytes()[:-12])
        inspect("truncated central directory", False)
        rels = "_rels/.rels"
        original = base[rels]
        base[rels] = original.replace(
            b"http://schemas.openxmlformats.org/officeDocument/2006/relationships",
            b"http://purl.oclc.org/ooxml/officeDocument/relationships")
        create([])
        inspect("Strict OOXML", False)
        base[rels] = original
        original = base["[Content_Types].xml"]
        base["[Content_Types].xml"] = original.replace(
            b"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml",
            b"application/vnd.ms-word.document.macroEnabled.main+xml")
        create([])
        inspect("macro content type", False)
        base["[Content_Types].xml"] = original

        for extra in (0, 1):
            create([("pad", b"")], ZIP_STORED)
            length = 100 * mib - path.stat().st_size + extra
            create([("pad", bytes(length))], ZIP_STORED)
            inspect(f"100 MiB + {extra}", not extra)
            create((str(i), b"") for i in range(4096 - len(base) + extra))
            inspect(f"{4096 + extra} entries", not extra)
            create([("extra.xml", b"<a/>" + b" " * (32 * mib - 4 + extra))])
            inspect(f"32 MiB XML + {extra}", not extra)
            depth = 128 + extra
            create([("extra.xml", b"<a>" * depth + b"</a>" * depth)])
            inspect(f"depth {depth}", not extra)
            remaining = 256 * mib - sum(map(len, base.values())) + extra
            create((str(i), bytes(min(16 * mib, remaining - i)))
                   for i in range(0, remaining, 16 * mib))
            inspect(f"256 MiB + {extra}", not extra)

        fixture = Path(__file__).resolve().parents[1] / "fixtures/1.0.9/image.docx"
        with ZipFile(fixture) as doc:
            base = {name: doc.read(name) for name in doc.namelist()}

        def chunk(kind, payload):
            return (struct.pack(">I", len(payload)) + kind + payload +
                    struct.pack(">I", zlib.crc32(kind + payload)))

        for width in (8000, 8001):
            header = struct.pack(">IIBBBBB", width, 4000, 8, 0, 0, 0, 0)
            base["word/media/image1.png"] = (
                b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                chunk(b"IDAT", zlib.compress(bytes((width + 1) * 4000))) +
                chunk(b"IEND", b""))
            create([])
            inspect(f"{width} x 4000 pixels", True, width > 8000)
        rels = "word/_rels/document.xml.rels"
        base[rels] = base[rels].replace(
            b'Target="media/image1.png"',
            b'TargetMode="External" Target="https://example.invalid/photo.png"')
        create([])
        inspect("external picture", True, True)


if __name__ == "__main__":
    main()
