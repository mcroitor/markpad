"""Read the real PDFs and queue captures from tools/exercise.py print."""
from pathlib import Path
from contextlib import nullcontext
import sys
import re

import fitz
import numpy as np
from PIL import Image


def extent(image):
    y, x = np.nonzero(image < 170)
    return np.array([x.min(), y.min(), x.max(), y.max()]) / 2


def interior(mask):
    """Separate the text bands, ignoring long vertical table rules."""
    mask = mask.copy()
    mask[:, mask.sum(axis=0) > mask.shape[0] * 0.65] = False
    y = np.flatnonzero(mask.any(axis=1))
    cuts = np.flatnonzero(np.diff(y) > 6) + 1
    for band in np.split(y, cuts):
        if not band.size:
            continue
        x = np.flatnonzero(mask[band].any(axis=0))
        yield x[0], band[0], x[-1], band[-1]


def line_error(reference, actual):
    a = np.array(list(interior(reference < 170)))
    b = np.array(list(interior(actual < 170)))
    if a.shape != b.shape:
        return float("inf")
    return float(np.max(np.abs(a-b))) / 2


def object_error(reference, actual, rect):
    """Measure local ink displacement within a formula's layout cell at 144 dpi."""
    left, top, right, bottom = np.rint(np.array(rect) * 2).astype(int)
    # The fixtures place every formula between spaces. Limit the measurement
    # to its own ink, so adjacent words cannot hide a shifted expression.
    target = 255.0 - reference[top:bottom, left:right].astype(float)
    if target.size == 0 or target.max() < 85:
        return float("inf")
    best = (float("inf"), float("inf"))
    for dy in range(-6, 7):
        for dx in range(-6, 7):
            sample = actual[top+dy:bottom+dy, left+dx:right+dx]
            if sample.shape != target.shape:
                continue
            loss = np.mean((target - (255.0 - sample))**2)
            best = min(best, (loss, max(abs(dx), abs(dy)) / 2))
    # Missing or unrelated ink must not count as a match at zero offset.
    if best[0] >= np.mean(target**2) * 0.8:
        return float("inf")
    return best[1]


def inspect(folder, pdf_only=False, math=False):
    errors = []
    objects = {}
    for row in (folder / 'formulas.tsv').read_text().splitlines():
        page, *rect = row.split('\t')
        objects.setdefault(int(page), []).append(tuple(map(float,rect)))
    count = sum(map(len, objects.values()))
    if math and count != 7:
        raise ValueError('Expected 7 rendered formulas in math-output.md')
    if not math and count != 88:
        raise ValueError('Expected 80 inline and 8 display formulas in pages.md')
    max_shift=0
    for index in range(3):
        queue = nullcontext() if pdf_only else fitz.open(folder / f"print-{index}.pdf")
        with fitz.open(folder / f"export-{index}.pdf") as pdf, queue as capture:
            print(index, len(pdf), "PDF pages,", "print not checked" if pdf_only else f"{len(capture)} queue pages")
            if not pdf_only:
                assert len(pdf) == len(capture)
            if not set(objects).issubset(range(len(pdf))):
                raise ValueError('Formula map points outside the output')
            text = "".join(page.get_text() for page in pdf)
            if math:
                assert len(pdf) == 3 and set(objects) == {1, 2}
                assert re.search(r"Operators\s+2\s+Captions\s+3", pdf[0].get_text())
                assert "$a^$" in text
            for prefix, maximum in ([] if math else [("A", 80), ("R", 90), ("L", 100)]):
                matches = re.findall(prefix + r"\d{3}", text)
                # The introduction also names the first and last A markers.
                if prefix == "A":
                    matches = matches[2:]
                if matches != [f"{prefix}{i:03}" for i in range(1, maximum+1)]:
                    errors.append((index, prefix, len(matches), matches[:4], matches[-4:]))
            assert "END-OF-DOCUMENT" in text
            assert "UNSAVED-REVISION" in text
            for i in range(len(pdf)):
                ref = np.array(Image.open(folder / f"map-{index}-{i}.png").convert("L"))
                if index == 0 and i == min(objects):
                    # Negative control: shift one inline formula by 2 pt while
                    # keeping the surrounding text and page edges unchanged.
                    rect = objects[i][0]
                    x, y, right, bottom = np.rint(np.array(rect)*2).astype(int)
                    shifted = ref.copy()
                    shifted[y:bottom, x:right] = 255
                    shifted[y:bottom, x+4:right+4] = ref[y:bottom, x:right]
                    if object_error(ref, shifted, rect) != 2:
                        raise ValueError('Internal 2 pt displacement was not detected')
                pages = [("export", pdf[i])]
                if not pdf_only:
                    pages.append(("queue", capture[i]))
                for name, page in pages:
                    raw = page.get_pixmap(dpi=144, colorspace=fitz.csGRAY)
                    img = np.frombuffer(raw.samples, np.uint8).reshape(raw.height, raw.width)
                    delta = max(abs(extent(ref) - extent(img)).max(),line_error(ref,img))
                    if delta > 1:
                        errors.append((name, index, i+1, float(delta)))
                    for rect in objects.get(i, []):
                        shift=object_error(ref,img,rect)
                        max_shift=max(shift,max_shift)
                        if shift>1:
                            errors.append((name,index,i+1,'formula',rect,shift))
    print('Maximum formula displacement (pt):',max_shift)
    print("Deviations:", errors[:20])
    return not errors


if __name__ == "__main__":
    sys.exit(0 if inspect(Path(sys.argv[1]), "--pdf-only" in sys.argv,
                          "--math" in sys.argv) else 1)
