"""Consistency checks for the assignment. Does not launch Markpad."""
from pathlib import Path
import json
import re
from itertools import product
root = Path(__file__).resolve().parents[1]
f = root / "fixtures"
spec = (root / "Markpad-1.0.6-task.ru.md").read_text(encoding="utf-8")
def check(ok, details):
    if not ok:
        raise ValueError(details)
def read(path):
    return json.loads(path.read_bytes())
def toggle(state, action):
    if action in state:
        return state.replace(action, "") or state
    if action == "M":
        return "M" + state
    return ("M" if "M" in state else "") + action
states = {"M", "C", "P", "MC", "MP"}
matrix = read(f / "views.json")
check(len(matrix) == 15, "transition count")
check({(t["before"], t["action"]) for t in matrix} == set(product(states, "MCP")), "coverage")
for t in matrix:
    orig = t["before"]
    s = toggle(orig, t["action"])
    check(s == t["after"] and s in states and list(s)==t["checked"], t)
    check(t["editable"]==s[0] and t["preview"]==(s[1:] or None), t)
    check("| " + " | ".join([orig]+[toggle(orig, a) for a in "MCP"]) + " |" in spec, orig)
for s in states:
    reached = {s}
    for _ in range(4):
        reached |= {toggle(r, a) for r in reached for a in "MCP"}
    check(reached == states, "reachability")
for p,n in zip("VESIMT",[8,6,5,5,6,12]):
    for i in range(1,n+1):
        check(f"{p}{i:02d}" in spec, (p,i))
cases = read(f / "mermaid/cases.json")
check(len(cases)==14 and {item["file"] for item in cases}=={p.name for p in (f/"mermaid").glob("*.md")}, "fixtures")
for item in cases:
    raw = (f/"mermaid"/item["file"]).read_text(encoding="utf-8")
    if item["kind"] is None:
        check(item["language"] is None and not item["eligible"],item)
        continue
    lines = raw.splitlines()
    if raw.startswith("> "):
        lines=[s[2:] for s in lines]
    if raw.startswith("- "):
        lines=[s[2:] for s in lines[2:]]
    m = re.fullmatch(r"(`{3,}|~{3,})(.*)",lines[0])
    delimiter=m[1]
    lang=m[2].strip().split()[0].lower()
    check(lang==item["language"],item)
    closed = lines[-1].startswith(delimiter) and set(lines[-1])==set(delimiter)
    body = "".join(s+"\n" for s in lines[1:(-1 if closed else None)])
    check(item["closed"]==closed and item["literal"]==body,item)
    check(item["kind"]==("mermaid" if lang=="mermaid" else "code"),item)
    check(item["eligible"]==bool(lang=="mermaid" and closed and body.strip()),item)
data=(f/"roundtrip.md").read_bytes()
check(data.startswith(b"\xef\xbb\xbf") and b"\r\n" in data and b"\n\n" in data and not data.endswith(b"\n"),"roundtrip")
scroll=(f/"scroll.md").read_text(encoding="utf-8")
check(scroll.count("<!-- pagebreak -->")==9 and scroll.count("line_100 ")==1,"scroll")
print("OK: 5 states, 15 transitions, 14 fence cases, scroll and byte fixtures. Markpad not run.")
