#!/usr/bin/env python3
"""Validate a generated Word file using a template with Word-sensitive checks."""

import posixpath
import re
import sys
import zipfile
from pathlib import Path
from xml.etree import ElementTree as ET

from docx import Document

PKG_RELS = "http://schemas.openxmlformats.org/package/2006/relationships"
WORD_REL = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
WORD_MAIN = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
NS = {"w": WORD_MAIN, "r": WORD_REL}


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

with zipfile.ZipFile(path) as package:
    names = set(package.namelist())
    parsed = {}
    for name in names:
        if not name.endswith((".xml", ".rels")):
            continue
        try:
            parsed[name] = ET.fromstring(package.read(name))
        except Exception as exc:
            fail("%s is not valid XML: %s" % (name, exc))

    if "word/document.xml" not in names or "word/_rels/document.xml.rels" not in names:
        fail("the main document or its relationship part is missing")

    # Every internal relationship must reach a part in this package. This catches
    # copied header/footer and numbering dependencies that unzip/python-docx can
    # otherwise tolerate while Word repairs the file.
    for owner in names:
        if not owner.endswith((".xml", ".rels")):
            continue
        rel_name = posixpath.join(
            posixpath.dirname(owner), "_rels", posixpath.basename(owner) + ".rels"
        )
        if rel_name not in parsed:
            continue
        for relationship in parsed[rel_name]:
            if relationship.get("TargetMode") == "External":
                continue
            target = relationship.get("Target", "")
            resolved = (
                target.lstrip("/") if target.startswith("/") else
                posixpath.normpath(posixpath.join(posixpath.dirname(owner), target))
            )
            if resolved not in names:
                fail("%s has a missing relationship target %s" %
                     (rel_name, resolved))

        rel_ids = {rel.get("Id") for rel in ET.fromstring(
            package.read(rel_name))} if rel_name in parsed else set()
        owner_xml = parsed.get(owner)
        if owner_xml is not None:
            for node in owner_xml.iter():
                for attribute, value in node.attrib.items():
                    if attribute.startswith("{%s}" % WORD_REL) and value.startswith("rId"):
                        if value not in rel_ids:
                            fail("%s refers to missing relationship %s" %
                                 (owner, value))

    document_xml = parsed["word/document.xml"]
    document_rels = parsed["word/_rels/document.xml.rels"]
    document_rel_ids = {rel.get("Id") for rel in document_rels}
    for ref in document_xml.findall(".//{%s}headerReference" % WORD_MAIN) + \
               document_xml.findall(".//{%s}footerReference" % WORD_MAIN):
        rel_id = ref.get("{%s}id" % WORD_REL)
        if not rel_id or rel_id not in document_rel_ids:
            fail("the section refers to missing relationship %r" % rel_id)

    settings = parsed.get("word/settings.xml")
    if settings is not None:
        for setting_name, part_name, definition_name in (
            ("footnote", "word/footnotes.xml", "footnote"),
            ("endnote", "word/endnotes.xml", "endnote"),
        ):
            refs = {
                node.get("{%s}id" % WORD_MAIN)
                for node in settings.findall(
                    ".//{%s}%s" % (WORD_MAIN, setting_name)
                )
            }
            if refs:
                part = parsed.get(part_name)
                if part is None:
                    fail("settings references %s values but %s is missing" %
                         (setting_name, part_name))
                definitions = {
                    node.get("{%s}id" % WORD_MAIN)
                    for node in part.findall("{%s}%s" %
                                            (WORD_MAIN, definition_name))
                }
                missing = sorted(refs - definitions)
                if missing:
                    fail("settings references missing %s ids: %s" %
                         (setting_name, ", ".join(missing)))

    numbering = parsed.get("word/numbering.xml")
    if numbering is not None:
        number_ids = {
            node.get("{%s}numId" % WORD_MAIN)
            for node in numbering.findall("{%s}num" % WORD_MAIN)
        }
        refs = set()
        for part in (document_xml, parsed.get("word/styles.xml")):
            if part is None:
                continue
            for node in part.findall(".//{%s}numId" % WORD_MAIN):
                value = node.get("{%s}val" % WORD_MAIN)
                if value and value != "0":
                    refs.add(value)
        missing = sorted(refs - number_ids)
        if missing:
            fail("body or styles refer to missing list numbering: %s" %
                 ", ".join(missing))

    content_types = parsed["[Content_Types].xml"]
    defaults = {entry.get("Extension"): entry.get("ContentType")
                for entry in content_types if entry.tag.endswith("Default")}
    overrides = {entry.get("PartName"): entry.get("ContentType")
                 for entry in content_types if entry.tag.endswith("Override")}
    for name in names:
        if name in ("[Content_Types].xml", "_rels/.rels") or name.endswith(".rels"):
            continue
        extension = name.rsplit(".", 1)[-1] if "." in name else ""
        if extension not in defaults and "/" + name not in overrides:
            fail("%s has no OPC content type" % name)

print("OK: template export opens and its Word relationships are complete")
