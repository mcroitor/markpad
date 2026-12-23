"""Check the supplied Markpad 1.0.8 fixture package. This does not run Markpad."""
import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

root = Path(__file__).resolve().parents[1] / "fixtures" / "1.0.8"
data = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--pandoc", action="store_true", help="cross-check portable examples via Pandoc with GFM alerts")
parser.add_argument("--actual", type=Path, help="compare <name>.out.md files saved by a Markpad test harness")
args = parser.parse_args()

def check(ok, msg):
    if not ok:
        raise SystemExit("FAIL: " + msg)

def raw(name):
    return (root / name).read_bytes()

def blocks(src, fmt):
    return json.loads(subprocess.check_output(
        ["pandoc", "-f", fmt, "-t", "json"], input=src))["blocks"]

names = [c["file"] for c in data["cases"]]
names += [c["name"] + "." + ext + ".md" for c in data["operations"] for ext in ("in", "out")]
check(len(names) == len(set(names)), "duplicate paths")
check(set(names) == set(data["sha256"]) == {p.name for p in root.glob("*.md")}, "inventory")
for name in names:
    check(hashlib.sha256(raw(name)).hexdigest() == data["sha256"][name], name + " checksum")
    raw(name).decode("utf-8-sig")
kinds = {"NOTE", "TIP", "IMPORTANT", "WARNING", "CAUTION"}
portable = 0
for c in data["cases"]:
    name = c["file"]
    src = raw(name)
    lines = src.decode("utf-8-sig").splitlines()
    prev = 0
    for alert in c["alerts"]:
        a, b, k = alert["line"], alert["end"], alert["kind"]
        check(k in kinds and prev < a <= b <= len(lines), name + " range")
        check(re.fullmatch(r" {0,3}> {0,4}\[!" + k + r"\][ \t]*", lines[a-1], re.I | re.ASCII), name + " marker")
        prev = b
    if args.pandoc and c["portable"]:
        quotes = [x for x in blocks(src, "gfm-alerts") if x["t"] == "BlockQuote"]
        check(len(quotes) >= len(c["alerts"]), name + " outer quotes")
        got = [x["c"][0][1][0].upper() for x in blocks(src, "gfm+alerts") if x["t"] == "Div" and x["c"][0][1]]
        check(got == [a["kind"] for a in c["alerts"]], name + " pandoc: " + str(got))
        portable += 1
for op in data["operations"]:
    n = op["name"]
    before = raw(n + ".in.md")
    expected = raw(n + ".out.md")
    check(1 <= op["fromLine"] <= op["toLine"] <= len(before.splitlines()), n + " selection")
    check((before == expected) == (n in ("noop", "refuse", "format")), n + " change")
    if args.actual:
        f = args.actual / (n + ".out.md")
        check(f.is_file() and f.read_bytes() == expected, str(f))
print("OK: %d cases, %d operations, %d Markdown files" % (len(data["cases"]), len(data["operations"]), len(names)))
if args.pandoc:
    print("Pandoc cross-check: %d portable cases" % portable)
if args.actual:
    print("Compared supplied output files against expected bytes.")
