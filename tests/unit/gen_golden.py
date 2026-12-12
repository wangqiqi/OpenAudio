#!/usr/bin/env python3
"""Regenerate golden values for tests/unit/test_golden.cpp.

Re-implements, in numpy, the exact conventions of oa::dsp::stft and
oa::features::mel so the C++ tests can be checked against an independent
reference (float32 wherever the C++ code computes in float32, double for
the DFT/mel accumulation):

  * symmetric windows, denominator win_length-1
  * center padding = n_fft/2 on both sides, mixdown = channel mean
  * unnormalized magnitude |rfft(frame)|, frames = 1+(n-win)/hop
  * HTK mel scale (2595*log10(1+f/700)), bin = floor((n_fft+1)*hz/sr)
  * power = v*v in float32, mel dot in double, log clamped at 1e-10

Usage (from the repo root, numpy required):

  python3 tests/unit/gen_golden.py

Paste the printed arrays into the matching blocks in test_golden.cpp and
re-run oa_test_golden. Update them only for deliberate behavior changes.
"""

import numpy as np

F32 = np.float32
SR = 16000
N_SAMPLES = 4096
PI_F = F32(np.float32(3.14159265358979323846))


def make_signal():
    """Same signal as test_golden.cpp: 440 Hz + 1234.5 Hz two-tone."""
    i = np.arange(N_SAMPLES, dtype=np.float32)
    two = F32(2.0)
    sr = F32(SR)
    s1 = F32(0.4) * np.sin((((two * PI_F) * F32(440.0)) * i) / sr)
    s2 = F32(0.2) * np.sin((((two * PI_F) * F32(1234.5)) * i) / sr + F32(0.7))
    return (s1 + s2).astype(np.float32)


def make_window(n, kind):
    w = np.ones(n, dtype=np.float32)
    if kind == "rectangular" or n <= 1:
        return w
    t = np.arange(n, dtype=np.float32) / F32(n - 1)
    x = (F32(2.0) * PI_F) * t
    if kind == "hann":
        return (F32(0.5) - F32(0.5) * np.cos(x)).astype(np.float32)
    if kind == "hamming":
        return (F32(0.54) - F32(0.46) * np.cos(x)).astype(np.float32)
    raise ValueError(kind)


def stft_ref(sig, n_fft, hop, win_length=0, window="hann", center=True):
    w_len = n_fft if win_length <= 0 else win_length
    w = make_window(w_len, window)
    mono = sig.astype(np.float32)
    if center:
        pad = n_fft // 2
        mono = np.concatenate([np.zeros(pad, np.float32), mono, np.zeros(pad, np.float32)])
    n = int(mono.size)
    n_frames = 1 + (n - w_len) // hop
    n_bins = n_fft // 2 + 1
    spec = np.zeros((n_frames, n_bins), dtype=np.float64)
    for f in range(n_frames):
        start = f * hop
        frame = np.zeros(n_fft, dtype=np.float32)
        frame[:w_len] = mono[start:start + w_len] * w
        spec[f] = np.abs(np.fft.rfft(frame.astype(np.float64)))
    return spec


def hz_to_mel(hz):
    return F32(2595.0) * np.log10(F32(1.0) + hz / F32(700.0))


def mel_to_hz(mel):
    return F32(700.0) * (np.power(F32(10.0), mel / F32(2595.0)) - F32(1.0))


def mel_fb(n_mels, n_fft, sr, fmin, fmax):
    n_bins = n_fft // 2 + 1
    if fmax <= 0.0:
        fmax = F32(sr) * F32(0.5)
    mel_min = hz_to_mel(F32(fmin))
    mel_max = hz_to_mel(F32(fmax))
    points = [mel_to_hz(mel_min + (mel_max - mel_min) * F32(i) / F32(n_mels + 1))
              for i in range(n_mels + 2)]
    bins = [int(np.floor((F32(n_fft + 1) * p) / F32(sr))) for p in points]
    bins = [min(max(b, 0), n_bins - 1) for b in bins]
    fb = np.zeros((n_mels, n_bins), dtype=np.float32)
    for m in range(n_mels):
        left, center, right = bins[m], bins[m + 1], bins[m + 2]
        for k in range(left, center):
            if center != left:
                fb[m, k] = F32(k - left) / F32(center - left)
        for k in range(center, right):
            if right != center:
                fb[m, k] = F32(right - k) / F32(right - center)
    return fb


def mel_ref(spec64, n_fft, sr, n_mels, fmin, fmax, power, log):
    """spec64: float64 spectrogram; values are rounded to float32 like the C++ output."""
    fb = mel_fb(n_mels, n_fft, sr, fmin, fmax)
    spec = spec64.astype(np.float32)
    n_frames, n_bins = spec.shape
    out = np.zeros((n_frames, n_mels), dtype=np.float32)
    for t in range(n_frames):
        for m in range(n_mels):
            acc = 0.0  # double accumulation, ascending k (same order as C++)
            for k in range(n_bins):
                v = spec[t, k]
                if power:
                    v = v * v
                acc += float(v) * float(fb[m, k])
            o = F32(acc)
            if log:
                o = F32(np.log(max(o, F32(1e-10))))
            out[t, m] = o
    return out


def emit_entries(name, frames, indices, values, comment=""):
    print(f"// {name} {comment}")
    print(f"static constexpr GoldenEntry {name}[] = {{")
    for f in frames:
        for idx in indices:
            print(f"    {{{f}, {idx}, {float(values[f, idx]):.9g}f}},")
    print("};")


def main():
    sig = make_signal()

    spec_a = stft_ref(sig, n_fft=512, hop=160)                       # 26 x 257
    spec_b = stft_ref(sig, n_fft=512, hop=512, win_length=400,
                      window="hamming", center=False)                # 8 x 257
    spec_c = stft_ref(sig, n_fft=100, hop=50)                        # 84 x 51 (DFT path)

    mel_a = mel_ref(spec_a, n_fft=512, sr=SR, n_mels=80, fmin=0.0, fmax=0.0,
                    power=True, log=True)
    mel_d = mel_ref(spec_a, n_fft=512, sr=SR, n_mels=40, fmin=100.0, fmax=6000.0,
                    power=False, log=False)

    print("// === Generated by tests/unit/gen_golden.py — do not hand-edit. ===")
    print()

    emit_entries("kStftA", (0, 13, 25), (0, 1, 3, 14, 15, 39, 40, 64, 128, 200, 256),
                 spec_a, "n_fft=512 hop=160 hann center")
    print(f"static constexpr GoldenSum kStftA_sum = "
          f"{{{float(spec_a.sum()):.12e}, {float((spec_a ** 2).sum()):.12e}}};")
    print()

    emit_entries("kStftB", (0, 4, 7), (0, 1, 3, 14, 15, 39, 40, 64, 128, 200, 256),
                 spec_b, "n_fft=512 hop=512 win=400 hamming nocenter")
    print(f"static constexpr double kStftB_sum = {float(spec_b.sum()):.12e};")
    print()

    emit_entries("kStftC", (0, 41, 81), (0, 1, 4, 10, 25, 50),
                 spec_c, "n_fft=100 hop=50 hann center (non-pow2 DFT path)")
    print(f"static constexpr double kStftC_sum = {float(spec_c.sum()):.12e};")
    print()

    emit_entries("kMelA", (0, 13, 25), (0, 1, 4, 9, 20, 39, 60, 79),
                 mel_a, "n_mels=80 power log")
    print(f"static constexpr double kMelA_sum = {float(mel_a.sum()):.12e};")
    print()

    emit_entries("kMelD", (0, 13, 25), (0, 3, 10, 19, 30, 39),
                 mel_d, "n_mels=40 fmin=100 fmax=6000 magnitude linear")
    print(f"static constexpr double kMelD_sum = {float(mel_d.sum()):.12e};")


if __name__ == "__main__":
    main()
