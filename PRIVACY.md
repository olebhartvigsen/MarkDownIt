# Privacy

MarkDownIt opens local files and renders them without uploading the document.
Nothing about a document is sent by the editor: not its path, title, text or size.
A Markdown document can reference remote images, and opening such an image
causes the image service to request that URL.

The app also sends one anonymous analytics event at launch unless it is turned
off in Settings. This event does not contain the document or file metadata.

## What is sent

At launch the app sends **one** event to Aptabase, an open-source analytics
service, on the EU region:

| Field | Example | Why |
|---|---|---|
| `eventName` | `app_start` | that the app started |
| `timestamp` | `2026-11-26T10:15:30.123Z` | when, in UTC |
| `sessionId` | 32 random hex characters | to tell one launch from another |
| `osName` | `Windows` or `macOS` | which build you run |
| `osVersion` | `10.0.22631` | which OS version |
| `appVersion` | `0.2.3` | which release |
| `sdkVersion` | `markdownit-cpp@1` | which client library, a constant the service requires |
| `locale` | `da-DK` | which language the system is in |
| `isDebug` | `false` | whether this is a development build |

That is the whole payload. There is no account, no device id, no MAC address,
no hardware fingerprint, and no identifier that survives a restart: the session
id is drawn from the OS entropy source on every launch and thrown away when the
app quits.

## Why

The counts answer one question that downloads cannot: whether anyone actually
opens the app, and on which platform. Nothing in them can be used to identify a
person.

## Turning it off

The switch is in **Settings > Privacy** on both Windows and macOS. It is labeled
**Send anonymous usage statistics**.

Turning it off stops all sending immediately and permanently for that machine.
Nothing is queued and nothing is retried.

The preference is stored with the rest of the app's settings: the registry on
Windows, `~/Library/Application Support/MarkDownIt/settings.json` on macOS.

## Builds and tests send nothing

A build, a test run or a capture run must not report from the machine that
builds the app, and it does not. Two environment variables veto the event
inside `analytics::TrackAppStart`, so no shell and no test has to remember it:

| Variable | Who sets it |
|---|---|
| `MARKDOWNIT_NO_ANALYTICS` | both CI workflows, the mac launch smoke, the Windows capture walk |
| `DO_NOT_TRACK` | anything that follows the do-not-track convention |

`0` and an empty value mean "carry on", so a wrapper that expands an unset
variable does not silence a real launch by accident.

The pipelines also opt out of the telemetry their own toolchains would send:
`DOTNET_CLI_TELEMETRY_OPTOUT` and `POWERSHELL_TELEMETRY_OPTOUT` for the
installer build, `NPM_CONFIG_UPDATE_NOTIFIER` for the office oracle, and
`HOMEBREW_NO_ANALYTICS` for the Homebrew step.

`tools/check_no_telemetry.py` is the gate: it fails when a workflow drops the
veto, when a harness that starts the app stops setting it, or when a second
place in the tree writes out the Aptabase endpoint.

## What the service sees

The request goes to `eu.aptabase.com`, which receives the payload above plus
whatever any HTTP request carries: the source IP address of your connection and
the standard request headers. Aptabase is self-hostable and its source is
public; its own privacy terms apply to the hosted service.

## Read the code

The payload is built in `src/analytics.cpp` and the one request is made through
`platform::TelemetrySink` (`src/platform/seams.h`), implemented in
`src/windows/telemetry_win.cpp` and `src/macos/telemetry_mac.mm`. The tests in
`tests/analytics_test.cpp` pin the payload, including a case that fails if a
document field ever appears in it.
