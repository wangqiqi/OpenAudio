#!/usr/bin/env python3
"""Generate the deterministic AIFF fixtures under samples/testdata/formats/.

Hand-rolled AIFF/AIFF-C writer (big-endian FORM/AIFF|AIFC, COMM, SSND) for a
440 Hz sine at 16 kHz mono — the same signal shape as
synthetic/tone_440_16k_mono.wav, so the AIFF decode path can be checked
against a known analytic source instead of another decoder's output.

Python's `aifc` module is deliberately NOT used: it was removed in 3.12, and
the fixtures must regenerate on any supported interpreter.

Output (all short, deterministic, no randomness — regenerate and re-pin with
`sha256sum`):

    tone_440_16k_mono_8.aiff    FORM/AIFF,  8-bit unsigned PCM
    tone_440_16k_mono_16.aiff   FORM/AIFF, 16-bit signed PCM
    tone_440_16k_mono_24.aiff   FORM/AIFF, 24-bit signed PCM
    aiffc_fl32.aiff             FORM/AIFC, compressionType 'fl32' (32-bit
                                float) — a *rejection* fixture: the reader
                                must report NotImplemented naming 'fl32'

Usage (from the repo root):

    python3 tests/unit/gen_aiff_fixtures.py

Then refresh samples/testdata/SHA256SUMS and re-run oa_test_audiocodecs.
"""

import math
import os
import struct

SR = 16000
N_FRAMES = 1600  # 100 ms — fixtures stay tiny on purpose
FREQ = 440.0
AMPLITUDE = 0.8
OUT_DIR = os.path.join("samples", "testdata", "formats")


def be_u16(v):
    return struct.pack(">H", v)


def be_u32(v):
    return struct.pack(">I", v)


def extended_80(value):
    """Encode `value` as an 80-bit IEEE 754 extended (AIFF COMM sample rate).

    Sign(1) | exponent(15, bias 16383) | integer bit + 63-bit fraction.
    Only exact-in-binary-fraction values are supported, which covers every
    integer sample rate.
    """
    assert value > 0
    exponent = 16383
    # Normalise to 1.f in [1, 2): value = mantissa * 2**(exponent - 16383 - 63)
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


def chunk(chunk_id, payload):
    """AIFF chunks are NOT word-padded (unlike RIFF): size, then payload."""
    return chunk_id + be_u32(len(payload)) + payload


def comm_chunk(num_channels, num_frames, sample_size, sample_rate, compression=None):
    payload = be_u16(num_channels) + be_u32(num_frames) + be_u16(sample_size)
    payload += extended_80(sample_rate)
    if compression is not None:
        payload += compression.encode("ascii")
    return chunk(b"COMM", payload)


def ssnd_chunk(pcm):
    # offset and blockSize are zero in every real-world writer we meet.
    return chunk(b"SSND", be_u32(0) + be_u32(0) + pcm)


def sine_pcm(sample_size):
    """440 Hz sine -> big-endian PCM of `sample_size` bits per frame."""
    out = bytearray()
    for i in range(N_FRAMES):
        v = AMPLITUDE * math.sin(2.0 * math.pi * FREQ * i / SR)
        if sample_size == 8:
            # AIFF 8-bit is unsigned (WAV 8-bit is signed) — mid-point 128.
            q = int(round(v * 127.0)) + 128
            out += bytes([max(0, min(255, q))])
        elif sample_size == 16:
            q = max(-32768, min(32767, int(round(v * 32767.0))))
            out += struct.pack(">h", q)
        elif sample_size == 24:
            q = max(-(1 << 23), min((1 << 23) - 1, int(round(v * ((1 << 23) - 1)))))
            # Big-endian 3 bytes: q << 8 places q in the top 24 bits of a
            # 32-bit BE int, so bytes [0:3] are q's own 3 bytes, MSB first.
            out += struct.pack(">i", q << 8)[0:3]
        elif sample_size == 32:
            q = max(-(1 << 31), min((1 << 31) - 1, int(round(v * float((1 << 31) - 1)))))
            out += struct.pack(">i", q)
        else:
            raise ValueError("sample_size must be 8, 16, 24 or 32")
    return bytes(out)


def write_file(path, pcm, sample_size, compression=None):
    form_type = b"AIFC" if compression is not None else b"AIFF"
    body = (
        comm_chunk(1, N_FRAMES, sample_size, SR, compression)
        + ssnd_chunk(pcm)
    )
    # The FORM size field counts everything after its own 4 bytes: the form
    # type ("AIFF"/"AIFC") plus every chunk.
    data = b"FORM" + be_u32(len(form_type) + len(body)) + form_type + body
    with open(path, "wb") as f:
        f.write(data)
    print(f"wrote {path} ({len(data)} bytes, {sample_size}-bit, "
          f"{'AIFC ' + compression if compression else 'AIFF'})")


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    for bits in (8, 16, 24):
        path = os.path.join(OUT_DIR, f"tone_440_16k_mono_{bits}.aiff")
        write_file(path, sine_pcm(bits), bits)
    # Rejection fixture: AIFF-C with a compression code the reader refuses.
    write_file(os.path.join(OUT_DIR, "aiffc_fl32.aiff"), sine_pcm(32), 32, compression="fl32")


if __name__ == "__main__":
    main()