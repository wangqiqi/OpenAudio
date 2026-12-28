#!/usr/bin/env python3
"""Generate the guard-rejection fixtures under samples/testdata/formats/.

SPRINT-010 (TASK-354): the WAV/AIFF decode cap cannot be triggered by a
small file — the truncation guards pin declared sizes to the real input,
so tripping the 1 GiB cap needs >256 MB of genuine PCM. What a small file
CAN pin is the guards themselves: these fixtures declare hostile sizes and
must be rejected by the guard (not the cap) with StatusCode::IoError. The
cap arithmetic is pinned separately by the helper unit test in
tests/unit/test_audiocodecs.cpp.

Hand-rolled writers (deterministic, no randomness, no third-party modules —
regenerate and re-pin with `sha256sum`):

    reject_wav_huge_data_size.wav   data chunk declares 0x7FFFFFFF bytes
                                    inside a 48-byte file — the reader must
                                    report "wav: truncated chunk"
    reject_aiff_ssnd_mismatch.aiff  COMM claims 1000 sample frames, SSND
                                    carries 10 — the reader must report
                                    "aiff: SSND length disagrees with COMM"

The AIFF writer mirrors gen_aiff_fixtures.py (same big-endian chunk
layout); extended_80 is duplicated here on purpose so this rejection-fixture
generator stays self-contained and never imports the tone generator.

Usage (from the repo root):

    python3 tests/unit/gen_oom_fixtures.py

Then refresh samples/testdata/SHA256SUMS and re-run oa_test_audiocodecs.
"""

import os
import struct

OUT_DIR = os.path.join("samples", "testdata", "formats")


def be_u16(v):
    return struct.pack(">H", v)


def be_u32(v):
    return struct.pack(">I", v)


def extended_80(value):
    """Encode `value` as an 80-bit IEEE 754 extended (AIFF COMM sample rate).

    Same encoding as gen_aiff_fixtures.py (duplicated deliberately — see the
    module docstring). Only exact-in-binary-fraction values are supported,
    which covers every integer sample rate.
    """
    assert value > 0
    exponent = 16383
    while value >= 2.0:
        value /= 2.0
        exponent += 1
    while value < 1.0:
        value *= 2.0
        exponent -= 1
    fraction = int(round((value - 1.0) * (1 << 63)))
    if fraction >= (1 << 63):  # rounded up into the next binade
        fraction = 0
        exponent += 1
    head = ((0 << 15) | exponent) & 0x7FFF
    return struct.pack(">H", head) + struct.pack(">Q", (1 << 63) | fraction)


def aiff_chunk(chunk_id, payload):
    """AIFF chunks are NOT word-padded (unlike RIFF): size, then payload."""
    return chunk_id + be_u32(len(payload)) + payload


def wav_huge_data_size():
    """RIFF/WAVE whose data chunk declares 0x7FFFFFFF bytes but carries 4.

    The chunk walker rejects on `off + chunk_size > input_size` before any
    frame math runs — the guard both the memory and the streaming path
    share. fmt is a valid 16-bit mono 16 kHz header so the rejection is
    unambiguously the size guard, not a format complaint.
    """
    fmt_payload = (be_u16(1) + be_u16(1) + be_u32(16000) +
                   be_u32(32000) + be_u16(2) + be_u16(16))
    assert len(fmt_payload) == 16
    fmt_chunk = b"fmt " + be_u32(len(fmt_payload)) + fmt_payload
    data_chunk = b"data" + be_u32(0x7FFFFFFF) + bytes(4)  # declares 2 GiB, carries 4 bytes
    body = b"WAVE" + fmt_chunk + data_chunk
    return b"RIFF" + be_u32(len(body)) + body


def aiff_ssnd_mismatch():
    """FORM/AIFF whose COMM claims 1000 sample frames but SSND carries 10.

    16-bit mono: 10 frames = 20 PCM bytes. The COMM/SSND cross-check in
    frame_layout rejects before any allocation.
    """
    comm_payload = be_u16(1) + be_u32(1000) + be_u16(16) + extended_80(16000)
    assert len(comm_payload) == 18
    pcm = bytes(20)  # 10 frames × 2 bytes, zeros
    ssnd_payload = be_u32(0) + be_u32(0) + pcm  # offset, blockSize — zero in practice
    body = aiff_chunk(b"COMM", comm_payload) + aiff_chunk(b"SSND", ssnd_payload)
    return b"FORM" + be_u32(len(b"AIFF") + len(body)) + b"AIFF" + body


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    cases = [
        ("reject_wav_huge_data_size.wav", wav_huge_data_size()),
        ("reject_aiff_ssnd_mismatch.aiff", aiff_ssnd_mismatch()),
    ]
    for name, data in cases:
        path = os.path.join(OUT_DIR, name)
        with open(path, "wb") as f:
            f.write(data)
        print(f"wrote {path} ({len(data)} bytes)")


if __name__ == "__main__":
    main()