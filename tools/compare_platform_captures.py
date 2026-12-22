#!/usr/bin/env python3
"""Compare the Windows and the macOS QA captures, state by state.

Both apps walk the same named states (MARKDOWNIT_QA_STATES) and
announce their document rectangle, so the smoke on each platform
photographs the same document moments. This tool crops both pictures
to that rectangle and compares what should be identical between the
two builds: the block structure, the rhythm, and the ink.

The platforms use different fonts (Segoe UI and SF Pro), so their wrap
points and exact leading differ a little. The checks below pair the
text rows by index and compare the gap between each pair of rows,
which is a local measure: the fonts' pitch difference stays at 3-5 px
per row no matter how far down the page you look, while a real defect
(a full empty row that should have collapsed, a dialog over the
document, a dead line height, an unreadable page) moves a single gap
or the ink far outside those bounds.

Usage:
  compare_platform_captures.py --macos DIR --windows DIR --out DIR

DIR is a directory holding rects.txt and <state>.png. Exit code 0
when every state passes, 1 otherwise. Writes side-by-side and overlay
pictures per state into OUT for the artifact.
"""
import argparse
import os
import statistics
import sys
from PIL import Image

# The states both walks photograph, in order.
# The states both platforms walk and compare row for row. tail2 is
# walked on both but left out here: it frames the foot of the document,
# where the two platforms clamp to the last screenful, and their total
# page heights differ by design (the fonts resolve different leading),
# so a foot-anchored frame cannot line its first row up.
# shared is the shared-walk state (plan, batch 5): both platforms type
# a line, bold it, apply a heading and insert a table row through the
# shared command paths, so its frame compares the shared result.
# csv-pinned is the frozen first row of a long data file: both platforms
# scroll the same fixture past its header, so the band they draw at the
# pane's edge is compared instead of taken on trust.
# csv-edit and json-edit photograph an edit in progress: the same cell with
# two typed characters in it, and the same JSON value with two typed
# characters in the source view (a .json is edited there since 2026-11-30).
# json-return is the same tree before and after one edit session: it
# photographs the page a .json returns to when the mode leaves.
# Their counts are asserted by the smoke scripts, so the frame only has to
# show that the edit is drawn where the reader left it.
# The six diagram states open one page each,
# tests/fixtures/diagram-sequence.md and its three siblings, so the frame
# below the page's heading holds that one diagram and nothing else. A
# kind whose painter is missing leaves that region blank on one side. A
# state missing from either side's rects is skipped, not failed, so
# artifacts from a walk that predates a state still compare cleanly.
STATES = ["doc", "find", "edit", "outline", "source", "lines-on", "lower", "end",
          "tail", "shared", "csv-pinned", "csv-find", "json-tree", "json-find",
          "csv-edit", "json-edit", "json-return",
          "dark", "settings-general", "settings-appearance",
          "settings-documents", "settings-privacy", "settings-about",
          "settings-dark",
          "diagram-sequence", "diagram-gantt", "diagram-pie",
          "diagram-state", "diagram-pie-uneven", "diagram-pie-many"]

# The diagram frames are not text pages: a gantt's bars and a pie's
# fills merge whole stretches of rows into one band, so the row pairing
# above reads a drawn chart as missing text. They are held to what the
# frame is for instead: the region below the page's heading must carry
# real ink on both sides, in comparable amounts. That fails when a
# painter stops drawing (the region goes empty) while leaving the two
# platforms' different text metrics out of it.
DIAGRAM_STATES = {"diagram-sequence", "diagram-gantt", "diagram-pie",
                  "diagram-state", "diagram-pie-uneven",
                  "diagram-pie-many"}
SETTINGS_STATES = {"settings-general", "settings-appearance",
                  "settings-documents", "settings-privacy",
                  "settings-about", "settings-dark"}
# Native settings chrome differs between the ports. The gate proves the
# window exists and carries readable ink in both its category sidebar and
# its selected content card, rather than treating platform controls as
# identical pixels.
MIN_SETTINGS_INK = 0.15  # percent in each pane
MIN_SETTINGS_ROWS = 2
# Calibrated on the CI frames: the sparsest drawn kind, the state
# diagram, carries 0.66 percent ink below its heading, while a page whose
# painter draws nothing carries none. The row count and the vertical
# span also fail a region that holds a stray line but no drawing.
MIN_DIAGRAM_INK = 0.25   # percent of the region below the heading
MIN_DIAGRAM_ROWS = 8     # rows that carry real ink, not a hairline
MIN_DIAGRAM_SPAN = 0.05  # fraction of the body height the ink covers
MAX_DIAGRAM_INK_RATIO = 2.5

# Tolerances, calibrated on the fonts alone: the row gap differs by up
# to 5 px inside a paragraph (the wrap difference moves band counts by
# up to 2, the first row by up to 5 px) and the body pitch by up to
# 4 px. A block boundary is wider: the last glyphs of one block and
# the first of the next sit at different ascents and descents in the
# two platform fonts, so the ink-to-ink distance across a heading
# seam differs by up to 13 px (Segoe descends less under the body
# line, and its heading glyphs top in later than SF Pro's). The
# single paint of a table cell freed the captures of the ghost bands
# the double paint used to leave, and a seam that used to be measured
# against fused ink now reads the true type: 13 px across the
# paragraph-to-heading seam.
# Real defects still sit far outside: a missing blank-line strip
# adds 21-31 px to one gap, the line-height bug moved the body pitch
# by 7 px, and a dialog or an unreadable page kills the ink.
TOL_COUNT = 2
TOL_FIRST_ROW = 8
TOL_GAP = 14
TOL_BODY_PITCH = 5
MIN_INK = 0.5  # percent of the pane

# The source view is one monospace buffer, and the two monospace fonts
# wrap it at different words, so its text rows cannot be paired by
# index; it is measured by its pitch instead, with a wider count margin
# for the wrap difference. json-edit is a source-view frame too since
# 2026-11-30, so it takes the same measure.
WRAP_STATES = {"source", "json-edit"}
WRAP_TOL_COUNT = 4

TRIM_RIGHT = 20  # the scrollbar edge
kRowInk = 6  # ink pixels in a row before the row counts as text
HAIRLINE_MAX = 2  # a band this tall or less is a rule, not text


def parse_rects(path):
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path):
        parts = line.split()
        if len(parts) >= 2:
            nums = [int(v) for v in parts[1].split(",")]
            if len(nums) == 4:
                out[parts[0]] = nums
    return out


def load_pane(png_path, rect, trim_right=TRIM_RIGHT):
    img = Image.open(png_path).convert("L")
    x, y, w, h = rect
    x = max(0, min(x, img.width - 1))
    y = max(0, min(y, img.height - 1))
    w = min(w, img.width - x)
    h = min(h, img.height - y)
    return img.crop((x, y, x + max(1, w - trim_right), y + h))


def load_state_pane(png_path, rect, state):
    """Crop document scrollbars, but keep the full native settings client."""
    trim = 0 if state in SETTINGS_STATES else TRIM_RIGHT
    return load_pane(png_path, rect, trim)


def band_starts(pane):
    """Rows of text: runs of rows with ink, merged across tiny gaps."""
    W, H = pane.size
    data = list(pane.tobytes())
    bg = max(set(data), key=data.count)
    rows = [0] * H
    for i, v in enumerate(data):
        if abs(v - bg) > 55:
            rows[i // W] += 1
    # A text row carries real ink. A hairline or a grid line crossing
    # the pane can leave one or two pixels in a row, and the two sides
    # draw their grids at different strengths, so a row counts as ink
    # from kRowInk pixels up.
    bands = []
    start = None
    for yy, c in enumerate(rows):
        if c >= kRowInk and start is None:
            start = yy
        elif c < kRowInk and start is not None:
            bands.append((start, yy))
            start = None
    if start is not None:
        bands.append((start, H))
    # A band one or two pixels tall is a rule (a heading rule, a table
    # edge, a thematic break), not a line of text. A light-ink style
    # such as GitHub's keeps its rules under the ink threshold; the
    # Wikipedia rule is darker, and would otherwise count as a text row
    # on the side where it sits clear of the heading.
    bands = [b for b in bands if b[1] - b[0] > HAIRLINE_MAX]
    merged = []
    for b in bands:
        if merged and b[0] - merged[-1][1] < 3:
            merged[-1] = (merged[-1][0], b[1])
        else:
            merged.append(b)
    return merged


def ink_percent(pane):
    """Ink either polarity: text on a light page or on a dark one."""
    data = list(pane.tobytes())
    bg = max(set(data), key=data.count)
    off = sum(1 for v in data if abs(v - bg) > 55)
    return 100.0 * off / max(1, len(data))


def line_pitch(bands):
    """The body pitch: the median of the dense cluster of gaps.

    A source view interleaves text lines and lines that hold only a line
    number, so it has wide and narrow gaps by design, and one sparse text
    line can fall under the band threshold on one side, which reads as a
    single double gap. Both outliers sit far from the cluster of gaps a
    written line leaves, so the pitch is the median of the gaps within
    1.6 times the overall median. A real line-height difference moves the
    whole cluster and still shows in full; one missing band cannot
    hijack the answer the way a median-of-the-largest rule let it.
    """
    gaps = sorted(b[0] - a[1] for a, b in zip(bands, bands[1:]))
    if not gaps:
        return 0.0
    med = statistics.median(gaps)
    body = [g for g in gaps if g <= 1.6 * med]
    return statistics.median(body if body else gaps)


def compare_state(mac_pane, win_pane, name):
    fails = []
    warns = []

    for side, pane in (("mac", mac_pane), ("win", win_pane)):
        ink = ink_percent(pane)
        tag = "PASS" if ink >= MIN_INK else "FAIL"
        print("  %-8s %-4s %s %.2f%% ink, %d text rows"
              % (name, side, tag, ink,
                 len([b for b in band_starts(pane) if b[1] - b[0] >= 4])))
        if ink < MIN_INK:
            fails.append("%s shows almost no readable text (%.2f%% ink)"
                         % (side, ink))

    # Text rows only: a border, a rule or a box edge can be a single ink
    # row, and the two sides draw their hairlines at different strengths,
    # so the hairline would count as a row on one side only. The outline
    # chrome check already reads bands with the same four-pixel rule.
    m_bands = [b for b in band_starts(mac_pane) if b[1] - b[0] >= 4]
    w_bands = [b for b in band_starts(win_pane) if b[1] - b[0] >= 4]
    common = min(mac_pane.size[1], win_pane.size[1])
    m_in = [b for b in m_bands if b[0] < common]
    w_in = [b for b in w_bands if b[0] < common]
    if len(m_in) < 2 or len(w_in) < 2:
        fails.append("%s: text missing on one side" % name)
        return fails, warns

    d_first = abs(m_in[0][0] - w_in[0][0])
    if d_first > TOL_FIRST_ROW:
        fails.append("first text row differs by %d px" % d_first)
    elif d_first:
        warns.append("first text row differs by %d px" % d_first)

    wrap_state = name in WRAP_STATES
    count_tol = WRAP_TOL_COUNT if wrap_state else TOL_COUNT
    d_count = abs(len(m_in) - len(w_in))
    if d_count > count_tol:
        fails.append("text row count differs by %d (mac %d, windows %d)"
                     % (d_count, len(m_in), len(w_in)))
    elif d_count:
        warns.append("text row count differs by %d (mac %d, windows %d)"
                     % (d_count, len(m_in), len(w_in)))

    # The gaps between rows, paired by index: row i on one side is row
    # i on the other as long as the wraps agree, and a local gap is
    # immune to any drift accumulated above it. The source view wraps
    # differently by design, so it is measured by pitch instead.
    # Pair the gaps only when both sides have the same rows. A wrapped
    # table cell can read as one band on one side and two on the other,
    # because the two rasterizers leave different ink in the gap. The
    # count tolerance above allows that difference; pairing by index
    # across different counts would invent a gap failure.
    if not wrap_state and d_count == 0:
        pairs = min(len(m_in), len(w_in)) - 1
        worst = 0
        worst_at = -1
        for i in range(pairs):
            mg = m_in[i + 1][0] - m_in[i][1]
            wg = w_in[i + 1][0] - w_in[i][1]
            if abs(mg - wg) > worst:
                worst = abs(mg - wg)
                worst_at = i
            if abs(mg - wg) > TOL_GAP:
                fails.append("gap after row %d differs by %d px (mac %d, "
                             "windows %d)" % (i + 1, abs(mg - wg), mg, wg))
        if worst and not [f for f in fails if "gap after row" in f]:
            warns.append("worst row gap delta %d px (after row %d)"
                         % (worst, worst_at + 1))

    # The body pitch: the median gap across the first few rows, which
    # is pure line height in both documents. On the source view the
    # same measure still holds, over the rows both sides have.
    if len(m_in) > 4 and len(w_in) > 4:
        if wrap_state:
            m_body = line_pitch(m_in)
            w_body = line_pitch(w_in)
        else:
            m_body = statistics.median(
                [m_in[i + 1][0] - m_in[i][1] for i in range(1, 4)])
            w_body = statistics.median(
                [w_in[i + 1][0] - w_in[i][1] for i in range(1, 4)])
        d_pitch = abs(m_body - w_body)
        if d_pitch > TOL_BODY_PITCH:
            fails.append("body pitch differs by %.0f px (mac %.0f, "
                         "windows %.0f)" % (d_pitch, m_body, w_body))
        elif d_pitch:
            warns.append("body pitch differs by %.0f px" % d_pitch)

    return fails, warns


def diagram_body(pane):
    """The region below the page's heading, where the diagram is drawn."""
    bands = [b for b in band_starts(pane) if b[1] - b[0] >= 4]
    if not bands:
        return None
    top = bands[0][1] + 8
    if top >= pane.size[1] - 8:
        return None
    return pane.crop((0, top, pane.size[0], pane.size[1]))


def ink_profile(body):
    """Ink percent, ink row count and the vertical span those rows cover."""
    W, H = body.size
    data = list(body.tobytes())
    bg = max(set(data), key=data.count)
    rows = [0] * H
    for i, v in enumerate(data):
        if abs(v - bg) > 55:
            rows[i // W] += 1
    ink_rows = [y for y, n in enumerate(rows) if n >= kRowInk]
    span = (ink_rows[-1] - ink_rows[0] + 1) / H if ink_rows else 0.0
    return ink_percent(body), len(ink_rows), span


def compare_diagram_state(mac_pane, win_pane, name):
    """Hold a diagram frame to the one thing it can prove: the drawing.

    The text-row pairing above cannot read a chart. A gantt's bars and a
    pie's fills are continuous ink across whole rows, so the two sides
    merge them into different band counts and a drawn chart looks like
    missing text. Here the page holds one diagram below its heading, and
    the check is that the region below that heading holds a drawing: real
    ink on both sides, in comparable amounts, spread over more than a
    stray line. A painter that stops drawing leaves the region empty,
    which fails; a font or wrap difference does not.
    """
    fails = []
    warns = []
    inks = []
    for side, pane in (("mac", mac_pane), ("win", win_pane)):
        body = diagram_body(pane)
        ink, rows, span = ink_profile(body) if body is not None else (0.0, 0, 0.0)
        inks.append(ink)
        ok = (ink >= MIN_DIAGRAM_INK and rows >= MIN_DIAGRAM_ROWS and
              span >= MIN_DIAGRAM_SPAN)
        print("  %-8s %-4s %s %.2f%% diagram ink, %d rows, %.2f span"
              % (name, side, "PASS" if ok else "FAIL", ink, rows, span))
        if not ok:
            fails.append("%s: the diagram below the heading is blank or "
                         "reduced to a trace (%.2f%% ink, %d rows, %.2f span)"
                         % (side, ink, rows, span))
    lo, hi = min(inks), max(inks)
    if lo > 0 and hi > lo * MAX_DIAGRAM_INK_RATIO:
        fails.append("diagram ink differs (mac %.2f%%, windows %.2f%%)"
                     % (inks[0], inks[1]))
    return fails, warns


def compare_settings_state(mac_pane, win_pane, name):
    """Require a real native settings window with two populated panes."""
    fails = []
    warns = []
    for side, pane in (("mac", mac_pane), ("win", win_pane)):
        split = max(1, int(pane.size[0] * 0.25))
        regions = (("sidebar", pane.crop((0, 0, split, pane.size[1]))),
                   ("content", pane.crop((split, 0,
                                           pane.size[0], pane.size[1]))))
        for label, region in regions:
            ink = ink_percent(region)
            rows = len([b for b in band_starts(region)
                        if b[1] - b[0] >= 4])
            ok = ink >= MIN_SETTINGS_INK and rows >= MIN_SETTINGS_ROWS
            print("  %-8s %-4s %-7s %s %.2f%% ink, %d rows" %
                  (name, side, label, "PASS" if ok else "FAIL", ink, rows))
            if not ok:
                fails.append("%s %s is blank or unreadable (%.2f%% ink, %d rows)"
                             % (side, label, ink, rows))
    return fails, warns


def write_pictures(mac_pane, win_pane, out_dir, name):
    h = max(mac_pane.size[1], win_pane.size[1])
    w = mac_pane.size[0] + win_pane.size[0] + 8
    side = Image.new("L", (w, h), 255)
    side.paste(mac_pane, (0, 0))
    side.paste(win_pane, (mac_pane.size[0] + 8, 0))
    side.save(os.path.join(out_dir, "%s_side.png" % name))

    common_h = min(mac_pane.size[1], win_pane.size[1])
    ww = max(mac_pane.size[0], win_pane.size[0])
    m_crop = mac_pane.crop((0, 0, mac_pane.size[0],
                            min(common_h, mac_pane.size[1])))
    w_crop = win_pane.crop((0, 0, win_pane.size[0],
                            min(common_h, win_pane.size[1])))
    over = Image.merge("RGB", (
        m_crop.resize((ww, common_h)),
        w_crop.resize((ww, common_h)),
        Image.new("L", (ww, common_h), 0),
    ))
    over.save(os.path.join(out_dir, "%s_overlay.png" % name))


# The Windows chrome landmarks: the surfaces the Windows window draws
# around the document still wear the shared palette. Each sampled
# block sits in a blank stretch (the strip right of the buttons, the
# pane's empty bottom, the tail of the active outline row), far from
# text and antialiasing, so a palette drift sits far outside the
# tolerance. The mac window wears the system's chrome now (toolbar,
# sidebar and standard controls, whose colours follow the system
# appearance, the accent colour and the wallpaper), so it is not
# sampled here; the per-side readability checks still cover it.
CHROME_TOL = 16
WIN_EXPECTED = {
    "strip": (245, 246, 247),
    "pane": (250, 246, 241),
    "row": (232, 220, 200),
}


def sample_block(img, cx, cy, w=20, h=8, dom=False):
    """The block's average colour, or its dominant colour with dom."""
    x1 = min(img.width, cx + w)
    y1 = min(img.height, cy + h)
    box = img.crop((max(0, cx), max(0, cy), x1, y1))
    raw = box.tobytes()
    data = list(zip(raw[0::3], raw[1::3], raw[2::3]))
    if not data:
        return (0, 0, 0)
    if dom:
        return max(set(data), key=data.count)
    n = len(data)
    return (sum(p[0] for p in data) // n, sum(p[1] for p in data) // n,
            sum(p[2] for p in data) // n)


def chrome_landmarks(state, rect, png_path):
    """The spots to sample for a state, relative to its pane rect."""
    x, y, w, h = rect
    spots = []
    if state in ("doc", "find", "edit"):
        # The strip's blank right of the button row, above the pane.
        spots.append(("strip", 952, y - 30, 20, 8, False))
    if state == "outline":
        # The outline pane is left of the document pane; the rect marks
        # the document, so the pane region is derived from it.
        spots.append(("pane", 20, y + h - 34, 24, 10, False))
        # The active row: the dominant colour of its first text band,
        # which is the fill behind the heading's letters.
        outline = load_pane(png_path, (12, y, x - 36, h))
        # Hairlines at the pane's edge are bands too; a text row is
        # taller.
        bands = [b for b in band_starts(outline) if b[1] - b[0] >= 4]
        if bands:
            y0 = y + bands[0][0]
            y1 = y + bands[0][1] + 2
            spots.append(("row", 14, y0, max(2, x - 42),
                          max(2, y1 - y0), True))
    return spots


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--macos", required=True)
    ap.add_argument("--windows", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    mac_rects = parse_rects(os.path.join(args.macos, "rects.txt"))
    win_rects = parse_rects(os.path.join(args.windows, "rects.txt"))

    compared = 0
    failed = 0
    for state in sorted(SETTINGS_STATES):
        m_png = os.path.join(args.macos, "%s.png" % state)
        w_png = os.path.join(args.windows, "%s.png" % state)
        missing = []
        if state not in mac_rects or not os.path.exists(m_png):
            missing.append("macOS")
        if state not in win_rects or not os.path.exists(w_png):
            missing.append("Windows")
        if missing:
            failed += 1
            print("  %-8s pair FAIL missing capture on %s" %
                  (state, " and ".join(missing)))

    for state in STATES:
        m_png = os.path.join(args.macos, "%s.png" % state)
        w_png = os.path.join(args.windows, "%s.png" % state)
        if state not in mac_rects or state not in win_rects:
            continue
        if not os.path.exists(m_png) or not os.path.exists(w_png):
            continue
        mac_pane = load_state_pane(m_png, mac_rects[state], state)
        win_pane = load_state_pane(w_png, win_rects[state], state)
        if state in DIAGRAM_STATES:
            fails, warns = compare_diagram_state(mac_pane, win_pane, state)
        elif state in SETTINGS_STATES:
            fails, warns = compare_settings_state(mac_pane, win_pane, state)
        else:
            fails, warns = compare_state(mac_pane, win_pane, state)
        if fails:
            failed += 1
            print("  %-8s pair FAIL %s" % (state, "; ".join(fails)))
        elif warns:
            print("  %-8s pair WARN %s" % (state, "; ".join(warns)))
        else:
            print("  %-8s pair PASS" % state)
        write_pictures(mac_pane, win_pane, args.out, state)
        compared += 1

    # The Windows chrome: the surfaces the Windows window draws still
    # wear the shared palette, so each is checked against its own
    # value.
    for state in STATES:
        if state not in win_rects:
            continue
        w_png = os.path.join(args.windows, "%s.png" % state)
        if not os.path.exists(w_png):
            continue
        w_img = Image.open(w_png).convert("RGB")
        for (label, wx, wy, ww, wh, dw) in chrome_landmarks(
                state, win_rects[state], w_png):
            want = WIN_EXPECTED.get(label)
            if want is None:
                continue
            wc = sample_block(w_img, wx, wy, ww, wh, dw)
            delta = max(abs(wc[i] - want[i]) for i in range(3))
            if delta > CHROME_TOL:
                failed += 1
                print("  %-8s chrome FAIL %s: windows %s, want %s "
                      "(delta %d)" % (state, label, wc, want, delta))
            else:
                print("  %-8s chrome ok   %s: windows %s" %
                      (state, label, wc))

    print("compared %d states, %d failed" % (compared, failed))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
