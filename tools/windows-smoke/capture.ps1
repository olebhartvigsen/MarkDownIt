# The Windows half of the capture pipeline: launch the app with the QA
# state walk, photograph the screen on every state announcement, and
# record each state's document rectangle next to the capture. The mac
# smoke (tools/macos-smoke/launch_smoke.sh) does the same thing with
# screencapture, and tools/compare_platform_captures.py compares the
# two sets.
#
# Usage:
#   powershell -File tools/windows-smoke/capture.ps1 `
#       -Exe build/Release/MarkDownIt.exe `
#       -Doc tests/fixtures/layout-showcase.md
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Doc,
    [string]$OutDir = "build-win/qa",
    [int]$TimeoutSeconds = 300,
    # A comma list of states for a partial run (the site screenshots). Empty
    # runs the full walk and every assertion below. PowerShell names are not
    # case sensitive, so this cannot be called $States next to the list.
    [string]$OnlyStates = "",
    # Maximize the window before the walk starts. Used with -OnlyStates so a
    # site screenshot shows the app on a large, empty screen.
    [switch]$Maximize
)

# Screen capture policy: screenshots are allowed in the build pipeline
# (GitHub Actions) and on a developer machine that opts in with
# MARKDOWNIT_ALLOW_LOCAL_CAPTURE=1. The script stops here anywhere else,
# before it touches the screen. The same rule is enforced by
# tools/check_capture_policy.py.
function Test-CiCapturePolicy {
    if ($env:GITHUB_ACTIONS -eq "true" -and $env:RUNNER_OS) { return $true }
    return ($env:MARKDOWNIT_ALLOW_LOCAL_CAPTURE -eq "1")
}
if (-not (Test-CiCapturePolicy)) {
    Write-Host "capture policy: screenshots run in the build pipeline (GITHUB_ACTIONS=true) or with MARKDOWNIT_ALLOW_LOCAL_CAPTURE=1. Nothing was captured."
    exit 3
}

$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

if (Test-Path $OutDir) { Remove-Item -Recurse -Force $OutDir }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$log = (Resolve-Path $OutDir).Path + "\walk.log"

# The app walks the states the comparison covers on both platforms.
# shared runs last: it types into the document, so every state that
# must see the pristine page comes first.
$states = @("doc", "find", "edit", "outline", "source", "lines-on", "lower", "end", "tail", "tail2",
            "dark", "welcome-dark", "print-pages", "shared", "csv-pinned", "csv-find",
            "settings-general", "settings-appearance", "settings-documents",
            "settings-privacy", "settings-about", "settings-dark",
            "json-tree", "json-find", "csv-edit", "json-edit", "json-return",
            "diagram-sequence", "diagram-gantt", "diagram-pie", "diagram-state",
            "diagram-pie-uneven", "diagram-pie-many")
if ($OnlyStates) { $states = @($OnlyStates -split "," | Where-Object { $_ }) }
$env:MARKDOWNIT_QA_STATES = ($states -join ",")
$env:MARKDOWNIT_QA_LOG = $log
# The app sends one launch event by default. The veto is read inside
# analytics::TrackAppStart (src/analytics.cpp), so this keeps the capture run
# silent at the wire, on CI and on a developer's machine alike.
$env:MARKDOWNIT_NO_ANALYTICS = "1"
# The print-pages state writes the document's print pages as a PDF here,
# the same file the mac smoke writes, so the shared writer is exercised on
# both runners and the assertions below hold the pages it made.
$env:MARKDOWNIT_QA_PDF = (Resolve-Path $OutDir).Path + "\print-pages.pdf"

# A site run starts the app several times in a row. A copy that is still
# closing would take the new window, so end any before the next one starts.
if ($Maximize) {
    Get-Process -Name MarkDownIt -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 2
}

# The app opens the document it was given on the command line.
$exePath = (Resolve-Path $Exe).Path
$docPath = (Resolve-Path $Doc).Path
$proc = Start-Process -FilePath $exePath -ArgumentList "`"$docPath`"" -PassThru

if ($Maximize) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public class CaptureWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    // The first visible, sizeable top-level window that belongs to the process.
    public static IntPtr Find(int pid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate (IntPtr h, IntPtr l) {
            int p;
            GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h)) {
                RECT r;
                GetWindowRect(h, out r);
                if (r.R - r.L > 300 && r.B - r.T > 200) { found = h; return false; }
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
"@
    # The window needs a moment to exist, and a maximize sent too early is
    # lost, so ask until the window really covers the work area.
    $screenW = [System.Windows.Forms.SystemInformation]::VirtualScreen.Width
    function Get-AppWindow {
        return [CaptureWin]::Find($proc.Id)
    }
    # The app applies its saved window placement a moment after the window
    # appears, which undoes an early maximize. So the check runs again right
    # before every picture, and again here once the window has settled.
    function Ensure-Maximized {
        $h = Get-AppWindow
        $r = New-Object CaptureWin+RECT
        for ($k = 0; $k -lt 20 -and $h -ne [IntPtr]::Zero; $k++) {
            [void][CaptureWin]::GetWindowRect($h, [ref]$r)
            if (($r.R - $r.L) -ge ($screenW - 20)) { break }
            [void][CaptureWin]::ShowWindow($h, 3)
            Start-Sleep -Milliseconds 500
        }
        return $r
    }
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 60 -and $hwnd -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 250
        $hwnd = Get-AppWindow
    }
    Start-Sleep -Seconds 2
    $wr = Ensure-Maximized
    Write-Host "windows smoke: window rect $($wr.L),$($wr.T),$($wr.R),$($wr.B) (screen width $screenW)"
}

function Capture-Screen([string]$path) {
    # Second check at the point of use, in case the code above is moved.
    if (-not (Test-CiCapturePolicy)) { throw "capture policy: not in the build pipeline" }
    $bounds = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $bmp = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty,
                      $bounds.Size)
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose()
    $bmp.Dispose()
}

$seen = @{}
$rects = @()
$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
while ((Get-Date) -lt $deadline) {
    if (Test-Path $log) {
        $lines = Get-Content $log
        foreach ($state in $states) {
            if ($seen.ContainsKey($state)) { continue }
            $hit = $lines |
                Where-Object { $_ -match "^qa state ready: $state " } |
                Select-Object -First 1
            if ($hit) {
                # One beat for the state to settle on the screen, then
                # the picture.
                Start-Sleep -Milliseconds 600
                if ($Maximize) { [void](Ensure-Maximized); Start-Sleep -Milliseconds 600 }
                Capture-Screen (Join-Path $OutDir "$state.png")
                $rect = ($hit -split " rect=")[1]
                $rects += "$state $rect"
                if ($Maximize) {
                    $wr = New-Object CaptureWin+RECT
                    [void][CaptureWin]::GetWindowRect((Get-AppWindow), [ref]$wr)
                    Add-Content -Path (Join-Path $OutDir "window.txt") -Value "$state $($wr.L),$($wr.T),$($wr.R),$($wr.B)"
                }
                $seen[$state] = $true
                Write-Host "windows smoke: captured $state.png ($rect)"
            }
        }
        if ($lines -match "^qa states done$") { break }
    }
    if ($proc.HasExited) { break }
    Start-Sleep -Milliseconds 500
}

Set-Content -Path (Join-Path $OutDir "rects.txt") -Value $rects

# Keep the app's own trace with the captures: it names every state and
# carries the startup argument and any diagnostic, so the artifact
# explains what the run did even when it succeeded.
$appTrace = Join-Path $env:LOCALAPPDATA "MarkDownIt\crash_trace.log"
if (Test-Path $appTrace) {
    Copy-Item $appTrace (Join-Path $OutDir "crash_trace.log") -ErrorAction SilentlyContinue
}

# The walk quits the app itself when it is done; close it either way so
# the runner never hangs on a stray window.
if (-not $proc.HasExited) {
    if (-not $proc.WaitForExit(8000)) { $proc.Kill() }
}

$trace = Join-Path $env:LOCALAPPDATA "MarkDownIt\crash_trace.log"
$finished = $false
if (Test-Path $log) {
    $finished = [bool](Get-Content $log | Where-Object {
        $_ -match "^qa states done$"
    })
}
$missing = @($states | Where-Object { -not $seen.ContainsKey($_) })
$exitText = if ($proc.HasExited) { $proc.ExitCode } else { "still running" }

if ($missing.Count -gt 0 -or -not $finished) {
    Write-Host "windows smoke FAILED: missing captures: $($missing -join ', '); walk finished: $finished; exit: $exitText"
    if (Test-Path $log) { Get-Content $log -Tail 30 }
    if (Test-Path $trace) {
        Write-Host "crash trace tail:"
        Get-Content $trace -Tail 40
    }
    exit 1
}

Write-Host "windows smoke: captured $($seen.Count) states (exit $exitText)"

# A partial run photographs the states it was asked for. The checks below are
# about the layout showcase fixture, so they only apply to the full walk.
if ($OnlyStates) { exit 0 }

# Pagination: the print-pages state wrote the print PDF through the shared
# writer. More than one page and a file with bytes are what the mac smoke
# asserts on the same fixture; a writer that dies quietly fails here
# instead of passing as a missing file.
if (Test-Path $log) {
    $printLine = Get-Content $log | Where-Object {
        $_ -match "^qa print-pages:"
    } | Select-Object -First 1
    $printPages = if ($printLine) {
        ([regex]"pages=(\d+)").Match($printLine).Groups[1].Value
    } else { "" }
    if (-not $printPages) {
        Write-Host "windows smoke FAILED: the print-pages state reported no page count"
        exit 1
    }
    if ([int]$printPages -lt 2) {
        Write-Host "windows smoke FAILED: the showcase document paginated into $printPages page(s)"
        Write-Host $printLine
        exit 1
    }
    if (-not (Test-Path $env:MARKDOWNIT_QA_PDF) -or
        -not ((Get-Item $env:MARKDOWNIT_QA_PDF).Length -gt 0)) {
        Write-Host "windows smoke FAILED: the print-pages state wrote no PDF"
        Write-Host $printLine
        exit 1
    }
}

# Find in a table document: the csv-find state searched a word that is
# plainly in a cell. A search that cannot see cell text reports zero, so
# the count is the assertion, not the picture alone.
if (Test-Path $log) {
    $findLine = Get-Content $log | Where-Object {
        $_ -match "^qa csv-find:"
    } | Select-Object -First 1
    $matches = if ($findLine) {
        ([regex]"matches=(\d+)").Match($findLine).Groups[1].Value
    } else { "" }
    if (-not $matches) {
        Write-Host "windows smoke FAILED: the csv-find state reported no match count"
        exit 1
    }
    if ([int]$matches -lt 1) {
        Write-Host "windows smoke FAILED: Find found no match in the visible cell ($findLine)"
        exit 1
    }
}


# A .json tree with one node folded: the json-tree state reports the rows
# it drew, and json-find searches a word that only lives inside the folded
# subtree, so zero matches is the assertion. Find on a collapsed node is
# supposed to find nothing; a count above zero means it searched text the
# reader cannot see.
if (Test-Path $log) {
    $jsonTree = Get-Content $log | Where-Object { $_ -match "^qa json-tree:" } |
        Select-Object -First 1
    if (-not $jsonTree) {
        Write-Host "windows smoke FAILED: the json-tree state reported no rows"
        exit 1
    }
    $jsonFind = Get-Content $log | Where-Object { $_ -match "^qa json-find:" } |
        Select-Object -First 1
    $jsonMatches = if ($jsonFind) {
        ([regex]"matches=(\d+)").Match($jsonFind).Groups[1].Value
    } else { "" }
    if ($jsonMatches -ne "0") {
        Write-Host "windows smoke FAILED: Find counted text inside a folded JSON node ($jsonFind)"
        exit 1
    }
}

# The state of an edit in progress (plan 2026-11-29): csv-edit typed two
# characters into a named cell, and json-edit typed two characters into a
# value in the JSON source view (owner decision, 2026-11-30). Each state
# logs the count on either side of its edit, so a state whose edit silently
# stopped happening fails on the numbers instead of passing as a quiet
# frame.
if (Test-Path $log) {
    $csvEdit = Get-Content $log | Where-Object { $_ -match '^qa csv-edit:' } |
        Select-Object -First 1
    if (-not $csvEdit) {
        Write-Host "windows smoke FAILED: the csv-edit state reported nothing"
        exit 1
    }
    $editChars = ([regex]'chars=(\d+)').Match($csvEdit).Groups[1].Value
    if ($editChars -ne '2') {
        Write-Host "windows smoke FAILED: the csv-edit state did not type two characters ($csvEdit)"
        exit 1
    }
    $cellSpan = [regex]'cell=(\d+)->(\d+)'
    $cellMatch = $cellSpan.Match($csvEdit)
    if (-not $cellMatch.Success -or
        [int]$cellMatch.Groups[2].Value -ne ([int]$cellMatch.Groups[1].Value + 2)) {
        Write-Host "windows smoke FAILED: the typed characters are not in the cell ($csvEdit)"
        exit 1
    }
    $jsonEdit = Get-Content $log | Where-Object { $_ -match '^qa json-edit:' } |
        Select-Object -First 1
    if (-not $jsonEdit) {
        Write-Host "windows smoke FAILED: the json-edit state reported nothing"
        exit 1
    }
    $editChars = ([regex]'chars=(\d+)').Match($jsonEdit).Groups[1].Value
    if ($editChars -ne '2') {
        Write-Host "windows smoke FAILED: the json-edit state did not type two characters ($jsonEdit)"
        exit 1
    }
    $byteSpan = [regex]'bytes=(\d+)->(\d+)'
    $byteMatch = $byteSpan.Match($jsonEdit)
    if (-not $byteMatch.Success -or
        [int]$byteMatch.Groups[2].Value -ne ([int]$byteMatch.Groups[1].Value + 2)) {
        Write-Host "windows smoke FAILED: the json-edit characters are not in the buffer ($jsonEdit)"
        exit 1
    }
    Write-Host "windows smoke: csv-edit typed two characters ($cellMatch), json-edit typed two ($byteMatch)"

    # json-return walks one .json through both directions: tree, source view,
    # tree again. The row count and the three view flags fail a source view
    # that outlives edit mode (the regression of 2026-11-30) on the numbers,
    # so the frame only has to show the tree it came back to.
    $jsonReturn = Get-Content $log | Where-Object { $_ -match '^qa json-return:' } |
        Select-Object -First 1
    if (-not $jsonReturn) {
        Write-Host "windows smoke FAILED: the json-return state reported nothing"
        exit 1
    }
    if ($jsonReturn -notmatch 'rows=(\d+) view=0 edit=1 back=0') {
        Write-Host "windows smoke FAILED: a .json did not return to its tree ($jsonReturn)"
        exit 1
    }
    if ([int](([regex]'rows=(\d+)').Match($jsonReturn)).Groups[1].Value -lt 3) {
        Write-Host "windows smoke FAILED: the json-return tree drew no rows ($jsonReturn)"
        exit 1
    }
    Write-Host "windows smoke: a .json returns to its tree after an edit ($jsonReturn)"
}

# The gutter counts: the source view always numbers its lines, a CSV
# table numbers the source lines its rows came from, and the lines-on
# state numbers the rendered document's own lines with the setting on.
# The walk logs all three counts, so a column that stopped drawing fails
# here instead of passing as a quiet frame.
if (Test-Path $log) {
    $srcLine = Get-Content $log | Where-Object { $_ -match "^qa source:" } |
        Select-Object -First 1
    $srcCount = if ($srcLine) {
        ([regex]"lines=(\d+)").Match($srcLine).Groups[1].Value
    } else { "" }
    if (-not $srcCount) {
        Write-Host "windows smoke FAILED: the source state reported no line count"
        exit 1
    }
    if ([int]$srcCount -lt 20) {
        Write-Host "windows smoke FAILED: the source view numbered only $srcCount lines ($srcLine)"
        exit 1
    }
    $docLine = Get-Content $log | Where-Object { $_ -match "^qa lines-on:" } |
        Select-Object -First 1
    $docCount = if ($docLine) {
        ([regex]"lines=(\d+)").Match($docLine).Groups[1].Value
    } else { "" }
    if (-not $docCount) {
        Write-Host "windows smoke FAILED: the lines-on state reported no line count"
        exit 1
    }
    if ([int]$docCount -lt 20) {
        Write-Host "windows smoke FAILED: the rendered document numbered only $docCount lines ($docLine)"
        exit 1
    }
    $csvNumbers = Get-Content $log | Where-Object { $_ -match "^qa csv-find:" } |
        Select-Object -First 1
    $csvRows = if ($csvNumbers) {
        ([regex]"rows=(\d+)").Match($csvNumbers).Groups[1].Value
    } else { "" }
    $csvFirst = if ($csvNumbers) {
        ([regex]"first=(\d+)").Match($csvNumbers).Groups[1].Value
    } else { "" }
    $csvLast = if ($csvNumbers) {
        ([regex]"last=(\d+)").Match($csvNumbers).Groups[1].Value
    } else { "" }
    if (-not $csvRows -or [int]$csvRows -lt 2 -or $csvFirst -ne "1") {
        Write-Host "windows smoke FAILED: the CSV table did not report its row numbers ($csvNumbers)"
        exit 1
    }
    if ([int]$csvLast -le [int]$csvFirst) {
        Write-Host "windows smoke FAILED: the CSV rows did not advance past line one ($csvNumbers)"
        exit 1
    }
}

# The walk log holds what each state reported (the pinned band's height among
# them); the CI log is the only place a Windows-only difference can be read.
if (Test-Path $log) {
    Write-Host "walk log:"
    Get-Content $log | ForEach-Object { Write-Host "  $_" }
}
exit 0
