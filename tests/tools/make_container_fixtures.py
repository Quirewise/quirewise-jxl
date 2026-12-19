#!/usr/bin/env python3
"""Build the JXL container test fixtures from a bare codestream.

This is a fixture-authoring helper, not used by tests or CI. It only wraps an
existing codestream (for example the CC0-1.0 corpus sample) in ISO/IEC
18181-2 boxes; it does not encode pixels.

Usage:
  python tests/tools/make_container_fixtures.py \
      <input.jxl> <out_jxlc.jxl> <out_jxlp.jxl>
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

SIGNATURE_BOX = bytes.fromhex("0000000c4a584c200d0a870a")


def box(box_type: bytes, payload: bytes) -> bytes:
    return struct.pack(">I", 8 + len(payload)) + box_type + payload


def ftyp_box() -> bytes:
    return box(b"ftyp", b"jxl " + struct.pack(">I", 0) + b"jxl ")


def jxll_box(level: int = 5) -> bytes:
    return box(b"jxll", bytes([level]))


def make_jxlc(codestream: bytes) -> bytes:
    return SIGNATURE_BOX + ftyp_box() + jxll_box(5) + box(b"jxlc", codestream)


def make_jxlp(codestream: bytes) -> bytes:
    # Three partial codestream boxes, one metadata box between pieces to
    # exercise box skipping and reassembly.
    a = len(codestream) // 3
    b = (2 * len(codestream)) // 3
    pieces = [codestream[:a], codestream[a:b], codestream[b:]]
    out = bytearray()
    out += SIGNATURE_BOX + ftyp_box() + jxll_box(5)
    for i, piece in enumerate(pieces):
        seq = i | (0x80000000 if i == len(pieces) - 1 else 0)
        out += box(b"jxlp", struct.pack(">I", seq) + piece)
        if i == 0:
            out += box(b"xml ", b"<xmpmeta/>")
    return bytes(out)


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    src = Path(sys.argv[1]).read_bytes()
    if src[:2] != b"\xff\x0a":
        print("input is not a bare JXL codestream", file=sys.stderr)
        return 2
    Path(sys.argv[2]).write_bytes(make_jxlc(src))
    Path(sys.argv[3]).write_bytes(make_jxlp(src))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
