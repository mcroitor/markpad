"""Compare Mermaid PDFs and embedded HTML from output_check (requires PyMuPDF)."""
import argparse
import base64
import os
from pathlib import Path
import re
import subprocess

import fitz


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    program = args.build / ("output_check.exe" if os.name == "nt" else "output_check")
    cases = Path(__file__).resolve().parents[1] / "fixtures/1.0.7/diagrams"
    for name in ("flow", "sequence", "class", "state", "er", "wide", "tall", "adjacent"):
        dest = args.destination / name
        subprocess.run([program, cases / (name + ".md"), dest], timeout=90, check=True)
        html = (dest / "export.html").read_text(encoding="utf-8")
        images = re.findall(r'<img alt="Mermaid diagram"[^>]*src="data:image/png;base64,([^"]+)"', html)
        if len(images) != (2 if name == "adjacent" else 1):
            raise ValueError(f"{name}: missing HTML diagram")
        for data in images:
            if not base64.b64decode(data, validate=True).startswith(b"\x89PNG\r\n\x1a\n"):
                raise ValueError(f"{name}: invalid embedded PNG")
        with fitz.open(dest / "P.pdf") as reference:
            if sum(len(page.get_images()) for page in reference) < len(images):
                raise ValueError(f"{name}: missing PDF image")
            for mode in ("MC", "MP"):
                with fitz.open(dest / (mode + ".pdf")) as actual:
                    if len(reference) != len(actual):
                        raise ValueError(f"{name}: page count differs in {mode}")
                    for i, page in enumerate(reference):
                        if page.get_pixmap().samples != actual[i].get_pixmap().samples:
                            raise ValueError(f"{name}: {mode} differs on page {i + 1}")
            print(name, len(reference), "pages,", len(images), "diagrams")


if __name__ == "__main__":
    main()
