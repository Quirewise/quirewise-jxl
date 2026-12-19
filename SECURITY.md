# Security policy

## Supported versions

| Version | Supported |
|---|---|
| 0.9.x | yes |

## Reporting a vulnerability

Report suspected memory-safety or denial-of-service issues privately to the
maintainers (open a GitHub security advisory on this repository, or email the
address listed in the organisation profile). Please do not open a public issue
before a fix is available.

Include the smallest input that reproduces the problem, the build flags and
the platform. Compressed streams that trigger a crash, an out-of-bounds access
or an unbounded allocation are all in scope.

## Design notes

- The decoder works from a single caller-provided input buffer and checks
  every read against the remaining length. Truncated input returns
  `QWJXL_ERR_MALFORMED`.
- Dimensions are bounded (4096 per side) and decoded output is capped at
  128 MiB; the output-size check runs before per-channel buffers are
  allocated.
- Entropy tables are bounded: at most 256 histograms, 1024 contexts, 4096 MA
  tree nodes, 64 transforms, and 256-symbol alphabets. Context-map and
  histogram indices are range-checked.
- Unsupported features return `QWJXL_ERR_UNSUPPORTED`; the decoder never
  returns a partially decoded image as success. Every failure path releases
  the allocations made so far and zeroes the output image.
- The fuzz smoke suite truncates and mutates the committed fixtures and
  containers, asserting that no failure returns a buffer and that no crash
  occurs.
- The build links only the C standard library and uses no runtime code
  generation, environment access, network access or system fonts.
