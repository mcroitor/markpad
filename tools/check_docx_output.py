"""Check the XML and relationships produced by the docx CTest."""
import argparse
from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZipFile


def require(value, message):
    if not value:
        raise ValueError(message)


def check(path, diagrams):
    ns = {
        "w": "http://schemas.openxmlformats.org/wordprocessingml/2006/main",
        "r": "http://schemas.openxmlformats.org/officeDocument/2006/relationships",
        "a": "http://schemas.openxmlformats.org/drawingml/2006/main",
        "wp": "http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing",
    }
    with ZipFile(path) as z:
        require(z.testzip() is None, "bad CRC")
        require(not any(n.startswith("docProps/") for n in z.namelist()), "personal metadata")
        doc = ET.fromstring(z.read("word/document.xml"))
        rels = ET.fromstring(z.read("word/_rels/document.xml.rels"))
        links = {entry.attrib["Id"]: entry for entry in rels}
        require(len(links) == len(rels), "duplicate relationship")
        for entry in rels:
            if entry.get("TargetMode") == "External":
                require(entry.get("Target") == "https://example.org/", "unexpected external link")
            else:
                require("word/" + entry.get("Target") in z.namelist(), "missing part")
        rows = doc.findall(".//w:tbl/w:tr", ns)
        require(len(rows) == 2 and all(len(row.findall("w:tc", ns)) == 2 for row in rows),
                "wrong grid")
        require(rows[0].find("w:trPr/w:tblHeader", ns) is not None, "missing header")
        require(len(doc.findall(".//w:numPr", ns)) == 2, "list paragraphs")
        require(doc.find(".//w:pBdr/w:left", ns) is not None, "alert border")
        require(doc.find(".//w:hyperlink", ns) is not None, "hyperlink")
        drawings = doc.findall(".//wp:docPr", ns)
        require(len({d.get("id") for d in drawings}) == len(drawings), "picture IDs")
        pictures = doc.findall(".//a:blip", ns)
        require(len(pictures) == (3 if diagrams else 2), "wrong image count")
        for image in pictures:
            target = links[image.get("{" + ns["r"] + "}embed")].get("Target")
            require(z.read("word/" + target).startswith(b"\x89PNG"), "invalid image")
        text = "".join(doc.itertext())
        require("Warning" in text and "[!WARNING]" not in text, "alert label")
        require(("flowchart LR" in text) != diagrams, "diagram fallback")
        print(path, "OK:", len(rows), "rows,", len(pictures), "pictures")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--without-merman", action="store_true")
    args = parser.parse_args()
    check(args.build / "export.docx", not args.without_merman)
