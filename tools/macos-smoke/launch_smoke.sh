#!/usr/bin/env bash
# Launch the app the way a double click ends up doing, and prove it came
# up. The app traces its startup into
# ~/Library/Logs/MarkDownIt/crash_trace.log, and a fatal signal writes a
# backtrace there before the process dies, so the log is the oracle
# whether a person or CI watches the launch.
#
# Usage: launch_smoke.sh [path/to/MarkDownIt.app]
set -uo pipefail

# A smoke run starts the product, and the product sends one launch event by
# default. The veto is read inside analytics::TrackAppStart (src/analytics.cpp),
# so setting it here keeps CI and a developer's local run silent at the wire.
export MARKDOWNIT_NO_ANALYTICS=1

# Screen capture policy: screenshots are allowed in the build pipeline
# (GitHub Actions) and on a developer machine that opts in with
# MARKDOWNIT_ALLOW_LOCAL_CAPTURE=1. Every capture in this script goes
# through ci_screencapture, which refuses anywhere else.
# tools/check_capture_policy.py fails the build on a bare screencapture.
ci_screencapture() {
    if [ "${GITHUB_ACTIONS:-}" != "true" ] && [ "${MARKDOWNIT_ALLOW_LOCAL_CAPTURE:-}" != "1" ]; then
        echo "capture policy: screenshots run in the build pipeline (GITHUB_ACTIONS=true) or with MARKDOWNIT_ALLOW_LOCAL_CAPTURE=1. Nothing was captured." >&2
        return 3
    fi
    command screencapture "$@"
}

APP="${1:-build-mac/MarkDownIt.app}"
BIN="$APP/Contents/MacOS/MarkDownIt"
LOG="$HOME/Library/Logs/MarkDownIt/crash_trace.log"
WAIT_SECONDS=40

if [ ! -x "$BIN" ]; then
    echo "launch smoke: $BIN is not there or not executable"
    exit 1
fi

rm -f "$LOG"

# The app is started directly, which is where a double click ends up;
# `open` would add LaunchServices and nothing else to what is verified.
"$BIN" &
PID=$!

waited=0
window_up=""
while [ "$waited" -lt $((WAIT_SECONDS * 2)) ]; do
    if [ -f "$LOG" ] && grep -q "the welcome screen is up" "$LOG"; then
        window_up=1
        break
    fi
    if ! kill -0 "$PID" 2>/dev/null; then
        break
    fi
    sleep 0.5
    waited=$((waited + 1))
done

alive=0
kill -0 "$PID" 2>/dev/null && alive=1

fail_smoke() {
    echo "launch smoke FAILED: $1"
    echo "--- $LOG ---"
    if [ -f "$LOG" ]; then tail -50 "$LOG"; else echo "(no log was written)"; fi
    if [ "$alive" = 1 ]; then kill "$PID" 2>/dev/null; fi
    exit 1
}

[ -n "$window_up" ] || fail_smoke "the welcome screen never came up within ${WAIT_SECONDS}s"
[ "$alive" = 1 ] || fail_smoke "the process died during startup"
grep -q '\*\*\* crash' "$LOG" && fail_smoke "a crash was traced during startup"

echo "launch smoke: the window is on screen and the process is alive"

# A picture of what the app drew, while it is still up. Best effort: a
# session without a screen, or without the capture permission, must not
# turn into a smoke failure; the artifact just comes up empty.
sleep 1
SHOT="${SMOKE_CAPTURE:-build-mac/window.png}"
mkdir -p "$(dirname "$SHOT")"
if ci_screencapture -x "$SHOT" 2>/dev/null && [ -s "$SHOT" ]; then
    echo "launch smoke: captured the screen to $SHOT"
else
    echo "launch smoke: no screen capture (refused, or no display)"
    rm -f "$SHOT"
fi

# The quit path, so a crash on the way out is caught too.
kill "$PID" 2>/dev/null
for _ in $(seq 1 40); do
    kill -0 "$PID" 2>/dev/null || break
    sleep 0.5
done
if kill -0 "$PID" 2>/dev/null; then
    kill -9 "$PID" 2>/dev/null
    echo "launch smoke: the app did not quit on a terminate signal, it was killed"
fi

if grep -q '\*\*\* crash' "$LOG"; then
    echo "launch smoke FAILED: a crash was traced while quitting"
    tail -60 "$LOG"
    exit 1
fi

echo "launch smoke: launched, drew its window, quit, no crash traced"

# The close path: the window is closed the way a person closes it, and
# the app quits through the last-window route. This is where the frame
# is saved while the window is still alive; reading it after the close
# was the reported CTD.
rm -f "$LOG"
MARKDOWNIT_CLOSE_SMOKE=1 "$BIN" >/dev/null 2>&1 &
PID=$!
for _ in $(seq 1 80); do
    kill -0 "$PID" 2>/dev/null || break
    sleep 0.25
done
if kill -0 "$PID" 2>/dev/null; then
    kill -9 "$PID" 2>/dev/null
    echo "launch smoke FAILED: the app did not quit after its window closed"
    exit 1
fi
if grep -q '\*\*\* crash' "$LOG" 2>/dev/null; then
    echo "launch smoke FAILED: a crash was traced while closing the window"
    tail -60 "$LOG"
    exit 1
fi
echo "launch smoke: closed the window, quit, no crash traced"

# The QA walk: the app opens the showcase document and steps through
# its states by itself, announcing each one in the trace. The watcher
# here photographs the window on every announcement, so the CI run
# carries pictures of the states without any UI driving.
QA_DIR="build-mac/qa"
DOC="$(pwd)/tests/fixtures/layout-showcase.md"
if [ -f "$DOC" ] && [ "${SMOKE_QA:-1}" = "1" ]; then
    rm -rf "$QA_DIR"
    mkdir -p "$QA_DIR"
    rm -f "$LOG"
    MARKDOWNIT_TRACE_HITIT=1 MARKDOWNIT_QA_PDF="$QA_DIR/print-pages.pdf" MARKDOWNIT_QA_PRINT_PDF="$QA_DIR/print-ink.pdf" MARKDOWNIT_QA_TRACE_PRINT=1 MARKDOWNIT_QA_STATES="doc,wheel,find,edit,format-bar,outline,source,lines-on,lower,end,tail,tail2,narrow,wide,no-outline,grow,no-headings,svg,svg-fresh,svg-swap,svg-drawio,svg-drawio-100,zoom-hud,zoom-hud-clear,zoom-reopen,mark,welcome,welcome-click,welcome-scrolled,welcome-dark,dark,zoom-hud-dark,zoom-hud-clear,settings-general,settings-appearance,settings-documents,settings-privacy,settings-about,settings-dark,keys-source,click-scroll,keys-doc,nav,print-pages,print-file,diagram-sequence,diagram-gantt,diagram-pie,diagram-state,diagram-pie-uneven,diagram-pie-many,shared,csv-pinned,csv-find,json-tree,json-find,csv-edit,json-edit,json-return,cmd-z,print-panel" "$BIN" "$DOC" &
    PID=$!
    seen=" "
    waited=0
    # The walk runs one state every five seconds and shared runs last,
    # so the watcher's budget has to span the whole walk plus startup;
    # a shared announcement that lands past the budget is a silently
    # missing capture on the mac side. The six diagram states add
    # thirty seconds to the walk, so the budget keeps its headroom.
    while [ "$waited" -lt 720 ]; do
        for name in doc wheel find edit format-bar outline source lines-on lower end tail tail2 narrow wide no-outline grow no-headings svg svg-fresh svg-swap svg-drawio svg-drawio-100 zoom-hud zoom-hud-clear zoom-reopen mark welcome welcome-scrolled dark zoom-hud-dark zoom-hud-clear settings-general settings-appearance settings-documents settings-privacy settings-about settings-dark keys-source keys-doc print-pages print-file diagram-sequence diagram-gantt diagram-pie diagram-state diagram-pie-uneven diagram-pie-many shared csv-pinned csv-find json-tree json-find csv-edit json-edit json-return cmd-z print-panel; do
            case "$seen" in *" $name "*) continue ;; esac
            if grep -q "qa state ready: $name" "$LOG" 2>/dev/null; then
                sleep 0.6
                if ci_screencapture -x "$QA_DIR/$name.png" 2>/dev/null; then
                    echo "launch smoke: captured $QA_DIR/$name.png"
                fi
                # The state's document rectangle, so the cross-platform
                # comparison crops both sides to the same part.
                rect=$(grep -m1 "qa state ready: $name " "$LOG" \
                    | sed -n 's/.* rect=//p')
                if [ -n "$rect" ]; then
                    echo "$name $rect" >> "$QA_DIR/rects.txt"
                fi
                seen="$seen$name "
            fi
        done
        if grep -q "qa states done" "$LOG" 2>/dev/null; then
            break
        fi
        kill -0 "$PID" 2>/dev/null || break
        sleep 0.5
        waited=$((waited + 1))
    done
    # The app quits itself at the end of its walk; make sure it is
    # gone either way.
    for _ in $(seq 1 20); do
        kill -0 "$PID" 2>/dev/null || break
        sleep 0.5
    done
    if kill -0 "$PID" 2>/dev/null; then
        kill -9 "$PID" 2>/dev/null
    fi
    # The reader's report: with the outline pane closed, a window that
    # grows must give the text the new width instead of keeping the
    # frame it had. The grow state shrinks to 786 and grows to 1024.
    GROW_BEFORE=$(grep "qa grow: before" "$LOG" 2>/dev/null \
        | sed -n 's/.*document=\([0-9]*\).*/\1/p' | head -1)
    GROW_AFTER=$(grep "qa grow: settled" "$LOG" 2>/dev/null \
        | sed -n 's/.*document=\([0-9]*\).*/\1/p' | head -1)
    if [ -n "$GROW_BEFORE" ] && [ -n "$GROW_AFTER" ]; then
        if [ $((GROW_AFTER - GROW_BEFORE)) -lt 150 ]; then
            echo "launch smoke FAILED: the text kept its width when the" \
                 "window grew with the pane closed" \
                 "($GROW_BEFORE -> $GROW_AFTER)"
            exit 1
        fi
        echo "launch smoke: the text follows a window that grows with" \
             "the pane closed ($GROW_BEFORE -> $GROW_AFTER)"
    fi
    # The frozen first row: a long data file scrolled past its header has
    # to stand that row at the pane's top edge. The picture shows it; the
    # trace says how tall the band was, so a band that never appeared
    # fails here instead of passing as a quiet frame.
    # The state reports from the frame after its scroll, so the line can
    # arrive a second after the walk ends.
    for _ in 1 2 3 4 5 6 7 8; do
        CSV_HEADER=$(grep "qa csv-pinned:" "$LOG" 2>/dev/null \
            | sed -n 's/.*qa csv-pinned: .* band=\([0-9]*\).*/\1/p' | head -1)
        [ -n "$CSV_HEADER" ] && break
        sleep 1
    done
    if [ -z "$CSV_HEADER" ]; then
        echo "launch smoke FAILED: the csv-pinned state reported no band"
        grep "qa csv-pinned" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    # Find in a table document: the state searched a word that is plainly
    # in a cell. A search that cannot see cell text reports zero matches,
    # so the logged count is the assertion.
    CSV_FIND=""
    for _ in 1 2 3 4 5 6 7 8; do
        CSV_FIND=$(grep "qa csv-find:" "$LOG" 2>/dev/null \
            | sed -n 's/.*qa csv-find: matches=\([0-9]*\).*/\1/p' | head -1)
        [ -n "$CSV_FIND" ] && break
        sleep 1
    done
    if [ -z "$CSV_FIND" ]; then
        echo "launch smoke FAILED: the csv-find state reported no match count"
        grep "qa csv-find" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    if [ "$CSV_FIND" -lt 1 ]; then
        echo "launch smoke FAILED: Find found no match in the visible cell"
        grep "qa csv-find" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    # A .json tree with one node folded: json-find searches a word that
    # only lives inside the folded subtree, so zero matches is the
    # assertion. Find on a collapsed node must find nothing.
    JSON_FIND=""
    for _ in 1 2 3 4 5 6 7 8; do
        JSON_FIND=$(grep "qa json-find:" "$LOG" 2>/dev/null \
            | sed -n 's/.*qa json-find: matches=\([0-9]*\).*/\1/p' | head -1)
        [ -n "$JSON_FIND" ] && break
        sleep 1
    done
    if [ -z "$JSON_FIND" ]; then
        echo "launch smoke FAILED: the json-find state reported no match count"
        grep "qa json-find" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    if [ "$JSON_FIND" != "0" ]; then
        echo "launch smoke FAILED: Find counted text inside a folded JSON node"
        grep "qa json-find" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    # The states of an edit in progress (plan 2026-11-29): csv-edit typed two
    # characters into a named cell and json-edit typed two into a value in
    # the JSON source view (owner decision, 2026-11-30). Each logs the count
    # on either side of its edit, so a state whose edit stopped happening
    # fails here instead of passing as a quiet frame.
    CSV_EDIT=""
    for _ in 1 2 3 4 5 6 7 8; do
        CSV_EDIT=$(grep "qa csv-edit:" "$LOG" 2>/dev/null | head -1)
        [ -n "$CSV_EDIT" ] && break
        sleep 1
    done
    if [ -z "$CSV_EDIT" ]; then
        echo "launch smoke FAILED: the csv-edit state reported nothing"
        exit 1
    fi
    EDIT_CHARS=$(printf '%s' "$CSV_EDIT" \
        | sed -n 's/.*chars=\([0-9]*\).*/\1/p')
    if [ "$EDIT_CHARS" != "2" ]; then
        echo "launch smoke FAILED: the csv-edit state did not type two characters"
        echo "  $CSV_EDIT"
        exit 1
    fi
    CELL_IN=$(printf '%s' "$CSV_EDIT" | sed -n 's/.*cell=\([0-9]*\)->.*/\1/p')
    CELL_OUT=$(printf '%s' "$CSV_EDIT" | sed -n 's/.*cell=[0-9]*->\([0-9]*\).*/\1/p')
    if [ -z "$CELL_IN" ] || [ -z "$CELL_OUT" ] ||
       [ "$CELL_OUT" -ne "$((CELL_IN + 2))" ]; then
        echo "launch smoke FAILED: the typed characters are not in the cell"
        echo "  $CSV_EDIT"
        exit 1
    fi
    JSON_EDIT=""
    for _ in 1 2 3 4 5 6 7 8; do
        JSON_EDIT=$(grep "qa json-edit:" "$LOG" 2>/dev/null | head -1)
        [ -n "$JSON_EDIT" ] && break
        sleep 1
    done
    if [ -z "$JSON_EDIT" ]; then
        echo "launch smoke FAILED: the json-edit state reported nothing"
        exit 1
    fi
    EDIT_CHARS_JSON=$(printf '%s' "$JSON_EDIT" \
        | sed -n 's/.*chars=\([0-9]*\).*/\1/p')
    if [ "$EDIT_CHARS_JSON" != "2" ]; then
        echo "launch smoke FAILED: the json-edit state did not type two characters"
        echo "  $JSON_EDIT"
        exit 1
    fi
    BYTES_IN=$(printf '%s' "$JSON_EDIT" | sed -n 's/.*bytes=\([0-9]*\)->.*/\1/p')
    BYTES_OUT=$(printf '%s' "$JSON_EDIT" | sed -n 's/.*bytes=[0-9]*->\([0-9]*\).*/\1/p')
    if [ -z "$BYTES_IN" ] || [ -z "$BYTES_OUT" ] ||
       [ "$BYTES_OUT" -ne "$((BYTES_IN + 2))" ]; then
        echo "launch smoke FAILED: the json-edit characters are not in the buffer"
        echo "  $JSON_EDIT"
        exit 1
    fi
    echo "launch smoke: an edit in progress holds its count (csv $EDIT_CHARS chars, json $EDIT_CHARS_JSON chars)"

    # json-return walks one .json through both directions: tree, source view,
    # tree again. The row count and the three view flags fail a source view
    # that outlives edit mode (the regression of 2026-11-30) on the numbers,
    # so the frame only has to show the tree it came back to.
    JSON_RETURN=""
    for _ in 1 2 3 4 5 6 7 8; do
        JSON_RETURN=$(grep "qa json-return:" "$LOG" 2>/dev/null | head -1)
        [ -n "$JSON_RETURN" ] && break
        sleep 1
    done
    if [ -z "$JSON_RETURN" ]; then
        echo "launch smoke FAILED: the json-return state reported nothing"
        exit 1
    fi
    if ! printf '%s' "$JSON_RETURN" | grep -Eq 'rows=[0-9]+ view=0 edit=1 back=0'; then
        echo "launch smoke FAILED: a .json did not return to its tree"
        echo "  $JSON_RETURN"
        exit 1
    fi
    RETURN_ROWS=$(printf '%s' "$JSON_RETURN" | sed -n 's/.*rows=\([0-9]*\).*/\1/p')
    if [ -z "$RETURN_ROWS" ] || [ "$RETURN_ROWS" -lt 3 ]; then
        echo "launch smoke FAILED: the json-return tree drew no rows"
        echo "  $JSON_RETURN"
        exit 1
    fi
    echo "launch smoke: a .json returns to its tree after an edit ($RETURN_ROWS rows)"

    # The gutter counts: the source view always numbers its lines, and a
    # CSV table numbers the source lines its rows came from. The walk logs
    # both, so a column that stopped drawing fails here, on the numbers.
    SOURCE_LINES=""
    for _ in 1 2 3 4 5 6 7 8; do
        SOURCE_LINES=$(grep "qa source:" "$LOG" 2>/dev/null \
            | sed -n 's/.*qa source: lines=\([0-9]*\).*/\1/p' | head -1)
        [ -n "$SOURCE_LINES" ] && break
        sleep 1
    done
    if [ -z "$SOURCE_LINES" ]; then
        echo "launch smoke FAILED: the source state reported no line count"
        grep "qa source" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    if [ "$SOURCE_LINES" -lt 20 ]; then
        echo "launch smoke FAILED: the source view numbered only $SOURCE_LINES lines"
        exit 1
    fi
    # The rendered document with the setting on: the same column, drawn
    # in the normal view. A setting that never reached the frame numbers
    # nothing, so the count is the assertion, not the picture alone.
    LINES_ON=""
    for _ in 1 2 3 4 5 6 7 8; do
        LINES_ON=$(grep "qa lines-on:" "$LOG" 2>/dev/null \
            | sed -n 's/.*qa lines-on: lines=\([0-9]*\).*/\1/p' | head -1)
        [ -n "$LINES_ON" ] && break
        sleep 1
    done
    if [ -z "$LINES_ON" ]; then
        echo "launch smoke FAILED: the lines-on state reported no line count"
        grep "qa lines-on" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    if [ "$LINES_ON" -lt 20 ]; then
        echo "launch smoke FAILED: the rendered document numbered only" \
             "$LINES_ON lines"
        exit 1
    fi
    echo "launch smoke: the rendered document numbers $LINES_ON lines"
    CSV_NUMBERS=$(grep "qa csv-find:" "$LOG" 2>/dev/null | head -1)
    CSV_ROWS=$(printf '%s' "$CSV_NUMBERS" \
        | sed -n 's/.*rows=\([0-9]*\).*/\1/p')
    CSV_FIRST=$(printf '%s' "$CSV_NUMBERS" \
        | sed -n 's/.*first=\([0-9]*\).*/\1/p')
    CSV_LAST=$(printf '%s' "$CSV_NUMBERS" \
        | sed -n 's/.*last=\([0-9]*\).*/\1/p')
    if [ -z "$CSV_ROWS" ] || [ "$CSV_ROWS" -lt 2 ] || [ "$CSV_FIRST" != "1" ]; then
        echo "launch smoke FAILED: the CSV table did not report its row numbers"
        echo "  $CSV_NUMBERS"
        exit 1
    fi
    if [ "$CSV_LAST" -le "$CSV_FIRST" ]; then
        echo "launch smoke FAILED: the CSV rows did not advance past line one"
        echo "  $CSV_NUMBERS"
        exit 1
    fi
    # Pagination: the walk prints the fixture's pages into a PDF and reports
    # the numbers, so a page model that never cut, or a PDF that lost a page,
    # fails here instead of passing as a quiet frame.
    PAGES=""
    for _ in 1 2 3 4 5 6 7 8; do
        PAGES=$(grep "qa print-pages:" "$LOG" 2>/dev/null \
            | sed -n 's/.*qa print-pages: pages=\([0-9]*\).*/\1/p' | head -1)
        [ -n "$PAGES" ] && break
        sleep 1
    done
    PRINT_LINE=$(grep "qa print-pages:" "$LOG" 2>/dev/null | head -1)
    if [ -z "$PAGES" ]; then
        echo "launch smoke FAILED: the print-pages state reported no page count"
        exit 1
    fi
    if [ "$PAGES" -lt 2 ]; then
        echo "launch smoke FAILED: the showcase document paginated into $PAGES page(s)"
        echo "$PRINT_LINE"
        exit 1
    fi
    if [ ! -s "$QA_DIR/print-pages.pdf" ]; then
        echo "launch smoke FAILED: the print-pages state wrote no PDF"
        echo "$PRINT_LINE"
        exit 1
    fi

    # The printer's own pagination. AppKit cuts the pages and asks the view to
    # draw each one, and the ink on page 2 is the answer to the only question
    # a printed document raises: does anything land on the pages after the
    # first? A page drawn at the wrong origin comes back empty.
    INKFILE=""
    for _ in $(seq 1 90); do
        INKFILE=$(grep "qa print-file:" "$LOG" 2>/dev/null | head -1)
        [ -n "$INKFILE" ] && break
        sleep 1
    done
    if [ -z "$INKFILE" ]; then
        echo "launch smoke FAILED: the print-file state reported nothing"
        exit 1
    fi
    FILPAGES=$(echo "$INKFILE" | sed -n 's/.*pages=\([0-9-]*\).*/\1/p')
    FILINK2=$(echo "$INKFILE" | sed -n 's/.*ink2=\([0-9-]*\).*/\1/p')
    if [ -z "$FILPAGES" ] || [ "$FILPAGES" -lt 3 ]; then
        echo "launch smoke FAILED: the print job wrote too few pages: $INKFILE"
        exit 1
    fi
    if [ -z "$FILINK2" ] || [ "$FILINK2" -lt 500 ]; then
        echo "launch smoke FAILED: page 2 of the print job is blank: $INKFILE"
        exit 1
    fi
    if [ ! -s "$QA_DIR/print-ink.pdf" ]; then
        echo "launch smoke FAILED: the print job wrote no file"
        exit 1
    fi
    echo "launch smoke: every printed page carries its own content"

    # The panel itself. A command that prints and puts no panel on screen
    # looks like nothing happened, which is the bug this state exists for: the
    # walk photographs the sheet and the trace says who answers the action.
    PANEL=""
    for _ in $(seq 1 90); do
        PANEL=$(grep "qa print-panel:" "$LOG" 2>/dev/null | head -1)
        [ -n "$PANEL" ] && break
        sleep 1
    done
    if [ -z "$PANEL" ]; then
        echo "launch smoke FAILED: the print-panel state reported nothing"
        exit 1
    fi
    case "$PANEL" in
        *"item=1 enabled=1"*) ;;
        *)
            echo "launch smoke FAILED: the Print item does not answer: $PANEL"
            exit 1
            ;;
    esac
    case "$PANEL" in
        *"target=(none)"*)
            echo "launch smoke FAILED: nothing in the responder chain prints: $PANEL"
            exit 1
            ;;
    esac
    if [ ! -s "$QA_DIR/print-panel.png" ]; then
        echo "launch smoke FAILED: the print panel was never photographed"
        exit 1
    fi
    echo "launch smoke: the print command puts its panel on screen"
    case "$PRINT_LINE" in
        *"wrote=1"*) ;;
        *) echo "launch smoke FAILED: the PDF and the page count disagree"; echo "$PRINT_LINE"; exit 1 ;;
    esac
    echo "launch smoke: the document paginates into $PAGES pages, and the PDF carries them"

    # Command-Z has to undo the line the state typed through the window: a
    # menu item with the right key that never fires leaves the text longer.
    CMDZ=""
    for _ in 1 2 3 4 5 6 7 8; do
        CMDZ=$(grep "qa cmd-z:" "$LOG" 2>/dev/null | head -1)
        [ -n "$CMDZ" ] && break
        sleep 1
    done
    if [ -z "$CMDZ" ]; then
        echo "launch smoke FAILED: the cmd-z state reported nothing"
        exit 1
    fi
    # t1/a1 the app's own dispatch, t2/a2 the menu's key match, t3/a3 the
    # window's. Command-Z has to undo the line through at least one of the
    # menu routes, or the shortcut is not wired at all.
    field() { echo "$CMDZ" | sed -n "s/.* $1=\([0-9]*\).*/\1/p" | head -1; }
    T1=$(field t1); A1=$(field a1); T2=$(field t2); A2=$(field a2)
    if [ -z "$T1" ] || [ -z "$T2" ]; then
        echo "launch smoke FAILED: the cmd-z report is unreadable"
        echo "  $CMDZ"
        exit 1
    fi
    ENABLED=$(echo "$CMDZ" | sed -n 's/.* enabled=\([0-9-]*\).*/\1/p' | head -1)
    if [ "$ENABLED" != "1" ]; then
        echo "launch smoke FAILED: the Undo menu item was not enabled when" \
             "Command-Z arrived"
        echo "  $CMDZ"
        exit 1
    fi
    # The action itself is the half that must work in every environment: the
    # keyboard half needs an active app, which a build runner cannot give it.
    T4=$(field t4); A4=$(field a4)
    if [ -z "$T4" ]; then
        echo "launch smoke FAILED: the cmd-z report has no direct call"
        echo "  $CMDZ"
        exit 1
    fi
    if [ "$A4" -ge "$T4" ]; then
        echo "launch smoke FAILED: Undo itself did not undo the typed line"
        echo "  $CMDZ"
        exit 1
    fi
    # And the key itself has to reach it: the app is active and the window is
    # key in this walk, which is the state the reader presses Command-Z in.
    if [ "$A1" -ge "$T1" ]; then
        echo "launch smoke FAILED: Command-Z did not reach the Undo command"
        echo "  $CMDZ"
        exit 1
    fi
    echo "launch smoke: Command-Z $CMDZ" 
    if [ "$CSV_HEADER" -le 0 ]; then
        echo "launch smoke FAILED: nothing was pinned when a long data file" \
             "was scrolled past its header (band=$CSV_HEADER)"
        grep "qa csv-pinned" "$LOG" 2>/dev/null | head -3
        exit 1
    fi
    echo "launch smoke: the header of a long data file stays at the top" \
         "(band=$CSV_HEADER pt)"
    # The zoom overlay: a level that names itself while it changes, and
    # nothing left of it once it has gone.
    ZOOM_PERCENT=$(grep -o "percent=[0-9]*" "$LOG" 2>/dev/null \
        | head -1 | cut -d= -f2)
    ZOOM_SHOWING=$(grep -o "showing=[0-9]" "$LOG" 2>/dev/null \
        | head -1 | cut -d= -f2)
    if [ -z "$ZOOM_PERCENT" ] || [ -z "$ZOOM_SHOWING" ]; then
        echo "launch smoke FAILED: no zoom overlay in the trace"
        exit 1
    fi
    if [ "$ZOOM_PERCENT" -le 100 ] || [ "$ZOOM_SHOWING" != "1" ]; then
        echo "launch smoke FAILED: the zoom overlay did not name the new" \
             "level (percent=$ZOOM_PERCENT showing=$ZOOM_SHOWING)"
        exit 1
    fi
    echo "launch smoke: the zoom overlay names the level ($ZOOM_PERCENT%)"
    if ! grep -q "qa zoom-hud: cleared showing=0" "$LOG" 2>/dev/null; then
        echo "launch smoke FAILED: the zoom overlay was still up when it" \
             "had been taken down"
        grep "qa zoom-hud:" "$LOG" | head -3
        exit 1
    fi
    echo "launch smoke: the zoom overlay leaves nothing behind"

    # A document opens at 100%: the level belongs to the page the reader
    # is on, not to the app or to the last file.
    ZOOM_REOPEN=$(grep "qa zoom-reopen:" "$LOG" 2>/dev/null | head -1)
    if [ -z "$ZOOM_REOPEN" ]; then
        echo "launch smoke FAILED: no zoom-reopen in the trace"
        exit 1
    fi
    REOPEN_BEFORE=$(printf '%s' "$ZOOM_REOPEN" | grep -o "before=[0-9]*" | cut -d= -f2)
    REOPEN_AFTER=$(printf '%s' "$ZOOM_REOPEN" | grep -o "after=[0-9]*" | cut -d= -f2)
    REOPEN_SHOWING=$(printf '%s' "$ZOOM_REOPEN" | grep -o "showing=[0-9]" | cut -d= -f2)
    if [ "$REOPEN_BEFORE" -le 100 ] || [ "$REOPEN_AFTER" != "100" ]; then
        echo "launch smoke FAILED: a document did not open at 100%" \
             "(before=$REOPEN_BEFORE after=$REOPEN_AFTER)"
        exit 1
    fi
    if [ "$REOPEN_SHOWING" != "0" ]; then
        echo "launch smoke FAILED: the 100% reset flashed the zoom overlay"
        exit 1
    fi
    echo "launch smoke: a document opens at 100%, quietly" \
         "($REOPEN_BEFORE% -> $REOPEN_AFTER%)"

    # The reader's report: a mark made with the space beside the word
    # in the selection must store the words alone. The mark state marks
    # "text with spaces " at bytes 0 to 17 and " leading" at 23 to 31.
    if grep -q "qa mark: markers=" "$LOG" 2>/dev/null; then
        if ! grep -q 'qa mark: exact="text with spaces" start=0 end=16' \
                "$LOG" 2>/dev/null; then
            echo "launch smoke FAILED: a mark kept the trailing space"
            grep "qa mark:" "$LOG" | head -5
            exit 1
        fi
        if ! grep -q 'qa mark: exact="leading" start=24 end=31' \
                "$LOG" 2>/dev/null; then
            echo "launch smoke FAILED: a mark kept the leading space"
            grep "qa mark:" "$LOG" | head -5
            exit 1
        fi
        if ! grep -q 'qa mark: exact="code" start=50 end=54' \
                "$LOG" 2>/dev/null; then
            echo "launch smoke FAILED: a mark on inline code kept its syntax"
            grep "qa mark:" "$LOG" | head -5
            exit 1
        fi
        echo "launch smoke: a mark sits on the words, not on the space" \
             "beside them"
    fi

    # The format bar belongs to the editable page and to nothing else:
    # on while the document can be edited, gone while it is read, and
    # every control reaching a command, since a button whose selector
    # answers nobody is a button that does nothing.
    BAR_EDIT=$(grep "qa format bar edit:" "$LOG" 2>/dev/null | head -1)
    if [ -z "$BAR_EDIT" ]; then
        echo "launch smoke FAILED: no format bar in the trace"
        exit 1
    fi
    BAR_SHOWN=$(printf '%s' "$BAR_EDIT" | grep -o "shown=[0-9]" | cut -d= -f2)
    BAR_HEIGHT=$(printf '%s' "$BAR_EDIT" | grep -o "height=[0-9]*" | cut -d= -f2)
    BAR_CHAIN=$(printf '%s' "$BAR_EDIT" | grep -o "chain=[0-9]" | cut -d= -f2)
    if [ "$BAR_SHOWN" != "1" ] || [ "$BAR_HEIGHT" -lt 30 ]; then
        echo "launch smoke FAILED: the format bar is not on screen in" \
             "edit mode (shown=$BAR_SHOWN height=$BAR_HEIGHT)"
        exit 1
    fi
    if [ "$BAR_CHAIN" != "1" ]; then
        echo "launch smoke FAILED: a format bar control sends a command" \
             "that answers nobody"
        echo "$BAR_EDIT"
        exit 1
    fi
    if ! grep -q "qa format bar view: shown=0" "$LOG" 2>/dev/null; then
        echo "launch smoke FAILED: the format bar stayed up while the" \
             "document was read"
        grep "qa format bar" "$LOG" | head -3
        exit 1
    fi
    echo "launch smoke: the format bar is on the editable page, off the" \
         "page being read, and every control reaches its command" \
         "(height=$BAR_HEIGHT)"
    # Keep the app's trace with the captures, so the artifact carries
    # everything the run said.
    if [ -f "$LOG" ]; then
        cp "$LOG" "$QA_DIR/crash_trace.log"

    # The second picture opened after another one must look like the
    # second picture. The parsed drawing used to be keyed by the block's
    # offset alone, and a standalone SVG sits at the same offset in every
    # file, so a swap quietly kept the first drawing.
    FRESH_H=$(sed -n 's/.*qa svg: fresh .* height=\([0-9]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    SWAP_H=$(sed -n 's/.*qa svg: swap .* height=\([0-9]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    DIAGRAM_H=$(sed -n 's/.*qa svg: picture .* height=\([0-9]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    if [ -z "$FRESH_H" ] || [ -z "$SWAP_H" ]; then
        echo "launch smoke FAILED: the SVG states reported no page height"
        grep "qa svg:" "$LOG" | tail -4
        exit 1
    fi
    if [ "$FRESH_H" != "$SWAP_H" ]; then
        echo "launch smoke FAILED: the swapped SVG kept the first drawing"
        grep "qa svg:" "$LOG" | tail -4
        exit 1
    fi
    if [ -n "$DIAGRAM_H" ] && [ "$DIAGRAM_H" = "$SWAP_H" ]; then
        echo "launch smoke FAILED: the two SVG fixtures draw the same page"
        grep "qa svg:" "$LOG" | tail -4
        exit 1
    fi
    echo "launch smoke: a second SVG shows its own drawing"

    # A click after the wheel: the caret belongs where the click landed,
    # and the page must not move, because the reader clicked a point that
    # was already on screen.
    CLICK_LINE=$(grep -h "qa click-scroll:" "$QA_DIR"/crash_trace.log | tail -1 || true)
    if [ -z "$CLICK_LINE" ]; then
        echo "launch smoke: the click after the wheel was not measured"
        exit 1
    fi
    click_field() {
        printf '%s' "$CLICK_LINE" | grep -o "$1=[0-9]*" | head -1 | cut -d= -f2
    }
    CLICK_SCROLL=$(click_field scroll)
    CLICK_CARET=$(click_field caret)
    CLICK_DIRECT=$(click_field direct)
    CLICK_AFTER=$(click_field scrollAfter)
    if [ "$CLICK_CARET" != "$CLICK_DIRECT" ]; then
        echo "launch smoke: the click put the caret at $CLICK_CARET, the page says $CLICK_DIRECT"
        exit 1
    fi
    if [ "$CLICK_AFTER" != "$CLICK_SCROLL" ]; then
        echo "launch smoke: the click scrolled the page from $CLICK_SCROLL to $CLICK_AFTER"
        exit 1
    fi
    echo "launch smoke: a click after the wheel keeps the page and lands the caret"

    # The three everyday actions, in both views, in edit mode: that is
    # where the reader navigates, and where the arrows were dead.
    KEYS_SRC=$(grep "qa keys source:" "$LOG" | tail -1)
    KEYS_DOC=$(grep "qa keys doc:" "$LOG" | tail -1)
    if [ -z "$KEYS_SRC" ] || [ -z "$KEYS_DOC" ]; then
        echo "launch smoke FAILED: the key runs reported nothing"
        grep "qa keys" "$LOG" | head -6
        exit 1
    fi

    keys_field() {  # $1 = trace line, $2 = field name
        printf '%s' "$1" | grep -o "$2=[0-9]*" | head -1 | cut -d= -f2
    }

    for pair in "source:$KEYS_SRC" "doc:$KEYS_DOC"; do
        NAME=${pair%%:*}
        LINE=${pair#*:}
        EDITING=$(keys_field "$LINE" editing)
        CARET=$(keys_field "$LINE" caret)
        RIGHT=$(keys_field "$LINE" right)
        DOWN=$(keys_field "$LINE" down)
        DOWN2=$(keys_field "$LINE" down2)
        UP=$(keys_field "$LINE" up)
        AFTER=$(keys_field "$LINE" caret_after_type)
        LEN=$(printf '%s' "$LINE" | grep -o "typed_len=[0-9]*->[0-9]*" \
            | cut -d= -f2)
        if [ "$EDITING" != "1" ]; then
            echo "launch smoke FAILED: the $NAME keys were not measured in edit mode"
            echo "$LINE"
            exit 1
        fi
        # Five presses move five graphemes; the anchored paragraph has
        # nothing hidden in front of it, so both views move exactly five
        # bytes.
        if [ "$RIGHT" != "$(( CARET + 5 ))" ]; then
            echo "launch smoke FAILED: five rights in the $NAME view went" \
                 "from $CARET to $RIGHT"
            echo "$LINE"
            exit 1
        fi
        # Down lands on the next visual line: below the caret and no
        # further than a long line away.
        if [ "$DOWN" -le "$CARET" ] || [ "$DOWN" -gt "$(( CARET + 200 ))" ]; then
            echo "launch smoke FAILED: down in the $NAME view did not reach" \
                 "the line below ($CARET -> $DOWN)"
            grep "qa keys rect" "$LOG" | tail -2
            echo "$LINE"
            exit 1
        fi
        # A second Down keeps going, and Up comes back.
        if [ "$DOWN2" -le "$DOWN" ]; then
            echo "launch smoke FAILED: a second down in the $NAME view stopped" \
                 "($DOWN -> $DOWN2)"
            echo "$LINE"
            exit 1
        fi
        if [ "$UP" -ge "$DOWN2" ] || [ "$UP" -lt "$DOWN" ]; then
            echo "launch smoke FAILED: up in the $NAME view did not go back" \
                 "($DOWN2 -> $UP)"
            echo "$LINE"
            exit 1
        fi
        # One typed character is one byte, and the caret follows it.
        FIRST=$(printf '%s' "$LEN" | cut -d- -f1)
        LAST=$(printf '%s' "$LEN" | sed 's/.*>//')
        if [ "$LAST" != "$(( FIRST + 1 ))" ] || [ "$AFTER" != "$(( UP + 1 ))" ]; then
            echo "launch smoke FAILED: typing in the $NAME view went nowhere" \
                 "($LEN, caret $UP -> $AFTER)"
            echo "$LINE"
            exit 1
        fi
        echo "launch smoke: $NAME edit: caret $CARET, right $RIGHT, down" \
             "$DOWN then $DOWN2, up $UP, typed at $AFTER"
    done
    SRC_SCROLL=$(keys_field "$KEYS_SRC" scroll)
    SRC_HEIGHT=$(keys_field "$KEYS_SRC" height)
    SRC_VIEW=$(keys_field "$KEYS_SRC" view)
    # The caret reveal keeps a margin under the last line, so the place
    # lands near the foot of the page rather than exactly on it.
    if [ "$SRC_SCROLL" -lt "$(( (SRC_HEIGHT - SRC_VIEW) * 9 / 10 ))" ]; then
        echo "launch smoke FAILED: the source view did not scroll to the caret"
        echo "$KEYS_SRC"
        exit 1
    fi
    # A walk down the page: ten downs in a row must keep moving the
    # caret. A position between two drawn lines used to have no geometry,
    # and every vertical move from there did nothing at all.
    for label in source doc; do
        WALK=$(grep "qa keys walk $label " "$LOG" 2>/dev/null)
        if [ -z "$WALK" ]; then
            echo "launch smoke FAILED: no walk down the page in the $label view"
            grep "qa keys walk" "$LOG" | head -4
            exit 1
        fi
        PREV=-1
        STUCK=0
        while read -r line; do
            CARET_AT=$(printf '%s' "$line" | grep -o "caret=[0-9]*" | cut -d= -f2)
            if [ "$CARET_AT" -le "$PREV" ]; then
                STUCK=$((STUCK + 1))
                echo "launch smoke FAILED: down stopped in the $label view at $CARET_AT"
                echo "$line"
                exit 1
            fi
            PREV=$CARET_AT
        done <<WALK_EOF
$WALK
WALK_EOF
        LAST=$(printf '%s' "$WALK" | tail -1 | grep -o "caret=[0-9]*" | cut -d= -f2)
        echo "launch smoke: ten downs walk the $label page to $LAST"
    done
    echo "launch smoke: the arrows, the scroll and typing behave in both views"

    # Every navigation type, in edit mode, in both views: the arrows, the
    # word moves, the vertical moves, the line and document edges and the
    # page keys. A type that answers with the offset it started from is a
    # dead key, which is what the reader reports while editing.
    NAV_FOCUS=$(grep "qa nav focus:" "$LOG" 2>/dev/null | tail -1)
    if [ -z "$NAV_FOCUS" ]; then
        echo "launch smoke FAILED: the navigation state reported no focus"
        exit 1
    fi
    # Edit mode comes on while the find field holds the keyboard, the way
    # a reader arrives at the switch after a search. The document has to
    # take the keyboard back, or the arrows edit the field and the page
    # never moves.
    NAV_HOLDS=$(printf '%s' "$NAV_FOCUS" | grep -o "holds=[0-9]*" | cut -d= -f2)
    if [ "$NAV_HOLDS" != "1" ]; then
        echo "launch smoke FAILED: edit mode left the keyboard outside the page"
        echo "$NAV_FOCUS"
        exit 1
    fi
    echo "launch smoke: edit mode takes the keyboard back from the field"

    for label in doc source; do
        NAV_LINE=$(grep "qa nav $label:" "$LOG" 2>/dev/null | tail -1)
        if [ -z "$NAV_LINE" ]; then
            echo "launch smoke FAILED: the $label navigation matrix reported nothing"
            grep "qa nav" "$LOG" | head -4
            exit 1
        fi
        NAV_ANCHOR=$(keys_field "$NAV_LINE" anchor)
        NAV_EDIT=$(keys_field "$NAV_LINE" editing)
        if [ "$NAV_EDIT" != "1" ]; then
            echo "launch smoke FAILED: the $label navigation ran outside edit mode"
            echo "$NAV_LINE"
            exit 1
        fi
        NAV_DEAD=""
        for type in n_r n_l n_sr n_wr n_wl n_dn n_up n_sdn n_lr n_ll n_de n_ds \
                    n_pdn n_pup n_hm n_en; do
            NAV_VALUE=$(keys_field "$NAV_LINE" "$type")
            if [ -z "$NAV_VALUE" ] || [ "$NAV_VALUE" = "$NAV_ANCHOR" ]; then
                NAV_DEAD="$NAV_DEAD $type"
            fi
        done
        if [ -n "$NAV_DEAD" ]; then
            echo "launch smoke FAILED: dead navigation in the $label view:$NAV_DEAD"
            echo "$NAV_LINE"
            exit 1
        fi
        echo "launch smoke: $label navigation, sixteen types, none dead"
    done

    # The caret's place inside its line. An engine that no longer holds
    # the line's measurement answers every offset with the line's start,
    # which put the caret at the beginning of the line on a click and
    # kept it there. An anchor that LineBoundary says is inside a line must
    # be drawn inside it, in both views: the document's paragraphs and the
    # source view's column-wrapped buffer alike.
    for label in doc source; do
        CARET_LINE=$(grep "qa nav caret $label:" "$LOG" 2>/dev/null | tail -1)
        if [ -z "$CARET_LINE" ]; then
            echo "launch smoke FAILED: no caret place reported for the $label view"
            grep "qa nav caret" "$LOG" | head -2
            exit 1
        fi
        CARET_INSET=$(printf '%s' "$CARET_LINE" \
            | grep -o "inset=[0-9.-]*" | cut -d= -f2)
        if ! awk -v v="$CARET_INSET" 'BEGIN { exit !(v > 20) }'; then
            echo "launch smoke FAILED: the $label caret sits at the line start"
            echo "$CARET_LINE"
            exit 1
        fi
        echo "launch smoke: $label caret sits ${CARET_INSET} dip into its line"
    done

    # The shared state drives the shared document controller through
    # one sequence: a typed line, a bold toggle, an applied heading
    # level and an inserted table row. The digest line in the trace is
    # the smoke's hold on it; the cross-platform comparison of the
    # capture and the transcript digests do the rest.
    SHARED_LINE=$(grep "qa shared: bytes=" "$LOG" 2>/dev/null | tail -1)
    if [ -z "$SHARED_LINE" ]; then
        echo "launch smoke FAILED: the shared state ran no commands"
        grep "qa shared" "$LOG" | head -3
        exit 1
    fi
    SHARED_EDITING=$(printf '%s' "$SHARED_LINE" \
        | grep -o "editing=[0-9]*" | cut -d= -f2)
    if [ "$SHARED_EDITING" != "1" ]; then
        echo "launch smoke FAILED: the shared state was not in edit mode"
        echo "$SHARED_LINE"
        exit 1
    fi
    echo "launch smoke: the shared state typed, bolded, re-leveled and added a row"

    # A press on a recent card opens its document; the movement and the
    # release that follow belong to that press and must not leave a
    # selection in the document it opened.
    WCLICK=$(grep "qa welcome-click:" "$LOG" 2>/dev/null | tail -1)
    if [ -z "$WCLICK" ]; then
        echo "launch smoke FAILED: the welcome-click state traced nothing"
        exit 1
    fi
    if ! echo "$WCLICK" | grep -q "cards=[1-9]"; then
        echo "launch smoke FAILED: the welcome screen showed no card to press"
        echo "$WCLICK"
        exit 1
    fi
    if ! echo "$WCLICK" | grep -q "opened=1"; then
        echo "launch smoke FAILED: pressing a card did not open its document"
        echo "$WCLICK"
        exit 1
    fi
    if ! echo "$WCLICK" | grep -q "emptyAfterDrag=1" ||
       ! echo "$WCLICK" | grep -q "emptyAfterRelease=1"; then
        echo "launch smoke FAILED: the press on a card selected text in the document"
        echo "$WCLICK"
        exit 1
    fi
    echo "launch smoke: a press on a recent card selects nothing"

    # The recents page must fit the window and start at its own origin,
    # even when the document behind it was scrolled sideways. The page
    # used to be drawn at the document's scroll position, shifted left
    # and clipped, with a scroller under it.
    BX=$(sed -n 's/.*qa welcome-scrolled: before offset=\([0-9-]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    OX=$(sed -n 's/.*qa welcome-scrolled: after offset=\([0-9-]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    FW=$(sed -n 's/.*after offset=[^ ]* frame=\([0-9-]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    CW=$(sed -n 's/.*after offset=[^ ]* frame=[^ ]* clip=\([0-9-]*\).*/\1/p' \
        "$LOG" 2>/dev/null | tail -1)
    if [ -z "$BX" ] || [ "$BX" -le 0 ]; then
        echo "launch smoke FAILED: the wide page did not scroll sideways"
        grep "qa welcome-scrolled:" "$LOG" | head -4
        exit 1
    fi
    if [ -z "$OX" ] || [ -z "$FW" ] || [ -z "$CW" ]; then
        echo "launch smoke FAILED: the recents page reported no geometry"
        grep "qa welcome-scrolled:" "$LOG" | head -4
        exit 1
    fi
    if [ "$OX" != "0" ] || [ "$FW" -gt "$CW" ]; then
        echo "launch smoke FAILED: the recents page kept the document's scroll"
        grep "qa welcome-scrolled:" "$LOG"
        exit 1
    fi
    echo "launch smoke: the recents page fits the window, at its own origin"

    fi
    if grep -q '\*\*\* crash' "$LOG" 2>/dev/null; then
        echo "launch smoke FAILED: a crash was traced during the QA walk"
        tail -60 "$LOG"
        exit 1
    fi
    shots=$(ls "$QA_DIR"/*.png 2>/dev/null | wc -l | tr -d ' ')
    echo "launch smoke: the QA walk produced $shots state captures"
else
    echo "launch smoke: no showcase fixture (or SMOKE_QA=0), the QA walk was skipped"
fi

# The Finder's route: a cold launch where the file arrives with the
# double click. The Apple event lands before the window exists, so the
# document is open before the screen is built, and the window has to
# show it rather than the recent documents.
COLD_DOC="$(pwd)/tests/fixtures/diagram.svg"
if [ -f "$COLD_DOC" ]; then
    mkdir -p build-mac/qa
    APP_ABS="$(cd "$(dirname "$APP")" && pwd)/$(basename "$APP")"

    # The recent list has to survive this launch. The open path adds the
    # file and saves, and the Finder hands the file over BEFORE
    # didFinishLaunching: a save on top of settings that had not been
    # read yet wrote a one entry list over everything the reader had.
    # Seed three entries and check them again afterwards.
    SETTINGS="$HOME/Library/Application Support/MarkDownIt/settings.json"
    SETTINGS_BACKUP="$HOME/MarkDownIt-settings-backup.json"
    if [ -f "$SETTINGS" ]; then cp "$SETTINGS" "$SETTINGS_BACKUP"; fi
    mkdir -p "$(dirname "$SETTINGS")"
    SEED_ONE="$(pwd)/tests/fixtures/mark-space.md"
    SEED_TWO="$(pwd)/tests/fixtures/two-boxes.svg"
    SEED_THREE="$(pwd)/tests/fixtures/wide-diagram.svg"
    {
        printf '{\n'
        printf '  "fileAssoc": true,\n'
        printf '  "contentWidthMode": 3,\n'
        printf '  "zoomFactor": 2,\n'
        printf '  "outlineWidthDip": 220,\n'
        printf '  "windowFrameX": 40,\n'
        printf '  "windowFrameY": 60,\n'
        printf '  "windowFrameWidth": 1000,\n'
        printf '  "windowFrameHeight": 760,\n'
        printf '  "outlineVisible": true,\n'
        printf '  "recentFiles": ["%s", "%s", "%s"]\n' \
            "$SEED_ONE" "$SEED_TWO" "$SEED_THREE"
        printf '}\n'
    } > "$SETTINGS"

    rm -f "$LOG"
    open -n -a "$APP_ABS" "$COLD_DOC"
    waited=0
    while [ "$waited" -lt 120 ]; do
        if [ -f "$LOG" ] && grep -q "launch: file=" "$LOG"; then break; fi
        sleep 0.5
        waited=$((waited + 1))
    done
    if ! grep -q "launch: file=.*welcome=0" "$LOG" 2>/dev/null; then
        echo "launch smoke FAILED: a document opened at launch was buried under the recent documents"
        tail -40 "$LOG" 2>/dev/null
        pkill -x MarkDownIt 2>/dev/null
        exit 1
    fi
    sleep 1
    ci_screencapture -x "build-mac/qa/cold-open.png" 2>/dev/null || true

    # The settings were read before the document arrived, and the level
    # a document opens at is 100%, whatever the file said.
    IF_LOAD=$(grep -n "willFinishLaunching enter" "$LOG" 2>/dev/null \
        | head -1 | cut -d: -f1)
    IF_OPEN=$(grep -n "^\[.*\] open: " "$LOG" 2>/dev/null | head -1 | cut -d: -f1)
    if [ -z "$IF_LOAD" ]; then
        echo "launch smoke FAILED: the settings were never read at launch"
        tail -20 "$LOG" 2>/dev/null
        pkill -x MarkDownIt 2>/dev/null
        exit 1
    fi
    if [ -n "$IF_OPEN" ] && [ "$IF_LOAD" -gt "$IF_OPEN" ]; then
        echo "launch smoke FAILED: the document opened before the settings were read"
        pkill -x MarkDownIt 2>/dev/null
        exit 1
    fi
    if ! grep -q "launch: file=.*zoom=100" "$LOG" 2>/dev/null; then
        echo "launch smoke FAILED: a document opened at launch did not start at 100%"
        grep "launch: file=" "$LOG" 2>/dev/null
        pkill -x MarkDownIt 2>/dev/null
        exit 1
    fi

    # The three seeded entries are still there, and the file just opened
    # is at the front.
    for seed in "$SEED_ONE" "$SEED_TWO" "$SEED_THREE"; do
        if ! grep -qF "$seed" "$SETTINGS"; then
            echo "launch smoke FAILED: a cold launch dropped a recent file" \
                 "from the list ($seed)"
            cat "$SETTINGS" 2>/dev/null
            pkill -x MarkDownIt 2>/dev/null
            exit 1
        fi
    done
    if ! grep -qF "$COLD_DOC" "$SETTINGS"; then
        echo "launch smoke FAILED: the document opened at launch is not in the recent list"
        cat "$SETTINGS" 2>/dev/null
        pkill -x MarkDownIt 2>/dev/null
        exit 1
    fi
    echo "launch smoke: a cold launch keeps the recent list and opens at 100%"

    cp "$LOG" "build-mac/qa/cold-open-trace.log" 2>/dev/null || true
    pkill -x MarkDownIt 2>/dev/null
    sleep 1
    if [ -f "$SETTINGS_BACKUP" ]; then
        cp "$SETTINGS_BACKUP" "$SETTINGS"
        rm -f "$SETTINGS_BACKUP"
    fi
fi
