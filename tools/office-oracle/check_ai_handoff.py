#!/usr/bin/env python3
"""Check the realistic AI handoff exports with independent readers."""

from __future__ import annotations

import sys
from pathlib import Path

from docx import Document
from pypdf import PdfReader

EXPECTED_TEXT = [
    "Project brief",
    "option B",
    "$E = m c^2$",
    "Data must stay local.",
    "The customer needs a Word copy.",
    "Tuesday",
]


def normalized(text: str) -> str:
    return " ".join(text.split())


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def check_docx(path: Path) -> None:
    document = Document(path)
    paragraphs = normalized("\n".join(p.text for p in document.paragraphs))
    for expected in EXPECTED_TEXT:
        require(expected in paragraphs or expected == "$E = m c^2$" and "E = m c^2" in paragraphs,
                f"DOCX is missing {expected!r}")

    require(len(document.tables) == 1, "DOCX does not contain exactly one table")
    table = document.tables[0]
    rows = [[cell.text for cell in row.cells] for row in table.rows]
    require(rows == [["Option", "Cost", "Decision"],
                     ["A", "120", "Defer"],
                     ["B", "150", "Start"]],
            f"DOCX table changed shape or text: {rows!r}")

    relationship_targets = [rel.target_ref for rel in document.part.rels.values()]
    require("https://example.com/review" in relationship_targets,
            "DOCX is missing the review hyperlink")


def check_pdf(path: Path) -> None:
    reader = PdfReader(path)
    require(bool(reader.pages), "PDF has no pages")
    text = normalized("\n".join(page.extract_text() or "" for page in reader.pages))
    for expected in ["Project brief", "option B", "Option", "Cost", "Decision",
                    "A 120 Defer", "B 150 Start", "E = m c^2", "Tuesday"]:
        require(expected in text, f"PDF is missing {expected!r}")


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} AI_HANDOFF.docx AI_HANDOFF.pdf", file=sys.stderr)
        return 2
    check_docx(Path(sys.argv[1]))
    check_pdf(Path(sys.argv[2]))
    print("AI handoff exports contain the expected Word/PDF content.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
