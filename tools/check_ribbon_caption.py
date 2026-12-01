#!/usr/bin/env python3
"""Measure the ribbon's tab captions in the Windows QA captures.

The ribbon is the native Windows Ribbon framework (uiribbon.dll), so the
tab captions are pixels nobody in this repository draws. The one thing
that has gone wrong before is the caption of the *selected* document tab
reading like a disabled label in dark mode, because the framework draws
that caption from its own selected-tab entry rather than from the text
colour the other tabs use.

This check turns that reading into a number. It finds the tab row by the
File tab's blue block, takes the first two captions after it (Home and
Format in the QA walk, where Home is the tab the walk leaves selected),
and compares the selected caption's ink with the other caption's ink.
Dark mode: the selected caption must be at least as bright as the other
one. Light mode: at least as dark. A change in either reads as a diff in
the printed table rather than as an opinion.

Only the Windows capture set carries a ribbon; the mac window wears a
native toolbar, so there is no counterpart to compare against.

Usage:
    python3 tools/check_ribbon_caption.py <dir with dark.png and doc.png>
"""

import sys
from collections import Counter

try:
    from PIL import Image
except ImportError:  # pragma: no cover - CI installs pillow
    print("check_ribbon_caption: pillow is required (pip install pillow)")
    sys.exit(2)

# Ink tolerance, in 8-bit luminance. The framework's enabled ink and its
# disabled ink are about 55 apart on the Windows runner (#efefef against
# #b8b8b8), so 8 catches a fallback to the disabled entry without
# failing on antialiasing.
INK_TOLERANCE = 8

# A caption column must differ from the strip by at least this much. The
# threshold is high on purpose: it keeps the selected tab's card (a step
# of about 40 from the strip) out of the caption's column run, so a
# caption is measured on its glyphs and not on its background.
INK_THRESHOLD = 100


def luminance(rgb):
    r, g, b = rgb[:3]
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def is_file_blue(rgb):
    r, g, b = rgb[:3]
    return b > 150 and b - r > 100 and 40 <= g <= 210


def find_tab_row(image):
    """Return (x0, x1, y0, y1) of the File tab's blue block.

    The File tab is a solid blue block that touches the left edge of the
    window, so the first tall run of blue down the column just inside
    that edge is the tab row. Scanning a column rather than the whole
    top-left corner keeps blue text in the document out of the answer.
    """
    width, height = image.size
    # Column 20 sits inside the File tab and clear of the window's own
    # left border, which is the same blue down the whole capture.
    column = 20
    rows = [y for y in range(min(height, 240))
            if is_file_blue(image.getpixel((column, y)))]
    if not rows:
        raise SystemExit("check_ribbon_caption: no File tab found in the "
                         "top left of the capture")
    # The first contiguous run of at least ten rows is the tab row.
    start = rows[0]
    end = start
    for y in rows[1:]:
        if y == end + 1:
            end = y
        elif end - start + 1 >= 10:
            break
        else:
            start, end = y, y
    if end - start + 1 < 10:
        raise SystemExit("check_ribbon_caption: the File tab's blue block "
                         "is too short to be the tab row")
    # The window's own left border is the same blue, with a one pixel
    # separator inside it, so the File block is measured from x=12 on.
    # The row is taken near the top of the tab so the File caption's own
    # glyphs cannot cut the run short.
    row = min(end - 1, start + 2)
    x = 12
    while x < width and not is_file_blue(image.getpixel((x, row))):
        x += 1
    right = x
    while right < width and is_file_blue(image.getpixel((right, row))):
        right += 1
    return 0, right - 1, start, end


def band_pixels(image, box):
    x0, x1, y0, y1 = box
    return [image.getpixel((x, y))
            for y in range(y0, y1 + 1)
            for x in range(x0, x1 + 1)]


def strip_colour(image, box, after_x, span=340):
    """The tab strip's own colour: the most common pixel in the band."""
    x0, x1, y0, y1 = box
    width, _ = image.size
    right = min(width, after_x + span)
    pixels = [image.getpixel((x, y))
              for y in range(y0, y1 + 1)
              for x in range(after_x, right)]
    if not pixels:
        raise SystemExit("check_ribbon_caption: the tab row is empty")
    return Counter(pixels).most_common(1)[0][0]


def distance(a, b):
    return max(abs(a[0] - b[0]), abs(a[1] - b[1]), abs(a[2] - b[2]))


def caption_runs(image, box, strip, start_x, span=340):
    """Column runs in the tab row that carry ink, left to right."""
    x0, x1, y0, y1 = box
    width, _ = image.size
    right = min(width, start_x + span)
    column_ink = []
    for x in range(start_x, right):
        ink = 0
        for y in range(y0, y1 + 1):
            ink = max(ink, distance(image.getpixel((x, y)), strip))
        column_ink.append((x, ink))

    runs, run = [], []
    for x, ink in column_ink:
        if ink >= INK_THRESHOLD:
            run.append(x)
        elif run:
            runs.append(run)
            run = []
    if run:
        runs.append(run)

    # A glyph gap is a few columns wide; merge runs across it so one
    # caption is one run even when a thin stroke dips below the
    # threshold.
    merged = []
    for run in runs:
        if merged and run[0] - merged[-1][-1] <= 6:
            merged[-1].extend(run)
        else:
            merged.append(list(run))

    captions = []
    for run in merged:
        if 12 <= len(run) <= 90:
            captions.append((run[0], run[-1]))
    return captions


def caption_ink(image, box, strip, run, dark):
    """The caption's ink as a luminance and its neutral hex.

    ClearType paints a glyph with coloured subpixel fringes, so the mean
    RGB of the glyph is not the ink. What the eye reads is brightness:
    the brightest pixels of a caption on a dark strip, the darkest of
    one on a light strip.
    """
    x0, x1, y0, y1 = box
    strip_lum = luminance(strip)
    values = []
    for y in range(y0, y1 + 1):
        for x in range(run[0], run[1] + 1):
            pixel = image.getpixel((x, y))
            if distance(pixel, strip) >= INK_THRESHOLD:
                values.append(luminance(pixel))
    if not values:
        raise SystemExit("check_ribbon_caption: a caption column run has no "
                         "ink")
    ink_lum = max(values) if strip_lum < 128 else min(values)
    level = max(0, min(255, round(ink_lum)))
    return ink_lum, (level, level, level)


def measure(path, dark):
    image = Image.open(path).convert("RGB")
    box = find_tab_row(image)
    strip = strip_colour(image, box, box[1] + 6)
    runs = caption_runs(image, box, strip, box[1] + 6)
    if len(runs) < 2:
        raise SystemExit(
            "check_ribbon_caption: %s: found %d tab captions after the "
            "File tab, expected at least 2 (Home and Format)"
            % (path, len(runs)))
    selected, other = runs[0], runs[1]
    # Second pass: the strip's own colour is the band to the right of the
    # last caption, which is background whichever tab is selected.
    strip = strip_colour(image, (other[1] + 2, other[1] + 122, box[2], box[3]),
                         other[1] + 2)
    return {
        "path": path,
        "row": box,
        "strip": strip,
        "selected": (selected, caption_ink(image, box, strip, selected, dark)),
        "other": (other, caption_ink(image, box, strip, other, dark)),
    }


def hex_of(rgb):
    return "#%02x%02x%02x" % tuple(rgb[:3])


def check(path, dark):
    result = measure(path, dark)
    strip_lum = luminance(result["strip"])
    selected_rgb = result["selected"][1][1]
    other_rgb = result["other"][1][1]
    selected_lum = result["selected"][1][0]
    other_lum = result["other"][1][0]
    print("%s: %s" % ("dark " if dark else "light", path))
    print("  tab row: y %d..%d, File tab to x=%d, strip %s"
          % (result["row"][2], result["row"][3], result["row"][1],
             hex_of(result["strip"])))
    print("  selected tab caption (x %d..%d): %s  luminance %.1f"
          % (result["selected"][0][0], result["selected"][0][1],
             hex_of(selected_rgb), selected_lum))
    print("  next tab caption     (x %d..%d): %s  luminance %.1f"
          % (result["other"][0][0], result["other"][0][1],
             hex_of(other_rgb), other_lum))

    if dark:
        ok = selected_lum >= other_lum - INK_TOLERANCE
        rule = ("the selected tab's caption is at least as bright as the "
                "next tab's caption in dark mode")
    else:
        ok = selected_lum <= other_lum + INK_TOLERANCE
        rule = ("the selected tab's caption is at least as dark as the "
                "next tab's caption in light mode")
    print("  rule: %s" % rule)
    print("  verdict: %s (delta %+.1f, tolerance %d)"
          % ("ok" if ok else "FAIL", selected_lum - other_lum, INK_TOLERANCE))
    return ok, strip_lum


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip().splitlines()[-1])
        return 2
    directory = argv[1]
    ok = True
    for name, dark in (("dark.png", True), ("doc.png", False)):
        path = "%s/%s" % (directory.rstrip("/"), name)
        try:
            passed, _ = check(path, dark)
        except FileNotFoundError:
            print("check_ribbon_caption: %s is missing" % path)
            return 2
        ok = ok and passed
    if not ok:
        print("check_ribbon_caption: the selected tab's caption reads like "
              "a disabled label; see references/night-mode-reference.md, "
              "the ribbon section")
        return 1
    print("check_ribbon_caption: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
