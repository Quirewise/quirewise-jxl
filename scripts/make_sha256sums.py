#!/usr/bin/env python3
"""Generate or verify the SHA256SUMS release manifest for quirewise-jxl.

Usage:
  python scripts/make_sha256sums.py <directory>
      Writes <directory>/SHA256SUMS listing every regular file under
      <directory> (except SHA256SUMS itself), sorted by relative path, in the
      standard `sha256sum` text format: "<hex>  <relative/path>".

  python scripts/make_sha256sums.py --verify <directory>
      Verifies every entry in <directory>/SHA256SUMS. Missing files, malformed
      lines and hash mismatches are reported and cause exit code 1.

The release workflow runs the generate step on the assembled package
directory and publishes the resulting SHA256SUMS next to the archives.
"""

from __future__ import annotations

import hashlib
import sys
from pathlib import Path


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def generate(directory: Path) -> int:
    manifest = directory / "SHA256SUMS"
    files = sorted(
        p for p in directory.rglob("*") if p.is_file() and p != manifest
    )
    lines = []
    for path in files:
        rel = path.relative_to(directory).as_posix()
        lines.append("{}  {}\n".format(sha256_file(path), rel))
    manifest.write_text("".join(lines), encoding="utf-8", newline="\n")
    print("wrote {} ({} entries)".format(manifest, len(lines)))
    return 0


def verify(directory: Path) -> int:
    manifest = directory / "SHA256SUMS"
    if not manifest.is_file():
        print("missing {}".format(manifest), file=sys.stderr)
        return 1
    problems = 0
    checked = 0
    for number, raw in enumerate(
        manifest.read_text(encoding="utf-8").splitlines(), start=1
    ):
        line = raw.rstrip("\r\n")
        if not line:
            continue
        if "  " not in line:
            print("line {}: malformed".format(number), file=sys.stderr)
            problems += 1
            continue
        expected, rel = line.split("  ", 1)
        target = directory / rel
        if not target.is_file():
            print("line {}: missing file {}".format(number, rel), file=sys.stderr)
            problems += 1
            continue
        actual = sha256_file(target)
        if actual != expected:
            print(
                "line {}: hash mismatch for {} (expected {}, got {})".format(
                    number, rel, expected, actual
                ),
                file=sys.stderr,
            )
            problems += 1
        checked += 1
    if problems:
        print("verify failed: {} problem(s)".format(problems), file=sys.stderr)
        return 1
    print("verify ok: {} file(s)".format(checked))
    return 0


def main(argv: list[str]) -> int:
    if len(argv) == 3 and argv[1] == "--verify":
        return verify(Path(argv[2]))
    if len(argv) == 2 and not argv[1].startswith("-"):
        directory = Path(argv[1])
        if not directory.is_dir():
            print("not a directory: {}".format(directory), file=sys.stderr)
            return 2
        return generate(directory)
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
