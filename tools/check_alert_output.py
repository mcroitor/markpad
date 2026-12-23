"""Check searchable alert text and page decorations after CTest (PyMuPDF)."""
import argparse
from pathlib import Path
import re

import fitz


def check(folder, suffix):
    showcase = folder / f"showcase{suffix}.pdf"
    labels = ["Note", "Tip", "Important", "Warning", "Caution"]
    with fitz.open(showcase) as doc:
        spans = [span for page in doc for block in page.get_text("dict")["blocks"]
                 for line in block.get("lines", []) for span in line["spans"]
                 if span["text"].strip() in labels]
        if [s["text"].strip() for s in spans] != labels:
            raise ValueError(f"{showcase}: missing or repeated labels")
        colors = {s["color"] for s in spans}
        if (suffix and colors != {0}) or (not suffix and len(colors) != 5):
            raise ValueError(f"{showcase}: unexpected title colors {colors}")
        icons = [d for page in doc for d in page.get_drawings()
                 if 65 < d["rect"].x0 < 80 and 6 < d["rect"].height < 15]
        if len(icons) != 5:
            raise ValueError(f"{showcase}: expected five vector icons")

    long = folder / f"long{suffix}.pdf"
    with fitz.open(long) as doc:
        text = "".join(page.get_text() for page in doc)
        rows = re.findall(r"Строка\s+(\d{3})\.", text)
        if text.count("Warning") != 1 or list(map(int, rows)) != list(range(1, 161)):
            raise ValueError(f"{long}: lost, reordered or repeated text")
        for page in doc:
            # Inspect actual ink after clipping at the A4 margins (20 mm).
            image = page.get_pixmap(clip=fitz.Rect(57, 0, 60, page.rect.height))
            ink = [y for y in range(image.height) if min(image.pixel(1, y)) < 180]
            if not ink or min(ink) < 56 or max(ink) >= image.height - 56:
                raise ValueError(f"{long} page {page.number + 1}: missing or unclipped bar")
            end = page.search_for("Конец документа")
            # The next paragraph starts at the same x coordinate as the bar.
            if end and any(shape["rect"].y1 >= end[0].y0
                           for shape in page.get_drawings()
                           if abs(shape["rect"].x0 - 57) < 1 and shape["rect"].width < 4):
                raise ValueError(f"{long}: bar extends beyond the alert")
        print(long, len(doc), "pages, 160 rows, one Warning")
        return len(doc)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--print", action="store_true", help="also check native print captures")
    args = parser.parse_args()
    variants = ["", "-mono"] + (["-print"] if args.print else [])
    if len({check(args.build / "alert-pagination", v) for v in variants}) != 1:
        raise SystemExit("Different page counts for the same document")
