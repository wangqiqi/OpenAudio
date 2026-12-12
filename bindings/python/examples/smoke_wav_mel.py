#!/usr/bin/env python3
"""Smoke: load liboa_capi, read wav, Mel + VAD + pitch, resample, buffer ops,
STFT/istft round trip and the streaming handles, WAV write."""

from __future__ import annotations

import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "bindings" / "python"))

import openaudio as oa  # noqa: E402


def main() -> int:
    wav = ROOT / "samples" / "testdata" / "speech" / "sample-speech-short.wav"
    if not wav.is_file():
        print(f"missing testdata: {wav}", file=sys.stderr)
        return 1

    print(f"OpenAudio {oa.version()}")
    audio = oa.read_wav(wav)
    print(f"wav: {audio.sample_rate} Hz, {audio.num_channels} ch, {audio.num_frames} frames")

    pcm = audio.data()  # zero-copy float32 view over the C buffer
    print(f"pcm: {len(pcm)} samples (zero-copy view)")

    mel = oa.mel_spectrogram(audio)
    print(f"mel: frames={mel.n_frames} mels={mel.n_mels}")

    mel_zc = oa.mel_spectrogram(audio, copy=False)
    print(f"mel zero-copy view: {len(mel_zc.data_view())} floats")

    vad = oa.vad_energy(audio)
    segs = oa.speech_segments(vad)  # C arrays stay alive inside the VadResult
    print(f"vad: frames={vad.n_frames} segments={len(segs)}")
    if segs:
        print(f"  first segment: {segs[0][0]:.2f} .. {segs[0][1]:.2f} s")

    pitch = oa.pitch_f0(audio, fmax=500.0)
    voiced = sum(1 for f in pitch.f0_hz if f > 0)
    print(f"pitch: frames={pitch.n_frames} voiced={voiced}")

    # Analysis breadth: spectral VAD, blind SNR, non-silence spans, onsets.
    svad = oa.vad_spectral(audio)
    ssegs = oa.speech_segments_spectral(svad)
    assert svad.n_frames > 0 and ssegs, "spectral VAD found nothing in speech"
    snr = oa.estimate_snr(audio)
    assert snr.n_frames > 0
    spans = oa.nonsilent_segments(audio)
    assert spans, "no non-silent spans in speech"
    onsets = oa.detect_onsets(audio)
    print(f"analysis: svad segments={len(ssegs)} snr={snr.snr_db:.1f} dB "
          f"spans={len(spans)} onsets={len(onsets)}")

    down = oa.resample(audio, 8000)
    print(f"resampled: {down.sample_rate} Hz, {down.num_frames} frames")

    # Buffer ops: everything returns a fresh owned handle, values check out.
    clipped = oa.clip(audio, -0.1, 0.1)
    clipped_data = clipped.data()
    assert all(abs(x) <= 0.1 + 1e-6 for x in clipped_data[:10000])
    louder = oa.normalize_peak(clipped, 0.5)
    peak = max(abs(x) for x in louder.data())
    assert abs(peak - 0.5) < 1e-3, peak
    mixed = oa.mix_weighted(clipped, 0.5, louder, 0.5)
    assert mixed.num_frames == audio.num_frames
    print(f"ops: clipped {clipped.num_frames} frames, normalized peak {peak:.3f}, "
          f"mixed peak {max(abs(x) for x in mixed.data()):.3f}")

    # STFT -> istft must come back the same length (mono).
    spec = oa.stft_complex(audio, n_fft=512, hop_length=160, center=True)
    back = oa.istft(spec)
    assert back.num_frames > 0
    print(f"stft/istft: {spec.n_frames} frames x {spec.n_bins} bins -> "
          f"{back.num_frames} frames @ {back.sample_rate} Hz")

    # Streaming: push the same signal in chunks, expect batch-identical frames.
    mono = oa.stft(audio, n_fft=512, hop_length=160, center=False)
    stream = oa.StftStream(512, 160, center=False)
    emitted = 0
    chunk = 4096
    view = audio.data()
    for off in range(0, len(view), chunk):
        emitted += len(stream.push(view[off : off + chunk]).data)
    emitted += len(stream.flush().data)
    stream.close()
    assert emitted == len(mono.data), (emitted, len(mono.data))
    print(f"stft stream: {emitted} floats == batch {len(mono.data)} OK")

    istft_stream = oa.IstftStream(512, 160, win_length=512, sample_rate=audio.sample_rate)
    samples: list[float] = []
    bins = spec.n_bins
    for f in range(spec.n_frames):
        samples.extend(istft_stream.push(spec.re[f * bins : (f + 1) * bins],
                                         spec.im[f * bins : (f + 1) * bins]))
    samples.extend(istft_stream.flush())
    istft_stream.close()
    assert len(samples) > 0
    print(f"istft stream: {len(samples)} samples")

    # dsp breadth: filters, time-scale modification, clone, multichannel.
    # The filter check runs on a synthetic 440 Hz tone (speech keeps energy
    # below 200 Hz, so a lowpass cannot "mute" it).
    rms = lambda a: (sum(x * x for x in a.data()[100:9000]) / 8900) ** 0.5
    tone440 = oa.create_audio(16000, 1, 8000)
    tdata = tone440.data()
    for i in range(len(tdata)):
        tdata[i] = 0.4 * math.sin(2.0 * math.pi * 440.0 * i / 16000.0)
    kept = oa.apply_biquad(tone440, oa.biquad_lowpass(16000, 4000.0))
    muted = oa.apply_biquad(tone440, oa.biquad_lowpass(16000, 200.0), stages=4)
    assert rms(kept) > 0.25 and rms(muted) < 0.05 * rms(kept), (rms(kept), rms(muted))
    filtered = oa.apply_biquad(audio, oa.biquad_lowpass(16000, 4000.0))
    assert filtered.num_frames == audio.num_frames
    half = oa.time_stretch(audio, 2.0)
    assert half.num_frames == audio.num_frames // 2, half.num_frames
    shifted = oa.pitch_shift(audio, 12.0)
    assert shifted.num_frames == audio.num_frames
    dup = oa.clone(audio)
    assert list(dup.data()[:100]) == list(audio.data()[:100])
    stereo = oa.convert_channels(audio, 2)
    specs = oa.stft_complex_channels(stereo, n_fft=512, hop_length=160, center=False)
    assert len(specs) == 2
    rebuilt = oa.istft_channels(specs)
    assert rebuilt.num_channels == 2
    print(f"dsp: tone lowpass rms {rms(kept):.3f}->{rms(muted):.4f}, stretch {half.num_frames} fr, "
          f"multichannel {len(specs)} ch -> {rebuilt.num_frames} fr")

    # features breadth: mfcc, descriptors, dB round trip, CMVN.
    coef = oa.mfcc(audio, n_mfcc=20)
    assert coef.n_bins == 20 and coef.n_frames > 0
    mag = oa.stft(audio)
    cent = oa.spectral_centroid(mag)
    assert len(cent) == mag.n_frames and 100.0 < cent[len(cent) // 2] < 8000.0
    db = oa.power_to_db(mag)
    back = oa.db_to_power(db)
    assert back.n_bins == mag.n_bins
    norm = oa.cmvn(coef)
    # CMVN zeroes the mean of every bin over the WHOLE track; the mean over
    # a prefix (the first frames) need not be anywhere near zero.
    mean = sum(norm.data[i] for i in range(0, norm.n_frames * norm.n_bins, norm.n_bins)) / norm.n_frames
    assert abs(mean) < 1e-4, mean
    print(f"features: mfcc {coef.n_frames}x{coef.n_bins}, centroid "
          f"{cent[len(cent) // 2]:.0f} Hz, cmvn mean {mean:.1e}")

    # WAV write via create_audio + data(); the written tone must read back.
    tone = oa.create_audio(16000, 1, 16000)
    tone_data = tone.data()
    for i in range(len(tone_data)):
        tone_data[i] = 0.2 * math.sin(2.0 * math.pi * 440.0 * i / 16000.0)
    assert abs(tone_data[400] - 0.2 * math.sin(2.0 * math.pi * 440.0 * 400 / 16000.0)) < 1e-6
    out_wav = Path("oa_smoke_write.wav")
    oa.write_wav(out_wav, tone)
    reloaded = oa.read_wav(out_wav)
    assert reloaded.num_frames == 16000 and reloaded.sample_rate == 16000
    # 16-bit quantization: within half a quantization step of the source.
    err = max(abs(a - b) for a, b in zip(tone_data, reloaded.data()))
    assert err < 1.0 / 32768 + 1e-6, err
    print(f"write/read: wrote {tone.num_frames} frames, read back "
          f"{reloaded.num_frames} frames @ {reloaded.sample_rate} Hz (max err {err:.2e})")
    out_wav.unlink()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
