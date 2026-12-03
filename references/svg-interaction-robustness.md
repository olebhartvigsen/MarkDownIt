
## SVG interaction fuzz and robustness

The shared fuzz runner mutates each SVG fixture with a fixed seed, 2,000 cases
per fixture, and verifies bounded load, hit-test and three-second animation
passes. The AddressSanitizer and UndefinedBehaviorSanitizer job runs the shared
SVG suites, fuzz suite and interaction dump with no wall-clock assertions.
