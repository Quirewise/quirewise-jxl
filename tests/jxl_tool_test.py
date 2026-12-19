#!/usr/bin/env python3
"""CLI smoke test for jxltool (uses only the public command surface)."""

from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path


def run(tool: str, *args: str):
    return subprocess.run(
        [tool, *args],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        timeout=60,
    )


def expect(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: jxl_tool_test.py <jxltool> <data-dir>", file=sys.stderr)
        return 2
    tool = sys.argv[1]
    data = Path(sys.argv[2])
    g08 = data / "ci" / "image" / "jxl_lossless_32x24.jxl"
    ref = data / "ci" / "image" / "jxl_lossless_32x24.rgb24"
    gray = data / "ci" / "image" / "jxl_gray_16x16_random.jxl"
    gray_ref = data / "ci" / "image" / "jxl_gray_16x16_random.rgb24"
    jxlp = data / "container" / "jxl_lossless_32x24_jxlp.jxl"
    lossy = data / "unsupported" / "vardct_lossy_32x24.jxl"
    alpha = data / "unsupported" / "alpha_rgba_16x16.jxl"

    with tempfile.TemporaryDirectory(prefix="qwjxl-tool-") as tmp:
        tmpdir = Path(tmp)

        r = run(tool, "--version")
        expect(r.returncode == 0, "--version exit code")
        expect("jxltool 0.9.0" in r.stdout and "abi 1" in r.stdout,
               "--version output")

        r = run(tool, "probe", str(g08))
        expect(r.returncode == 0 and "probe: 1" in r.stdout, "probe known")

        r = run(tool, "info", str(g08))
        expect(r.returncode == 0, "info known exit")
        for needle in ("size: 32x24", "channels: 3", "bits_per_sample: 8",
                       "modular: 1", "decodable: 1", "container: 0"):
            expect(needle in r.stdout, "info known: " + needle)

        out_rgb = tmpdir / "g08.rgb"
        r = run(tool, "decode", str(g08), str(out_rgb))
        expect(r.returncode == 0, "decode known exit")
        expect(out_rgb.read_bytes() == ref.read_bytes(),
               "decode known matches reference")

        out_jxlp = tmpdir / "jxlp.rgb"
        r = run(tool, "decode", str(jxlp), str(out_jxlp))
        expect(r.returncode == 0, "decode jxlp exit")
        expect(out_jxlp.read_bytes() == ref.read_bytes(),
               "decode jxlp matches reference")

        out_gray = tmpdir / "gray.rgb"
        r = run(tool, "decode", str(gray), str(out_gray))
        expect(r.returncode == 0, "decode gray exit")
        expect(out_gray.read_bytes() == gray_ref.read_bytes(),
               "decode gray matches reference")

        r = run(tool, "info", str(alpha))
        expect(r.returncode == 0 and "alpha: 1" in r.stdout and
               "decodable: 0" in r.stdout, "inspect alpha flags")

        r = run(tool, "decode", str(lossy), str(tmpdir / "lossy.rgb"))
        expect(r.returncode == 4, "lossy decode rejected with format code")
        expect("unsupported" in r.stderr, "lossy rejection message")

        # Encode the reference RGB24 and decode it again with the same tool.
        encoded = tmpdir / "roundtrip.jxl"
        r = run(tool, "encode", "rgb", "32", "24", str(ref), str(encoded))
        expect(r.returncode == 0, "encode exit")
        raw = encoded.read_bytes()
        expect(raw[:2] == b"\xff\x0a", "encode writes codestream signature")

        decoded = tmpdir / "roundtrip.rgb"
        r = run(tool, "decode", str(encoded), str(decoded))
        expect(r.returncode == 0, "roundtrip decode exit")
        expect(decoded.read_bytes() == ref.read_bytes(),
               "roundtrip pixels match")

        r = run(tool, "encode", "bogus", "1", "1", str(ref), str(encoded))
        expect(r.returncode == 2, "unknown encode format is a usage error")

        r = run(tool, "decode", str(tmpdir / "missing.jxl"), str(decoded))
        expect(r.returncode == 5, "missing input is an io error")

    print("jxl_tool_test: ok")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print("FAIL: {}".format(exc), file=sys.stderr)
        raise SystemExit(1)
