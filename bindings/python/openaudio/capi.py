"""ctypes facade for liboa_capi (stdlib only)."""

from __future__ import annotations

import ctypes
import os
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import List, Optional, Sequence, Tuple

_lib: Optional[ctypes.CDLL] = None


class _OaStatus(ctypes.Structure):
    _fields_ = [("code", ctypes.c_int), ("message", ctypes.c_char * 256)]


class _OaAudioInfo(ctypes.Structure):
    _fields_ = [
        ("sample_rate", ctypes.c_int),
        ("num_channels", ctypes.c_int),
        ("num_frames", ctypes.c_int),
    ]


class _OaMelOptions(ctypes.Structure):
    _fields_ = [
        ("n_fft", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("n_mels", ctypes.c_int),
        ("log_mel", ctypes.c_int),
    ]


class _OaMel(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
        ("n_mels", ctypes.c_int),
    ]


class _OaVadOptions(ctypes.Structure):
    _fields_ = [
        ("frame_length", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("energy_threshold", ctypes.c_float),
        ("adaptive", ctypes.c_int),
        ("adaptive_percentile", ctypes.c_float),
        ("use_zcr", ctypes.c_int),
        ("zcr_max", ctypes.c_float),
    ]


class _OaVadResult(ctypes.Structure):
    _fields_ = [
        ("speech", ctypes.POINTER(ctypes.c_ubyte)),
        ("energy", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("frame_length", ctypes.c_int),
        ("sample_rate", ctypes.c_int),
    ]


class _OaTimeSegment(ctypes.Structure):
    _fields_ = [("start_sec", ctypes.c_double), ("end_sec", ctypes.c_double)]


class _OaPitchOptions(ctypes.Structure):
    _fields_ = [
        ("frame_length", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("fmin", ctypes.c_float),
        ("fmax", ctypes.c_float),
        ("clarity_threshold", ctypes.c_float),
    ]


class _OaPitchResult(ctypes.Structure):
    _fields_ = [
        ("f0_hz", ctypes.POINTER(ctypes.c_float)),
        ("clarity", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("frame_length", ctypes.c_int),
        ("sample_rate", ctypes.c_int),
    ]


def _candidate_paths() -> List[Path]:
    env = os.environ.get("OA_CAPI_LIB")
    out: List[Path] = []
    if env:
        out.append(Path(env))
    root = Path(__file__).resolve().parents[3]  # repo root (bindings/python/openaudio)
    names = ["liboa_capi.so", "liboa_capi.dylib", "oa_capi.dll"]
    search_roots = [
        root / "build",
        root / "build" / "modules" / "capi",
        Path.cwd() / "build",
    ]
    for base in search_roots:
        if not base.exists():
            continue
        for name in names:
            out.extend(base.rglob(name))
    return out


def load_library(path: Optional[str] = None) -> ctypes.CDLL:
    global _lib
    if _lib is not None and path is None:
        return _lib

    candidates: List[Path] = []
    if path:
        candidates.append(Path(path))
    candidates.extend(_candidate_paths())

    last_err: Optional[OSError] = None
    for cand in candidates:
        if not cand.is_file():
            continue
        try:
            lib = ctypes.CDLL(str(cand))
            _bind(lib)
            _lib = lib
            return lib
        except OSError as e:
            last_err = e
            continue

    hint = (
        "Set OA_CAPI_LIB to liboa_capi.so, or build with "
        "-DOPENAUDIO_CAPI_SHARED=ON (see bindings/README.md)."
    )
    raise FileNotFoundError(f"Could not load liboa_capi. {hint}") from last_err


def _bind(lib: ctypes.CDLL) -> None:
    lib.oa_version.restype = ctypes.c_char_p
    lib.oa_version.argtypes = []

    lib.oa_status_ok.restype = ctypes.c_int
    lib.oa_status_ok.argtypes = [ctypes.POINTER(_OaStatus)]

    lib.oa_free.restype = None
    lib.oa_free.argtypes = [ctypes.c_void_p]

    lib.oa_audio_destroy.restype = None
    lib.oa_audio_destroy.argtypes = [ctypes.c_void_p]

    lib.oa_audio_get_info.restype = _OaStatus
    lib.oa_audio_get_info.argtypes = [ctypes.c_void_p, ctypes.POINTER(_OaAudioInfo)]

    lib.oa_audio_data.restype = ctypes.POINTER(ctypes.c_float)
    lib.oa_audio_data.argtypes = [ctypes.c_void_p]

    lib.oa_read_wav.restype = _OaStatus
    lib.oa_read_wav.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)]

    lib.oa_mel_options_default.restype = None
    lib.oa_mel_options_default.argtypes = [ctypes.POINTER(_OaMelOptions)]

    lib.oa_mel_spectrogram.restype = _OaStatus
    lib.oa_mel_spectrogram.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaMelOptions),
        ctypes.POINTER(_OaMel),
    ]

    lib.oa_mel_free.restype = None
    lib.oa_mel_free.argtypes = [ctypes.POINTER(_OaMel)]

    lib.oa_vad_options_default.restype = None
    lib.oa_vad_options_default.argtypes = [ctypes.POINTER(_OaVadOptions)]

    lib.oa_vad_energy.restype = _OaStatus
    lib.oa_vad_energy.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaVadOptions),
        ctypes.POINTER(_OaVadResult),
    ]

    lib.oa_vad_result_free.restype = None
    lib.oa_vad_result_free.argtypes = [ctypes.POINTER(_OaVadResult)]

    lib.oa_speech_segments.restype = _OaStatus
    lib.oa_speech_segments.argtypes = [
        ctypes.POINTER(_OaVadResult),
        ctypes.c_int,
        ctypes.c_int,
        ctypes.POINTER(ctypes.POINTER(_OaTimeSegment)),
        ctypes.POINTER(ctypes.c_int),
    ]

    lib.oa_audio_resample.restype = ctypes.c_void_p
    lib.oa_audio_resample.argtypes = [ctypes.c_void_p, ctypes.c_int]

    lib.oa_pitch_options_default.restype = None
    lib.oa_pitch_options_default.argtypes = [ctypes.POINTER(_OaPitchOptions)]

    lib.oa_pitch_f0.restype = _OaStatus
    lib.oa_pitch_f0.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaPitchOptions),
        ctypes.POINTER(_OaPitchResult),
    ]

    lib.oa_pitch_result_free.restype = None
    lib.oa_pitch_result_free.argtypes = [ctypes.POINTER(_OaPitchResult)]


def _check(st: _OaStatus) -> None:
    if st.code != 0:
        msg = st.message.decode("utf-8", errors="replace")
        raise RuntimeError(f"OpenAudio error {st.code}: {msg}")


def version() -> str:
    lib = load_library()
    return lib.oa_version().decode("utf-8")


@dataclass
class Audio:
    _ptr: ctypes.c_void_p
    sample_rate: int
    num_channels: int
    num_frames: int

    def data(self) -> memoryview:
        """Zero-copy float32 view over the interleaved PCM samples.

        The view borrows the C buffer — keep this Audio object alive while
        using it. With numpy, ``np.frombuffer(audio.data(), dtype=np.float32)``
        wraps it without copying.
        """
        n = self.num_frames * self.num_channels
        if n <= 0 or not self._ptr:
            return memoryview(b"")
        addr = ctypes.cast(self._ptr, ctypes.c_void_p).value
        arr = (ctypes.c_float * n).from_address(addr)
        return memoryview(arr)

    def __del__(self) -> None:
        if getattr(self, "_ptr", None) and _lib is not None:
            _lib.oa_audio_destroy(self._ptr)
            self._ptr = None


@dataclass
class Mel:
    data: List[float]
    n_frames: int
    n_mels: int
    _ptr: Optional[ctypes.c_void_p] = None  # set when copy=False; freed on __del__

    def data_view(self) -> memoryview:
        """Zero-copy float32 view over the mel matrix (row-major
        [n_frames][n_mels]). Only meaningful on Mel(copy=False); keep the
        Mel object alive while using the view. With numpy:
        np.frombuffer(mel.data_view(), dtype=np.float32).reshape(n_frames, n_mels).
        """
        n = self.n_frames * self.n_mels
        if self._ptr is None or n <= 0:
            return memoryview(b"")
        addr = ctypes.cast(self._ptr, ctypes.c_void_p).value
        return memoryview((ctypes.c_float * n).from_address(addr))

    def __del__(self) -> None:
        ptr = getattr(self, "_ptr", None)
        if ptr and _lib is not None:
            m = _OaMel()
            m.data = ctypes.cast(ptr, ctypes.POINTER(ctypes.c_float))
            m.n_frames = self.n_frames
            m.n_mels = self.n_mels
            _lib.oa_mel_free(ctypes.byref(m))
            self._ptr = None


@dataclass
class VadResult:
    speech: List[int]
    energy: List[float]
    n_frames: int
    hop_length: int
    sample_rate: int


@dataclass
class PitchResult:
    f0_hz: List[float]  # 0 => unvoiced
    clarity: List[float]
    n_frames: int
    hop_length: int
    sample_rate: int


def read_wav(path: str | os.PathLike[str]) -> Audio:
    lib = load_library()
    out = ctypes.c_void_p()
    st = lib.oa_read_wav(str(path).encode("utf-8"), ctypes.byref(out))
    _check(st)
    info = _OaAudioInfo()
    _check(lib.oa_audio_get_info(out, ctypes.byref(info)))
    return Audio(
        _ptr=out,
        sample_rate=info.sample_rate,
        num_channels=info.num_channels,
        num_frames=info.num_frames,
    )


def resample(audio: Audio, target_sample_rate: int) -> Audio:
    """Anti-aliased resampling; returns a new owned Audio handle."""
    lib = load_library()
    ptr = lib.oa_audio_resample(audio._ptr, int(target_sample_rate))
    if not ptr:
        raise RuntimeError("oa_audio_resample failed (invalid input or OOM)")
    info = _OaAudioInfo()
    _check(lib.oa_audio_get_info(ptr, ctypes.byref(info)))
    return Audio(
        _ptr=ptr,
        sample_rate=info.sample_rate,
        num_channels=info.num_channels,
        num_frames=info.num_frames,
    )


def pitch_f0(
    audio: Audio,
    *,
    frame_length: int = 640,
    hop_length: int = 160,
    fmin: float = 80.0,
    fmax: float = 400.0,
    clarity_threshold: float = 0.35,
) -> PitchResult:
    """Frame-wise F0 via normalized autocorrelation."""
    lib = load_library()
    opt = _OaPitchOptions()
    lib.oa_pitch_options_default(ctypes.byref(opt))
    opt.frame_length = frame_length
    opt.hop_length = hop_length
    opt.fmin = fmin
    opt.fmax = fmax
    opt.clarity_threshold = clarity_threshold
    pitch = _OaPitchResult()
    st = lib.oa_pitch_f0(audio._ptr, ctypes.byref(opt), ctypes.byref(pitch))
    _check(st)
    n = int(pitch.n_frames)
    if pitch.f0_hz and n > 0:
        f0_arr = ctypes.cast(pitch.f0_hz, ctypes.POINTER(ctypes.c_float * n)).contents
        cl_arr = ctypes.cast(pitch.clarity, ctypes.POINTER(ctypes.c_float * n)).contents
        f0, clarity = list(f0_arr), list(cl_arr)
    else:
        f0, clarity = [], []
    result = PitchResult(
        f0_hz=f0,
        clarity=clarity,
        n_frames=n,
        hop_length=int(pitch.hop_length),
        sample_rate=int(pitch.sample_rate),
    )
    lib.oa_pitch_result_free(ctypes.byref(pitch))
    return result


def mel_spectrogram(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    n_mels: int = 80,
    log_mel: bool = True,
    copy: bool = True,
) -> Mel:
    """Compute the log-mel spectrogram.

    copy=True (default) materializes a plain Python list. copy=False keeps
    the C allocation and exposes it via data_view() — zero-copy for numpy,
    but the memory is owned by the returned Mel (freed on __del__).
    """
    lib = load_library()
    opt = _OaMelOptions()
    lib.oa_mel_options_default(ctypes.byref(opt))
    opt.n_fft = n_fft
    opt.hop_length = hop_length
    opt.n_mels = n_mels
    opt.log_mel = 1 if log_mel else 0
    mel = _OaMel()
    st = lib.oa_mel_spectrogram(audio._ptr, ctypes.byref(opt), ctypes.byref(mel))
    _check(st)
    n_frames = int(mel.n_frames)
    n_mels = int(mel.n_mels)
    n = n_frames * n_mels
    if not copy and mel.data and n > 0:
        ptr = ctypes.cast(mel.data, ctypes.c_void_p)
        return Mel(data=[], n_frames=n_frames, n_mels=n_mels, _ptr=ptr)
    if mel.data and n > 0:
        arr = ctypes.cast(mel.data, ctypes.POINTER(ctypes.c_float * n)).contents
        data = list(arr)  # bulk copy, avoids per-sample ctypes indexing
    else:
        data = []
    lib.oa_mel_free(ctypes.byref(mel))
    return Mel(data=data, n_frames=n_frames, n_mels=n_mels)


def vad_energy(audio: Audio) -> VadResult:
    lib = load_library()
    opt = _OaVadOptions()
    lib.oa_vad_options_default(ctypes.byref(opt))
    vad = _OaVadResult()
    st = lib.oa_vad_energy(audio._ptr, ctypes.byref(opt), ctypes.byref(vad))
    _check(st)
    n_frames = int(vad.n_frames)
    if vad.speech and n_frames > 0:
        speech_arr = ctypes.cast(vad.speech, ctypes.POINTER(ctypes.c_ubyte * n_frames)).contents
        speech = list(speech_arr)
    else:
        speech = []
    if vad.energy and n_frames > 0:
        energy_arr = ctypes.cast(vad.energy, ctypes.POINTER(ctypes.c_float * n_frames)).contents
        energy = list(energy_arr)
    else:
        energy = []
    result = VadResult(
        speech=speech,
        energy=energy,
        n_frames=vad.n_frames,
        hop_length=vad.hop_length,
        sample_rate=vad.sample_rate,
    )
    lib.oa_vad_result_free(ctypes.byref(vad))
    return result


def speech_segments(
    vad: VadResult, *, min_speech_frames: int = 3, pad_frames: int = 1
) -> Sequence[Tuple[float, float]]:
    """Rebuild a temporary C vad from Python lists is heavy; call C path via re-VAD.

    For the smoke path we expose a helper that runs vad+segments on an Audio.
    """
    raise NotImplementedError("Use speech_segments_from_audio(audio) instead")


def speech_segments_from_audio(
    audio: Audio, *, min_speech_frames: int = 3, pad_frames: int = 1
) -> List[Tuple[float, float]]:
    lib = load_library()
    opt = _OaVadOptions()
    lib.oa_vad_options_default(ctypes.byref(opt))
    vad = _OaVadResult()
    st = lib.oa_vad_energy(audio._ptr, ctypes.byref(opt), ctypes.byref(vad))
    _check(st)
    segs_ptr = ctypes.POINTER(_OaTimeSegment)()
    count = ctypes.c_int(0)
    st = lib.oa_speech_segments(
        ctypes.byref(vad), min_speech_frames, pad_frames, ctypes.byref(segs_ptr), ctypes.byref(count)
    )
    try:
        _check(st)
        out: List[Tuple[float, float]] = []
        for i in range(count.value):
            s = segs_ptr[i]
            out.append((float(s.start_sec), float(s.end_sec)))
        return out
    finally:
        if segs_ptr:
            lib.oa_free(segs_ptr)
        lib.oa_vad_result_free(ctypes.byref(vad))
