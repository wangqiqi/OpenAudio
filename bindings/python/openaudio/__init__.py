"""OpenAudio Python bindings (ctypes over liboa_capi)."""

from .capi import (  # noqa: F401
    Audio,
    Mel,
    VadResult,
    load_library,
    mel_spectrogram,
    read_wav,
    speech_segments_from_audio,
    vad_energy,
    version,
)

__all__ = [
    "Audio",
    "Mel",
    "VadResult",
    "load_library",
    "mel_spectrogram",
    "read_wav",
    "speech_segments_from_audio",
    "vad_energy",
    "version",
]
