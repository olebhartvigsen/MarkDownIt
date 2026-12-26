#!/usr/bin/env python3
"""Check that a generated Word file using a template is openable and content-safe."""

import sys
from pathlib import Path

from docx import Document


def fail(message):
    print("FAIL:", message)
    raise SystemExit(1)


if len(sys.argv) != 2:
    print("usage: check_docx_template.py FILE.docx")
    raise SystemExit(2)

path = Path(sys.argv[1])
try:
    document = Document(path)
except Exception as exc:
    fail("python-docx could not open %s: %s" % (path, exc))

text = "\n".join(paragraph.text for paragraph in document.paragraphs)
if "Generated body" not in text or "Generated text" not in text:
    fail("the generated Markdown body is missing")
if "Template body" in text or "Template text" in text:
    fail("template body text leaked into the exported document")
if not document.sections:
    fail("the exported document has no section")

print("OK: template export opens and keeps only the generated body")
