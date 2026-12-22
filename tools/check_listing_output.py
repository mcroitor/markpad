"""Compare output_check captures of fixtures/1.0.5/pages.md (PyMuPDF)."""
import argparse
from pathlib import Path

import fitz


def positions(pdf, rgb):
    found = {}
    for page in pdf:
        for n in (1, 80, 160):
            hits = page.search_for(f"int x{n} = {n};")
            if not hits:
                continue
            assert len(hits) == 1 and n not in found, (pdf.name, n)
            box = hits[0]
            found[n] = (page.number, box.x0, box.y0)
            if rgb is None:
                continue
            box.x1 = box.x0 + 19
            pixels = page.get_pixmap(matrix=fitz.Matrix(4, 4), clip=box).samples
            inside = sum(max(abs(a - b) for a, b in zip(pixels[i:i+3], rgb)) <= 5
                         for i in range(0, len(pixels), 3))
            assert inside > 15, (pdf.name, n, "missing glyph color", rgb)
    assert set(found) == {1, 80, 160}, (pdf.name, found)
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "color", "mono"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--print", action="store_true", dest="printer")
    args = parser.parse_args()
    with fitz.open(args.baseline / "export-0.pdf") as pdf:
        reference = positions(pdf, None)
        pages = len(pdf)
    for folder, rgb in ((args.color, (0, 68, 86)), (args.mono, (0, 0, 0))):
        assert (folder / "anchors.tsv").read_bytes() == (args.baseline / "anchors.tsv").read_bytes()
        for kind in (["export", "print"] if args.printer else ["export"]):
            for zoom in range(3):
                with fitz.open(folder / f"{kind}-{zoom}.pdf") as pdf:
                    assert len(pdf) == pages, pdf.name
                    for n, (page, x, y) in positions(pdf, rgb).items():
                        p, left, top = reference[n]
                        assert page == p and max(abs(x-left), abs(y-top)) < 1, (pdf.name, n)
                    print(pdf.name, pages, "pages OK")


if __name__ == "__main__":
    main()
