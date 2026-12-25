# Windows SVG Interaction QA Notes

Run the QA state walk in CI, or locally with `MARKDOWNIT_ALLOW_LOCAL_CAPTURE=1`, as the capture policy allows.

The SVG interaction states are:

- `svg-base`, `svg-hover`, `svg-active`, `svg-focus`, `svg-link-fragment`
- `svg-anim-0`, `svg-anim-mid`, `svg-anim-end`
- `svg-filter-a`, `svg-filter-all`, `svg-target-b`
- `svg-toggle-on`, `svg-toggle-off`, `svg-edit-mode-base`
- `svg-hover-routed`, `svg-focus-routed`, `svg-filter-a-routed`
- `svg-print`

Release candidates are checked on real hardware for mouse and trackpad hover,
high DPI and mixed DPI monitors, focus-ring visibility, dark mode and a ten-minute
animation run with the timer stopped on minimize.
