#!/usr/bin/env python3
"""Smoke: load liboa_capi, read wav, Mel + VAD."""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "bindings" / "python"))

from openaudio import mel_spectrogram, read_wav, version  # noqa: E402
from openaudio.capi import speech_segments_from_audio, vad_energy  # noqa: E402


def main() -> int:
    wav = ROOT / "samples" / "testdata" / "speech" / "sample-speech-short.wav"
    if not wav.is_file():
        print(f"missing testdata: {wav}", file=sys.stderr)
        return 1

    print(f"OpenAudio {version()}")
    audio = read_wav(wav)
    print(f"wav: {audio.sample_rate} Hz, {audio.num_channels} ch, {audio.num_frames} frames")

    pcm = audio.data()  # zero-copy float32 view over the C buffer
    print(f"pcm: {len(pcm)} samples (zero-copy view)")

    mel = mel_spectrogram(audio)
    print(f"mel: frames={mel.n_frames} mels={mel.n_mels}")

    mel_zc = mel_spectrogram(audio, copy=False)
    print(f"mel zero-copy view: {len(mel_zc.data_view())} floats")

    vad = vad_energy(audio)
    segs = speech_segments_from_audio(audio)
    print(f"vad: frames={vad.n_frames} segments={len(segs)}")
    if segs:
        print(f"  first segment: {segs[0][0]:.2f} .. {segs[0][1]:.2f} s")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
