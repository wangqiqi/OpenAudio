"""ctypes facade for liboa_capi (stdlib only)."""

from __future__ import annotations

import ctypes
import os
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import List, Optional, Tuple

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
    # Append-only ABI: the tail fields were added later; oa_mel_options_default
    # fills them, a zeroed struct means n_fft-sized Hann windows, no center
    # padding, full band, power off.
    _fields_ = [
        ("n_fft", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("n_mels", ctypes.c_int),
        ("log_mel", ctypes.c_int),
        ("win_length", ctypes.c_int),
        ("window", ctypes.c_int),
        ("center", ctypes.c_int),
        ("fmin", ctypes.c_float),
        ("fmax", ctypes.c_float),
        ("power", ctypes.c_int),
    ]


class _OaMfccOptions(ctypes.Structure):
    _fields_ = [("mel", _OaMelOptions), ("n_mfcc", ctypes.c_int)]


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


class _OaStftOptions(ctypes.Structure):
    _fields_ = [
        ("n_fft", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("win_length", ctypes.c_int),
        ("window", ctypes.c_int),
        ("center", ctypes.c_int),
    ]


class _OaSpectrogram(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
        ("n_bins", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("n_fft", ctypes.c_int),
        ("sample_rate", ctypes.c_int),
    ]


class _OaComplexSpec(ctypes.Structure):
    _fields_ = [
        ("re", ctypes.POINTER(ctypes.c_float)),
        ("im", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
        ("n_bins", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("n_fft", ctypes.c_int),
        ("win_length", ctypes.c_int),
        ("window", ctypes.c_int),
        ("center", ctypes.c_int),
        ("sample_rate", ctypes.c_int),
    ]


class _OaBiquadCoeffs(ctypes.Structure):
    _fields_ = [
        ("b0", ctypes.c_double),
        ("b1", ctypes.c_double),
        ("b2", ctypes.c_double),
        ("a1", ctypes.c_double),
        ("a2", ctypes.c_double),
    ]


class _OaTimeStretchOptions(ctypes.Structure):
    _fields_ = [
        ("frame_length", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("tolerance", ctypes.c_int),
    ]


class _OaSpectralVadOptions(ctypes.Structure):
    _fields_ = [
        ("n_fft", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("noise_percentile", ctypes.c_float),
        ("level_threshold_db", ctypes.c_float),
        ("periodicity_min", ctypes.c_float),
        ("strong_level_db", ctypes.c_float),
        ("fmin", ctypes.c_float),
        ("fmax", ctypes.c_float),
        ("hangover_frames", ctypes.c_int),
    ]


class _OaSpectralVadResult(ctypes.Structure):
    _fields_ = [
        ("speech", ctypes.POINTER(ctypes.c_ubyte)),
        ("level_db", ctypes.POINTER(ctypes.c_float)),
        ("periodicity", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("frame_length", ctypes.c_int),
        ("sample_rate", ctypes.c_int),
        ("noise_db", ctypes.c_float),
    ]


class _OaSnrOptions(ctypes.Structure):
    _fields_ = [
        ("frame_length", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("noise_percentile", ctypes.c_float),
        ("signal_percentile", ctypes.c_float),
    ]


class _OaSnrResult(ctypes.Structure):
    _fields_ = [
        ("snr_db", ctypes.c_double),
        ("signal_db", ctypes.c_double),
        ("noise_db", ctypes.c_double),
        ("frame_db", ctypes.POINTER(ctypes.c_float)),
        ("n_frames", ctypes.c_int),
    ]


class _OaSilenceOptions(ctypes.Structure):
    _fields_ = [
        ("frame_length", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("top_db", ctypes.c_float),
    ]


class _OaOnsetOptions(ctypes.Structure):
    _fields_ = [
        ("n_fft", ctypes.c_int),
        ("hop_length", ctypes.c_int),
        ("n_mels", ctypes.c_int),
        ("delta", ctypes.c_float),
        ("pre_max", ctypes.c_int),
        ("post_max", ctypes.c_int),
        ("pre_avg", ctypes.c_int),
        ("post_avg", ctypes.c_int),
        ("wait", ctypes.c_int),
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

    lib.oa_abi_version.restype = ctypes.c_int
    lib.oa_abi_version.argtypes = []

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

    lib.oa_audio_create.restype = ctypes.c_void_p
    lib.oa_audio_create.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]

    lib.oa_audio_data_const.restype = ctypes.POINTER(ctypes.c_float)
    lib.oa_audio_data_const.argtypes = [ctypes.c_void_p]

    lib.oa_audio_num_samples.restype = ctypes.c_int
    lib.oa_audio_num_samples.argtypes = [ctypes.c_void_p]

    lib.oa_write_wav.restype = _OaStatus
    lib.oa_write_wav.argtypes = [ctypes.c_char_p, ctypes.c_void_p]

    lib.oa_stft_options_default.restype = None
    lib.oa_stft_options_default.argtypes = [ctypes.POINTER(_OaStftOptions)]

    lib.oa_stft.restype = _OaStatus
    lib.oa_stft.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaStftOptions),
        ctypes.POINTER(_OaSpectrogram),
    ]

    lib.oa_spectrogram_free.restype = None
    lib.oa_spectrogram_free.argtypes = [ctypes.POINTER(_OaSpectrogram)]

    lib.oa_stft_complex.restype = _OaStatus
    lib.oa_stft_complex.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaStftOptions),
        ctypes.POINTER(_OaComplexSpec),
    ]

    lib.oa_istft.restype = ctypes.c_void_p
    lib.oa_istft.argtypes = [ctypes.POINTER(_OaComplexSpec)]

    lib.oa_complex_spec_free.restype = None
    lib.oa_complex_spec_free.argtypes = [ctypes.POINTER(_OaComplexSpec)]

    lib.oa_stft_stream_create.restype = ctypes.c_void_p
    lib.oa_stft_stream_create.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int]

    lib.oa_stft_stream_push.restype = _OaStatus
    lib.oa_stft_stream_push.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(ctypes.c_float),
        ctypes.c_int,
        ctypes.POINTER(_OaSpectrogram),
    ]

    lib.oa_stft_stream_flush.restype = _OaStatus
    lib.oa_stft_stream_flush.argtypes = [ctypes.c_void_p, ctypes.POINTER(_OaSpectrogram)]

    lib.oa_stft_stream_destroy.restype = None
    lib.oa_stft_stream_destroy.argtypes = [ctypes.c_void_p]

    lib.oa_istft_stream_create.restype = ctypes.c_void_p
    lib.oa_istft_stream_create.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int]

    lib.oa_istft_stream_push.restype = _OaStatus
    lib.oa_istft_stream_push.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(ctypes.c_float),
        ctypes.POINTER(ctypes.c_float),
        ctypes.POINTER(ctypes.POINTER(ctypes.c_float)),
        ctypes.POINTER(ctypes.c_int),
    ]

    lib.oa_istft_stream_flush.restype = _OaStatus
    lib.oa_istft_stream_flush.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(ctypes.POINTER(ctypes.c_float)),
        ctypes.POINTER(ctypes.c_int),
    ]

    lib.oa_istft_stream_destroy.restype = None
    lib.oa_istft_stream_destroy.argtypes = [ctypes.c_void_p]

    _vp = ctypes.c_void_p  # handle passed by value
    for _op, _args in (
        ("oa_ops_add", [_vp, _vp]),
        ("oa_ops_mix_weighted", [_vp, ctypes.c_float, _vp, ctypes.c_float]),
        ("oa_ops_concat", [_vp, _vp]),
        ("oa_ops_reverse", [_vp]),
        ("oa_ops_pad", [_vp, ctypes.c_int, ctypes.c_int]),
        ("oa_ops_clip", [_vp, ctypes.c_float, ctypes.c_float]),
        ("oa_ops_normalize_peak", [_vp, ctypes.c_float]),
        ("oa_ops_normalize_rms", [_vp, ctypes.c_float]),
        ("oa_ops_quantize", [_vp, ctypes.c_int]),
        ("oa_ops_convert_channels", [_vp, ctypes.c_int]),
        ("oa_ops_swap_stereo", [_vp]),
    ):
        fn = getattr(lib, _op)
        fn.restype = ctypes.c_void_p
        fn.argtypes = _args

    # Analysis breadth: spectral VAD, blind SNR, non-silence spans, onsets.
    lib.oa_spectral_vad_options_default.restype = None
    lib.oa_spectral_vad_options_default.argtypes = [ctypes.POINTER(_OaSpectralVadOptions)]

    lib.oa_vad_spectral.restype = _OaStatus
    lib.oa_vad_spectral.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaSpectralVadOptions),
        ctypes.POINTER(_OaSpectralVadResult),
    ]

    lib.oa_spectral_vad_result_free.restype = None
    lib.oa_spectral_vad_result_free.argtypes = [ctypes.POINTER(_OaSpectralVadResult)]

    lib.oa_speech_segments_spectral.restype = _OaStatus
    lib.oa_speech_segments_spectral.argtypes = [
        ctypes.POINTER(_OaSpectralVadResult),
        ctypes.c_int,
        ctypes.c_int,
        ctypes.POINTER(ctypes.POINTER(_OaTimeSegment)),
        ctypes.POINTER(ctypes.c_int),
    ]

    lib.oa_snr_options_default.restype = None
    lib.oa_snr_options_default.argtypes = [ctypes.POINTER(_OaSnrOptions)]

    lib.oa_estimate_snr.restype = _OaStatus
    lib.oa_estimate_snr.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaSnrOptions),
        ctypes.POINTER(_OaSnrResult),
    ]

    lib.oa_snr_result_free.restype = None
    lib.oa_snr_result_free.argtypes = [ctypes.POINTER(_OaSnrResult)]

    lib.oa_silence_options_default.restype = None
    lib.oa_silence_options_default.argtypes = [ctypes.POINTER(_OaSilenceOptions)]

    lib.oa_nonsilent_segments.restype = _OaStatus
    lib.oa_nonsilent_segments.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaSilenceOptions),
        ctypes.POINTER(ctypes.POINTER(_OaTimeSegment)),
        ctypes.POINTER(ctypes.c_int),
    ]

    lib.oa_onset_options_default.restype = None
    lib.oa_onset_options_default.argtypes = [ctypes.POINTER(_OaOnsetOptions)]

    lib.oa_detect_onsets.restype = _OaStatus
    lib.oa_detect_onsets.argtypes = [
        ctypes.c_void_p,
        ctypes.POINTER(_OaOnsetOptions),
        ctypes.POINTER(ctypes.POINTER(ctypes.c_double)),
        ctypes.POINTER(ctypes.c_int),
    ]

    # dsp breadth: filters, multichannel STFT, Griffin-Lim, time-scale
    # modification; audio clone; thread controls; bit-depth WAV write.
    for _bq in ("oa_biquad_lowpass", "oa_biquad_highpass", "oa_biquad_bandpass",
                "oa_biquad_notch"):
        getattr(lib, _bq).restype = _OaStatus
        getattr(lib, _bq).argtypes = [
            ctypes.c_int, ctypes.c_double, ctypes.c_double, ctypes.POINTER(_OaBiquadCoeffs)]
    for _bq in ("oa_biquad_peaking", "oa_biquad_lowshelf", "oa_biquad_highshelf"):
        getattr(lib, _bq).restype = _OaStatus
        getattr(lib, _bq).argtypes = [
            ctypes.c_int, ctypes.c_double, ctypes.c_double, ctypes.c_double,
            ctypes.POINTER(_OaBiquadCoeffs)]

    lib.oa_apply_biquad.restype = ctypes.c_void_p
    lib.oa_apply_biquad.argtypes = [ctypes.c_void_p, ctypes.POINTER(_OaBiquadCoeffs), ctypes.c_int]
    lib.oa_apply_fir.restype = ctypes.c_void_p
    lib.oa_apply_fir.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]
    lib.oa_fft_convolve.restype = ctypes.c_void_p
    lib.oa_fft_convolve.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_float), ctypes.c_int]

    lib.oa_stft_channels.restype = _OaStatus
    lib.oa_stft_channels.argtypes = [
        ctypes.c_void_p, ctypes.POINTER(_OaStftOptions),
        ctypes.POINTER(ctypes.POINTER(_OaSpectrogram)), ctypes.POINTER(ctypes.c_int)]
    lib.oa_stft_complex_channels.restype = _OaStatus
    lib.oa_stft_complex_channels.argtypes = [
        ctypes.c_void_p, ctypes.POINTER(_OaStftOptions),
        ctypes.POINTER(ctypes.POINTER(_OaComplexSpec)), ctypes.POINTER(ctypes.c_int)]
    lib.oa_istft_channels.restype = _OaStatus
    lib.oa_istft_channels.argtypes = [
        ctypes.POINTER(_OaComplexSpec), ctypes.c_int, ctypes.POINTER(ctypes.c_void_p)]

    lib.oa_griffin_lim.restype = _OaStatus
    lib.oa_griffin_lim.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.POINTER(_OaStftOptions), ctypes.c_int,
        ctypes.c_int, ctypes.c_uint, ctypes.POINTER(ctypes.c_void_p)]

    lib.oa_time_stretch_options_default.restype = None
    lib.oa_time_stretch_options_default.argtypes = [ctypes.POINTER(_OaTimeStretchOptions)]
    lib.oa_time_stretch.restype = ctypes.c_void_p
    lib.oa_time_stretch.argtypes = [
        ctypes.c_void_p, ctypes.c_double, ctypes.POINTER(_OaTimeStretchOptions)]
    lib.oa_pitch_shift.restype = ctypes.c_void_p
    lib.oa_pitch_shift.argtypes = [
        ctypes.c_void_p, ctypes.c_double, ctypes.POINTER(_OaTimeStretchOptions)]

    lib.oa_audio_clone.restype = ctypes.c_void_p
    lib.oa_audio_clone.argtypes = [ctypes.c_void_p]

    lib.oa_set_num_threads.restype = None
    lib.oa_set_num_threads.argtypes = [ctypes.c_int]
    lib.oa_get_num_threads.restype = ctypes.c_int
    lib.oa_get_num_threads.argtypes = []

    lib.oa_write_wav_bits.restype = _OaStatus
    lib.oa_write_wav_bits.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int]

    # features breadth: MFCC, descriptors, delta, fbank, dB, CMVN.
    lib.oa_mfcc_options_default.restype = None
    lib.oa_mfcc_options_default.argtypes = [ctypes.POINTER(_OaMfccOptions)]
    lib.oa_mfcc.restype = _OaStatus
    lib.oa_mfcc.argtypes = [
        ctypes.c_void_p, ctypes.POINTER(_OaMfccOptions), ctypes.POINTER(_OaSpectrogram)]

    for _d in ("oa_spectral_centroid", "oa_spectral_bandwidth", "oa_spectral_flatness",
               "oa_spectral_flux"):
        getattr(lib, _d).restype = _OaStatus
        getattr(lib, _d).argtypes = [
            ctypes.POINTER(_OaSpectrogram), ctypes.POINTER(ctypes.POINTER(ctypes.c_float)),
            ctypes.POINTER(ctypes.c_int)]
    lib.oa_spectral_rolloff.restype = _OaStatus
    lib.oa_spectral_rolloff.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.c_float,
        ctypes.POINTER(ctypes.POINTER(ctypes.c_float)), ctypes.POINTER(ctypes.c_int)]

    lib.oa_delta.restype = _OaStatus
    lib.oa_delta.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.c_int, ctypes.POINTER(_OaSpectrogram)]
    lib.oa_fbank_from_spectrogram.restype = _OaStatus
    lib.oa_fbank_from_spectrogram.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.c_int, ctypes.c_float, ctypes.c_float,
        ctypes.POINTER(_OaSpectrogram)]
    lib.oa_power_to_db.restype = _OaStatus
    lib.oa_power_to_db.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.c_float, ctypes.c_float,
        ctypes.POINTER(_OaSpectrogram)]
    lib.oa_db_to_power.restype = _OaStatus
    lib.oa_db_to_power.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.POINTER(_OaSpectrogram)]
    lib.oa_cmvn.restype = _OaStatus
    lib.oa_cmvn.argtypes = [
        ctypes.POINTER(_OaSpectrogram), ctypes.c_int, ctypes.POINTER(_OaSpectrogram)]


def _check(st: _OaStatus) -> None:
    if st.code != 0:
        msg = st.message.decode("utf-8", errors="replace")
        raise RuntimeError(f"OpenAudio error {st.code}: {msg}")


def version() -> str:
    lib = load_library()
    return lib.oa_version().decode("utf-8")


OA_CAPI_ABI_VERSION = 1  # keep in step with oa_status.h


def abi_version() -> int:
    """ABI version of the loaded library; must match OA_CAPI_ABI_VERSION."""
    return int(load_library().oa_abi_version())


def _float_view(ctypes_arr, n: int) -> memoryview:
    """Zero-copy iterable float32 view; the double cast turns ctypes' '<f'
    (unusable for indexing/iteration) into the native format."""
    mv = memoryview(ctypes_arr)
    return mv.cast("B").cast("f")[:n] if n else mv.cast("B").cast("f")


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
        # The handle is `struct oa_audio { AudioBuffer buffer; }`, NOT the
        # sample storage — ask the C side for the real data pointer.
        p = load_library().oa_audio_data(self._ptr)
        if not p:
            return memoryview(b"")
        addr = ctypes.cast(p, ctypes.c_void_p).value
        return _float_view((ctypes.c_float * n).from_address(addr), n)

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
        return _float_view((ctypes.c_float * n).from_address(addr), n)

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
    frame_length: int
    sample_rate: int
    _c: Optional[_OaVadResult] = None  # keeps the C-side arrays alive for speech_segments()

    def __del__(self) -> None:
        c = getattr(self, "_c", None)
        if c is not None and _lib is not None:
            _lib.oa_vad_result_free(ctypes.byref(c))
            self._c = None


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
    return VadResult(
        speech=speech,
        energy=energy,
        n_frames=n_frames,
        hop_length=int(vad.hop_length),
        frame_length=int(vad.frame_length),
        sample_rate=int(vad.sample_rate),
        _c=vad,  # freed by __del__; speech_segments() reads the C arrays directly
    )


def speech_segments(
    vad: VadResult, *, min_speech_frames: int = 3, pad_frames: int = 1
) -> List[Tuple[float, float]]:
    """Speech spans (seconds) from a VAD result, merging gaps under
    min_speech_frames and padding each side by pad_frames."""
    lib = load_library()
    c = vad._c
    if c is None:
        raise ValueError(
            "speech_segments needs a VadResult from vad_energy() (its C buffers are gone)"
        )
    segs_ptr = ctypes.POINTER(_OaTimeSegment)()
    count = ctypes.c_int(0)
    st = lib.oa_speech_segments(
        ctypes.byref(c), min_speech_frames, pad_frames, ctypes.byref(segs_ptr), ctypes.byref(count)
    )
    _check(st)
    try:
        return [
            (float(segs_ptr[i].start_sec), float(segs_ptr[i].end_sec)) for i in range(count.value)
        ]
    finally:
        if segs_ptr:
            lib.oa_free(segs_ptr)


def speech_segments_from_audio(
    audio: Audio, *, min_speech_frames: int = 3, pad_frames: int = 1
) -> List[Tuple[float, float]]:
    """vad_energy() + speech_segments() in one call; the VAD result is
    dropped afterwards."""
    vad = vad_energy(audio)
    try:
        return speech_segments(vad, min_speech_frames=min_speech_frames, pad_frames=pad_frames)
    finally:
        c, vad._c = vad._c, None  # free now rather than at gc time
        if c is not None and _lib is not None:
            _lib.oa_vad_result_free(ctypes.byref(c))


# --- audio creation / file writing ------------------------------------------


def create_audio(sample_rate: int, num_channels: int, num_frames: int) -> Audio:
    """Allocate a zeroed Audio handle; fill it via audio.data() (writable)."""
    lib = load_library()
    ptr = lib.oa_audio_create(int(sample_rate), int(num_channels), int(num_frames))
    if not ptr:
        raise RuntimeError("oa_audio_create failed (invalid shape or OOM)")
    return Audio(_ptr=ptr, sample_rate=int(sample_rate), num_channels=int(num_channels),
                 num_frames=int(num_frames))


def write_wav(path: str | os.PathLike[str], audio: Audio) -> None:
    """Write 16-bit PCM WAV (the C API's current write format)."""
    lib = load_library()
    _check(lib.oa_write_wav(str(path).encode("utf-8"), audio._ptr))


# --- STFT / istft ------------------------------------------------------------

OA_WINDOW_HANN = 0
OA_WINDOW_HAMMING = 1
OA_WINDOW_RECTANGULAR = 2


@dataclass
class Spectrogram:
    data: List[float]
    n_frames: int
    n_bins: int
    hop_length: int
    n_fft: int
    sample_rate: int
    _c: Optional[_OaSpectrogram] = None  # set when copy=False; freed on __del__

    def data_view(self) -> memoryview:
        """Zero-copy float32 view over [n_frames][n_bins] (copy=False only)."""
        n = self.n_frames * self.n_bins
        if self._c is None or n <= 0 or not self._c.data:
            return memoryview(b"")
        addr = ctypes.cast(self._c.data, ctypes.c_void_p).value
        return _float_view((ctypes.c_float * n).from_address(addr), n)

    def __del__(self) -> None:
        c = getattr(self, "_c", None)
        if c is not None and _lib is not None:
            _lib.oa_spectrogram_free(ctypes.byref(c))
            self._c = None


@dataclass
class ComplexSpec:
    re: List[float]
    im: List[float]
    n_frames: int
    n_bins: int
    hop_length: int
    n_fft: int
    sample_rate: int
    _c: Optional[_OaComplexSpec] = None  # set when copy=False; freed on __del__

    def re_view(self) -> memoryview:
        """Zero-copy float32 views over [n_frames][n_bins] (copy=False only)."""
        return self._view(self._c.re if self._c else None)

    def im_view(self) -> memoryview:
        return self._view(self._c.im if self._c else None)

    def _view(self, p) -> memoryview:
        n = self.n_frames * self.n_bins
        if p is None or n <= 0:
            return memoryview(b"")
        addr = ctypes.cast(p, ctypes.c_void_p).value
        return _float_view((ctypes.c_float * n).from_address(addr), n)

    def __del__(self) -> None:
        c = getattr(self, "_c", None)
        if c is not None and _lib is not None:
            _lib.oa_complex_spec_free(ctypes.byref(c))
            self._c = None


def _stft_options(
    lib,
    n_fft: int,
    hop_length: int,
    win_length: int,
    window: int,
    center: bool,
) -> _OaStftOptions:
    opt = _OaStftOptions()
    lib.oa_stft_options_default(ctypes.byref(opt))
    opt.n_fft = n_fft
    opt.hop_length = hop_length
    opt.win_length = win_length
    opt.window = window
    opt.center = 1 if center else 0
    return opt


def _spectrogram_from_c(spec: _OaSpectrogram, copy: bool) -> Spectrogram:
    n_frames, n_bins = int(spec.n_frames), int(spec.n_bins)
    n = n_frames * n_bins
    data: List[float] = []
    if copy:
        if spec.data and n > 0:
            arr = ctypes.cast(spec.data, ctypes.POINTER(ctypes.c_float * n)).contents
            data = list(arr)
        load_library().oa_spectrogram_free(ctypes.byref(spec))
    kept = None if copy else spec
    return Spectrogram(
        data=data, n_frames=n_frames, n_bins=n_bins,
        hop_length=int(spec.hop_length), n_fft=int(spec.n_fft),
        sample_rate=int(spec.sample_rate), _c=kept,
    )


def stft(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    win_length: int = 0,
    window: int = OA_WINDOW_HANN,
    center: bool = True,
    copy: bool = True,
) -> Spectrogram:
    """Magnitude STFT (mono mixdown), frames x bins."""
    lib = load_library()
    opt = _stft_options(lib, n_fft, hop_length, win_length, window, center)
    spec = _OaSpectrogram()
    _check(lib.oa_stft(audio._ptr, ctypes.byref(opt), ctypes.byref(spec)))
    return _spectrogram_from_c(spec, copy)


def stft_complex(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    win_length: int = 0,
    window: int = OA_WINDOW_HANN,
    center: bool = True,
    copy: bool = True,
) -> ComplexSpec:
    """Complex STFT (keeps phase for istft), frames x bins."""
    lib = load_library()
    opt = _stft_options(lib, n_fft, hop_length, win_length, window, center)
    spec = _OaComplexSpec()
    _check(lib.oa_stft_complex(audio._ptr, ctypes.byref(opt), ctypes.byref(spec)))
    n_frames, n_bins = int(spec.n_frames), int(spec.n_bins)
    n = n_frames * n_bins

    def copy_arr(p) -> List[float]:
        if p and n > 0:
            return list(ctypes.cast(p, ctypes.POINTER(ctypes.c_float * n)).contents)
        return []

    if copy:
        re, im = copy_arr(spec.re), copy_arr(spec.im)
        load_library().oa_complex_spec_free(ctypes.byref(spec))
        kept = None
    else:
        re, im, kept = [], [], spec
    return ComplexSpec(
        re=re, im=im, n_frames=n_frames, n_bins=n_bins,
        hop_length=int(spec.hop_length), n_fft=int(spec.n_fft),
        sample_rate=int(spec.sample_rate), _c=kept,
    )


def istft(spec: ComplexSpec) -> Audio:
    """Overlap-add inverse; returns a new owned mono Audio handle."""
    lib = load_library()
    c = spec._c
    owned: Optional[_OaComplexSpec] = None
    if c is None:
        # Python-side copies: build a transient C struct whose arrays point
        # at ctypes buffers we allocate here (alive for the duration).
        n = spec.n_frames * spec.n_bins
        owned = _OaComplexSpec()
        owned.re = ctypes.cast(
            (ctypes.c_float * n)(*spec.re) if n else None, ctypes.POINTER(ctypes.c_float))
        owned.im = ctypes.cast(
            (ctypes.c_float * n)(*spec.im) if n else None, ctypes.POINTER(ctypes.c_float))
        owned.n_frames = spec.n_frames
        owned.n_bins = spec.n_bins
        owned.hop_length = spec.hop_length
        owned.n_fft = spec.n_fft
        owned.sample_rate = spec.sample_rate
        c = owned
    ptr = lib.oa_istft(ctypes.byref(c))
    if not ptr:
        raise RuntimeError("oa_istft failed (invalid spectrogram or OOM)")
    info = _OaAudioInfo()
    _check(lib.oa_audio_get_info(ptr, ctypes.byref(info)))
    return Audio(_ptr=ptr, sample_rate=info.sample_rate,
                 num_channels=info.num_channels, num_frames=info.num_frames)


class StftStream:
    """Incremental STFT; frames match the batch transform bit for bit."""

    def __init__(self, n_fft: int = 512, hop_length: int = 160, win_length: int = 0,
                 window: int = OA_WINDOW_HANN, center: bool = True) -> None:
        lib = load_library()
        self._ptr = lib.oa_stft_stream_create(
            int(n_fft), int(hop_length), int(win_length), int(window), 1 if center else 0)
        if not self._ptr:
            raise RuntimeError("oa_stft_stream_create failed")

    def push(self, mono) -> Spectrogram:
        """Append mono samples (sequence of floats or a float32 buffer);
        returns the newly completed frames."""
        lib = load_library()
        arr = _as_float_array(mono)
        spec = _OaSpectrogram()
        _check(lib.oa_stft_stream_push(self._ptr, arr, len(arr), ctypes.byref(spec)))
        return _spectrogram_from_c(spec, copy=True)

    def flush(self) -> Spectrogram:
        """Finalize; emits the trailing frame (if any)."""
        lib = load_library()
        spec = _OaSpectrogram()
        _check(lib.oa_stft_stream_flush(self._ptr, ctypes.byref(spec)))
        return _spectrogram_from_c(spec, copy=True)

    def close(self) -> None:
        if getattr(self, "_ptr", None):
            load_library().oa_stft_stream_destroy(self._ptr)
            self._ptr = None

    def __del__(self) -> None:
        self.close()


class IstftStream:
    """Incremental istft (center=false framings)."""

    def __init__(self, n_fft: int = 512, hop_length: int = 160, win_length: int = 0,
                 window: int = OA_WINDOW_HANN, sample_rate: int = 16000) -> None:
        lib = load_library()
        self._ptr = lib.oa_istft_stream_create(
            int(n_fft), int(hop_length), int(win_length), int(window), int(sample_rate))
        if not self._ptr:
            raise RuntimeError("oa_istft_stream_create failed")

    def push(self, re, im) -> List[float]:
        """Feed one complex frame (n_bins values each); returns new samples."""
        lib = load_library()
        re_arr, im_arr = _as_float_array(re), _as_float_array(im)
        if len(re_arr) != len(im_arr):
            raise ValueError("re/im length mismatch")
        out = ctypes.POINTER(ctypes.c_float)()
        count = ctypes.c_int(0)
        _check(lib.oa_istft_stream_push(
            self._ptr, re_arr, im_arr, ctypes.byref(out), ctypes.byref(count)))
        try:
            return _take_floats(out, count.value)
        finally:
            if out:
                lib.oa_free(out)

    def flush(self) -> List[float]:
        lib = load_library()
        out = ctypes.POINTER(ctypes.c_float)()
        count = ctypes.c_int(0)
        _check(lib.oa_istft_stream_flush(self._ptr, ctypes.byref(out), ctypes.byref(count)))
        try:
            return _take_floats(out, count.value)
        finally:
            if out:
                lib.oa_free(out)

    def close(self) -> None:
        if getattr(self, "_ptr", None):
            load_library().oa_istft_stream_destroy(self._ptr)
            self._ptr = None

    def __del__(self) -> None:
        self.close()


def _as_float_array(values):
    """A ctypes float array from a float32 buffer or a Python sequence."""
    if isinstance(values, ctypes.Array):
        return values
    if isinstance(values, memoryview):
        values = values.cast("B").tobytes()
    if isinstance(values, (bytes, bytearray)):
        n = len(values) // 4
        return (ctypes.c_float * n).from_buffer_copy(bytes(values[: n * 4]))
    seq = list(values)
    return (ctypes.c_float * len(seq))(*seq)


def _take_floats(p, n: int) -> List[float]:
    if p and n > 0:
        return list(ctypes.cast(p, ctypes.POINTER(ctypes.c_float * n)).contents)
    return []


# --- buffer ops ---------------------------------------------------------------


def _wrap_audio(ptr) -> Audio:
    if not ptr:
        raise RuntimeError("oa_ops call failed (layout mismatch, empty or invalid input)")
    lib = load_library()
    info = _OaAudioInfo()
    _check(lib.oa_audio_get_info(ptr, ctypes.byref(info)))
    return Audio(_ptr=ptr, sample_rate=info.sample_rate,
                 num_channels=info.num_channels, num_frames=info.num_frames)


def add(a: Audio, b: Audio) -> Audio:
    """Sample-wise sum (not saturated)."""
    return _wrap_audio(load_library().oa_ops_add(a._ptr, b._ptr))


def mix_weighted(a: Audio, weight_a: float, b: Audio, weight_b: float) -> Audio:
    return _wrap_audio(load_library().oa_ops_mix_weighted(a._ptr, float(weight_a), b._ptr, float(weight_b)))


def concat(a: Audio, b: Audio) -> Audio:
    """Concatenate along time; formats must match."""
    return _wrap_audio(load_library().oa_ops_concat(a._ptr, b._ptr))


def reverse(a: Audio) -> Audio:
    return _wrap_audio(load_library().oa_ops_reverse(a._ptr))


def pad(a: Audio, head_frames: int = 0, tail_frames: int = 0) -> Audio:
    return _wrap_audio(load_library().oa_ops_pad(a._ptr, int(head_frames), int(tail_frames)))


def clip(a: Audio, lo: float, hi: float) -> Audio:
    return _wrap_audio(load_library().oa_ops_clip(a._ptr, float(lo), float(hi)))


def normalize_peak(a: Audio, target: float = 1.0) -> Audio:
    return _wrap_audio(load_library().oa_ops_normalize_peak(a._ptr, float(target)))


def normalize_rms(a: Audio, target_rms: float = 0.1) -> Audio:
    return _wrap_audio(load_library().oa_ops_normalize_rms(a._ptr, float(target_rms)))


def quantize(a: Audio, bits: int) -> Audio:
    """Snap to an 8/16/24/32-bit grid."""
    return _wrap_audio(load_library().oa_ops_quantize(a._ptr, int(bits)))


def convert_channels(a: Audio, target_channels: int) -> Audio:
    return _wrap_audio(load_library().oa_ops_convert_channels(a._ptr, int(target_channels)))


def swap_stereo(a: Audio) -> Audio:
    return _wrap_audio(load_library().oa_ops_swap_stereo(a._ptr))


# --- analysis breadth: spectral VAD / SNR / spans / onsets -------------------


@dataclass
class SpectralVadResult:
    speech: List[int]
    level_db: List[float]
    periodicity: List[float]
    n_frames: int
    hop_length: int
    frame_length: int
    sample_rate: int
    noise_db: float
    _c: Optional[_OaSpectralVadResult] = None  # keeps C arrays alive for speech_segments()

    def __del__(self) -> None:
        c = getattr(self, "_c", None)
        if c is not None and _lib is not None:
            _lib.oa_spectral_vad_result_free(ctypes.byref(c))
            self._c = None


def vad_spectral(audio: Audio) -> SpectralVadResult:
    """VAD on frame level plus spectral periodicity; rejects loud
    noise-like frames an energy gate accepts."""
    lib = load_library()
    opt = _OaSpectralVadOptions()
    lib.oa_spectral_vad_options_default(ctypes.byref(opt))
    vad = _OaSpectralVadResult()
    _check(lib.oa_vad_spectral(audio._ptr, ctypes.byref(opt), ctypes.byref(vad)))
    n = int(vad.n_frames)

    def copy_arr(p, cty):
        if p and n > 0:
            return list(ctypes.cast(p, ctypes.POINTER(cty * n)).contents)
        return []

    return SpectralVadResult(
        speech=copy_arr(vad.speech, ctypes.c_ubyte),
        level_db=copy_arr(vad.level_db, ctypes.c_float),
        periodicity=copy_arr(vad.periodicity, ctypes.c_float),
        n_frames=n,
        hop_length=int(vad.hop_length),
        frame_length=int(vad.frame_length),
        sample_rate=int(vad.sample_rate),
        noise_db=float(vad.noise_db),
        _c=vad,
    )


def speech_segments_spectral(
    vad: SpectralVadResult, *, min_speech_frames: int = 3, pad_frames: int = 1
) -> List[Tuple[float, float]]:
    """Speech spans (seconds) from a vad_spectral() result."""
    lib = load_library()
    c = vad._c
    if c is None:
        raise ValueError("speech_segments_spectral needs a live vad_spectral() result")
    segs_ptr = ctypes.POINTER(_OaTimeSegment)()
    count = ctypes.c_int(0)
    _check(lib.oa_speech_segments_spectral(
        ctypes.byref(c), min_speech_frames, pad_frames,
        ctypes.byref(segs_ptr), ctypes.byref(count)))
    try:
        return [
            (float(segs_ptr[i].start_sec), float(segs_ptr[i].end_sec)) for i in range(count.value)
        ]
    finally:
        if segs_ptr:
            lib.oa_free(segs_ptr)


@dataclass
class SnrResult:
    snr_db: float
    signal_db: float
    noise_db: float
    frame_db: List[float]
    n_frames: int


def estimate_snr(audio: Audio) -> SnrResult:
    """Blind SNR from the spread of short-time frame levels."""
    lib = load_library()
    opt = _OaSnrOptions()
    lib.oa_snr_options_default(ctypes.byref(opt))
    r = _OaSnrResult()
    _check(lib.oa_estimate_snr(audio._ptr, ctypes.byref(opt), ctypes.byref(r)))
    n = int(r.n_frames)
    frame_db = []
    if r.frame_db and n > 0:
        frame_db = list(ctypes.cast(r.frame_db, ctypes.POINTER(ctypes.c_float * n)).contents)
    out = SnrResult(snr_db=float(r.snr_db), signal_db=float(r.signal_db),
                    noise_db=float(r.noise_db), frame_db=frame_db, n_frames=n)
    lib.oa_snr_result_free(ctypes.byref(r))
    return out


def nonsilent_segments(
    audio: Audio, *, frame_length: int = 400, hop_length: int = 160, top_db: float = 60.0
) -> List[Tuple[float, float]]:
    """Spans within top_db of the loudest frame (seconds)."""
    lib = load_library()
    opt = _OaSilenceOptions()
    lib.oa_silence_options_default(ctypes.byref(opt))
    opt.frame_length = frame_length
    opt.hop_length = hop_length
    opt.top_db = top_db
    segs_ptr = ctypes.POINTER(_OaTimeSegment)()
    count = ctypes.c_int(0)
    _check(lib.oa_nonsilent_segments(
        audio._ptr, ctypes.byref(opt), ctypes.byref(segs_ptr), ctypes.byref(count)))
    try:
        return [
            (float(segs_ptr[i].start_sec), float(segs_ptr[i].end_sec)) for i in range(count.value)
        ]
    finally:
        if segs_ptr:
            lib.oa_free(segs_ptr)


def detect_onsets(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    n_mels: int = 40,
    delta: float = 3.0,
    wait: int = 3,
) -> List[float]:
    """Onset times (seconds) from per-band level rises in the log-mel
    spectrogram."""
    lib = load_library()
    opt = _OaOnsetOptions()
    lib.oa_onset_options_default(ctypes.byref(opt))
    opt.n_fft = n_fft
    opt.hop_length = hop_length
    opt.n_mels = n_mels
    opt.delta = delta
    opt.wait = wait
    times_ptr = ctypes.POINTER(ctypes.c_double)()
    count = ctypes.c_int(0)
    _check(lib.oa_detect_onsets(
        audio._ptr, ctypes.byref(opt), ctypes.byref(times_ptr), ctypes.byref(count)))
    try:
        return [float(times_ptr[i]) for i in range(count.value)]
    finally:
        if times_ptr:
            lib.oa_free(times_ptr)


# --- dsp breadth: filters / multichannel / griffin-lim / time-scale ----------


@dataclass
class BiquadCoeffs:
    b0: float
    b1: float
    b2: float
    a1: float
    a2: float

    def _c(self) -> _OaBiquadCoeffs:
        c = _OaBiquadCoeffs()
        c.b0, c.b1, c.b2, c.a1, c.a2 = (
            self.b0, self.b1, self.b2, self.a1, self.a2)
        return c


def biquad_lowpass(sample_rate: int, cutoff_hz: float, q: float = 0.0) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_lowpass(int(sample_rate), float(cutoff_hz), float(q), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def biquad_highpass(sample_rate: int, cutoff_hz: float, q: float = 0.0) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_highpass(int(sample_rate), float(cutoff_hz), float(q), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def biquad_bandpass(sample_rate: int, center_hz: float, q: float = 0.0) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_bandpass(int(sample_rate), float(center_hz), float(q), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def biquad_notch(sample_rate: int, center_hz: float, q: float = 0.0) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_notch(int(sample_rate), float(center_hz), float(q), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def biquad_peaking(sample_rate: int, center_hz: float, q: float, gain_db: float) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_peaking(
        int(sample_rate), float(center_hz), float(q), float(gain_db), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def biquad_lowshelf(sample_rate: int, cutoff_hz: float, gain_db: float) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_lowshelf(
        int(sample_rate), float(cutoff_hz), float(gain_db), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def biquad_highshelf(sample_rate: int, cutoff_hz: float, gain_db: float) -> BiquadCoeffs:
    lib = load_library()
    c = _OaBiquadCoeffs()
    _check(lib.oa_biquad_highshelf(
        int(sample_rate), float(cutoff_hz), float(gain_db), ctypes.byref(c)))
    return BiquadCoeffs(c.b0, c.b1, c.b2, c.a1, c.a2)


def apply_biquad(audio: Audio, coeffs: BiquadCoeffs, stages: int = 1) -> Audio:
    """Filter through a biquad design, `stages` times in cascade."""
    return _wrap_audio(load_library().oa_apply_biquad(audio._ptr, coeffs._c(), int(stages)))


def apply_fir(audio: Audio, taps) -> Audio:
    """Direct FIR convolution ('same', causal)."""
    arr = _as_float_array(taps)
    return _wrap_audio(load_library().oa_apply_fir(audio._ptr, arr, len(arr)))


def fft_convolve(audio: Audio, kernel) -> Audio:
    """FFT-based linear convolution ('same', causal); for long kernels."""
    arr = _as_float_array(kernel)
    return _wrap_audio(load_library().oa_fft_convolve(audio._ptr, arr, len(arr)))


def stft_channels(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    win_length: int = 0,
    window: int = OA_WINDOW_HANN,
    center: bool = True,
) -> List[Spectrogram]:
    """One magnitude spectrogram per input channel (no downmix)."""
    lib = load_library()
    opt = _stft_options(lib, n_fft, hop_length, win_length, window, center)
    arr = ctypes.POINTER(_OaSpectrogram)()
    count = ctypes.c_int(0)
    _check(lib.oa_stft_channels(audio._ptr, ctypes.byref(opt),
                                ctypes.byref(arr), ctypes.byref(count)))
    out: List[Spectrogram] = []
    try:
        for i in range(count.value):
            out.append(_spectrogram_from_c(arr[i], copy=True))
    finally:
        if arr:
            lib.oa_free(arr)
    return out


def stft_complex_channels(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    win_length: int = 0,
    window: int = OA_WINDOW_HANN,
    center: bool = True,
) -> List[ComplexSpec]:
    """One complex spectrogram per input channel; invert with istft_channels()."""
    lib = load_library()
    opt = _stft_options(lib, n_fft, hop_length, win_length, window, center)
    arr = ctypes.POINTER(_OaComplexSpec)()
    count = ctypes.c_int(0)
    _check(lib.oa_stft_complex_channels(audio._ptr, ctypes.byref(opt),
                                        ctypes.byref(arr), ctypes.byref(count)))
    out: List[ComplexSpec] = []
    try:
        for i in range(count.value):
            spec = arr[i]
            n_frames, n_bins = int(spec.n_frames), int(spec.n_bins)
            n = n_frames * n_bins

            def copy_arr(p) -> List[float]:
                if p and n > 0:
                    return list(ctypes.cast(p, ctypes.POINTER(ctypes.c_float * n)).contents)
                return []

            out.append(ComplexSpec(
                re=copy_arr(spec.re), im=copy_arr(spec.im),
                n_frames=n_frames, n_bins=n_bins,
                hop_length=int(spec.hop_length), n_fft=int(spec.n_fft),
                sample_rate=int(spec.sample_rate)))
            lib.oa_complex_spec_free(ctypes.byref(spec))
    finally:
        if arr:
            lib.oa_free(arr)
    return out


def istft_channels(channels: List[ComplexSpec]) -> Audio:
    """Overlap-add inverse of stft_complex_channels(): one channel per spec."""
    if not channels:
        raise ValueError("istft_channels needs at least one channel")
    lib = load_library()
    n = channels[0].n_frames * channels[0].n_bins
    c_arr = (_OaComplexSpec * len(channels))()
    for i, ch in enumerate(channels):
        if ch.n_frames * ch.n_bins != n:
            raise ValueError("channels must share one framing")
        c = c_arr[i]
        if ch._c is not None:
            ctypes.memmove(ctypes.byref(c), ctypes.byref(ch._c), ctypes.sizeof(_OaComplexSpec))
            # point the arrays at our own copies so the caller's lifetime rules hold
            c.re = ctypes.cast((ctypes.c_float * n)(*ch.re), ctypes.POINTER(ctypes.c_float))
            c.im = ctypes.cast((ctypes.c_float * n)(*ch.im), ctypes.POINTER(ctypes.c_float))
        else:
            c.re = ctypes.cast((ctypes.c_float * n)(*ch.re), ctypes.POINTER(ctypes.c_float))
            c.im = ctypes.cast((ctypes.c_float * n)(*ch.im), ctypes.POINTER(ctypes.c_float))
            c.n_frames = ch.n_frames
            c.n_bins = ch.n_bins
            c.hop_length = ch.hop_length
            c.n_fft = ch.n_fft
            c.win_length = 0
            c.window = OA_WINDOW_HANN
            c.center = 1
            c.sample_rate = ch.sample_rate
    out = ctypes.c_void_p()
    _check(lib.oa_istft_channels(ctypes.cast(c_arr, ctypes.POINTER(_OaComplexSpec)),
                                 len(channels), ctypes.byref(out)))
    info = _OaAudioInfo()
    _check(lib.oa_audio_get_info(out, ctypes.byref(info)))
    return Audio(_ptr=out, sample_rate=info.sample_rate,
                 num_channels=info.num_channels, num_frames=info.num_frames)


def griffin_lim(
    mag: Spectrogram,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    num_channels: int = 1,
    iterations: int = 32,
    seed: int = 0,
) -> Audio:
    """Resynthesize audio whose magnitude STFT matches `mag` (phase discarded)."""
    lib = load_library()
    opt = _stft_options(lib, n_fft, hop_length, 0, OA_WINDOW_HANN, True)
    c = _OaSpectrogram()
    n = mag.n_frames * mag.n_bins
    arr = (ctypes.c_float * n)(*mag.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = mag.n_frames
    c.n_bins = mag.n_bins
    c.hop_length = mag.hop_length
    c.n_fft = mag.n_fft
    c.sample_rate = mag.sample_rate
    out = ctypes.c_void_p()
    _check(lib.oa_griffin_lim(ctypes.byref(c), ctypes.byref(opt), int(num_channels),
                              int(iterations), int(seed), ctypes.byref(out)))
    info = _OaAudioInfo()
    _check(lib.oa_audio_get_info(out, ctypes.byref(info)))
    return Audio(_ptr=out, sample_rate=info.sample_rate,
                 num_channels=info.num_channels, num_frames=info.num_frames)


def time_stretch(
    audio: Audio, rate: float, *, frame_length: int = 0, hop_length: int = 0, tolerance: int = 0
) -> Audio:
    """WSOLA stretch: rate 2 halves the duration; pitch unchanged."""
    lib = load_library()
    opt = _OaTimeStretchOptions()
    lib.oa_time_stretch_options_default(ctypes.byref(opt))
    opt.frame_length = frame_length
    opt.hop_length = hop_length
    opt.tolerance = tolerance
    return _wrap_audio(load_library().oa_time_stretch(audio._ptr, float(rate), ctypes.byref(opt)))


def pitch_shift(
    audio: Audio, semitones: float, *, frame_length: int = 0, hop_length: int = 0,
    tolerance: int = 0
) -> Audio:
    """Shift pitch by semitones, duration kept (formants move with it)."""
    lib = load_library()
    opt = _OaTimeStretchOptions()
    lib.oa_time_stretch_options_default(ctypes.byref(opt))
    opt.frame_length = frame_length
    opt.hop_length = hop_length
    opt.tolerance = tolerance
    return _wrap_audio(
        load_library().oa_pitch_shift(audio._ptr, float(semitones), ctypes.byref(opt)))


def clone(audio: Audio) -> Audio:
    """Independent deep copy (AudioBuffer::clone)."""
    return _wrap_audio(load_library().oa_audio_clone(audio._ptr))


def set_num_threads(n: int) -> None:
    """Worker count for parallel entry points (n < 1 clamps to serial)."""
    load_library().oa_set_num_threads(int(n))


def get_num_threads() -> int:
    return int(load_library().oa_get_num_threads())


def write_wav_bits(path: str | os.PathLike[str], audio: Audio, bits: int) -> None:
    """Write WAV at an explicit width: 16 / 24 (PCM) or 32 (float)."""
    lib = load_library()
    _check(lib.oa_write_wav_bits(str(path).encode("utf-8"), audio._ptr, int(bits)))


# --- features breadth: mfcc / descriptors / frontend --------------------------


def mfcc(
    audio: Audio,
    *,
    n_fft: int = 512,
    hop_length: int = 160,
    n_mels: int = 80,
    n_mfcc: int = 13,
    win_length: int = 0,
    window: int = OA_WINDOW_HANN,
    center: bool = True,
    fmin: float = 0.0,
    fmax: float = 0.0,
    power: bool = True,
) -> Spectrogram:
    """MFCC: mel -> log -> DCT; n_bins of the result is n_mfcc."""
    lib = load_library()
    opt = _OaMfccOptions()
    lib.oa_mfcc_options_default(ctypes.byref(opt))
    opt.mel.n_fft = n_fft
    opt.mel.hop_length = hop_length
    opt.mel.n_mels = n_mels
    opt.mel.log_mel = 1
    opt.mel.win_length = win_length
    opt.mel.window = window
    opt.mel.center = 1 if center else 0
    opt.mel.fmin = fmin
    opt.mel.fmax = fmax
    opt.mel.power = 1 if power else 0
    opt.n_mfcc = n_mfcc
    spec = _OaSpectrogram()
    _check(lib.oa_mfcc(audio._ptr, ctypes.byref(opt), ctypes.byref(spec)))
    return _spectrogram_from_c(spec, copy=True)


def _descriptor(spec: Spectrogram, name: str, *args) -> List[float]:
    lib = load_library()
    c = _OaSpectrogram()
    n = spec.n_frames * spec.n_bins
    arr = (ctypes.c_float * n)(*spec.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = spec.n_frames
    c.n_bins = spec.n_bins
    c.hop_length = spec.hop_length
    c.n_fft = spec.n_fft
    c.sample_rate = spec.sample_rate
    out = ctypes.POINTER(ctypes.c_float)()
    count = ctypes.c_int(0)
    fn = getattr(lib, name)
    _check(fn(ctypes.byref(c), *args, ctypes.byref(out), ctypes.byref(count)))
    try:
        return _take_floats(out, count.value)
    finally:
        if out:
            lib.oa_free(out)


def spectral_centroid(spec: Spectrogram) -> List[float]:
    """Per-frame centroid in Hz."""
    return _descriptor(spec, "oa_spectral_centroid")


def spectral_bandwidth(spec: Spectrogram) -> List[float]:
    """Per-frame bandwidth in Hz (pinned at the centroid)."""
    return _descriptor(spec, "oa_spectral_bandwidth")


def spectral_rolloff(spec: Spectrogram, percent: float = 0.85) -> List[float]:
    """Per-frame rolloff frequency at `percent` of the energy."""
    return _descriptor(spec, "oa_spectral_rolloff", ctypes.c_float(percent))


def spectral_flatness(spec: Spectrogram) -> List[float]:
    """Per-frame geometric/arithmetic mean ratio (0..1)."""
    return _descriptor(spec, "oa_spectral_flatness")


def spectral_flux(spec: Spectrogram) -> List[float]:
    """Per-frame positive spectral flux (first frame 0)."""
    return _descriptor(spec, "oa_spectral_flux")


def delta(feats: Spectrogram, width: int = 2) -> Spectrogram:
    """First differences along time, ±width frames."""
    lib = load_library()
    c = _OaSpectrogram()
    n = feats.n_frames * feats.n_bins
    arr = (ctypes.c_float * n)(*feats.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = feats.n_frames
    c.n_bins = feats.n_bins
    c.hop_length = feats.hop_length
    c.n_fft = feats.n_fft
    c.sample_rate = feats.sample_rate
    out = _OaSpectrogram()
    _check(lib.oa_delta(ctypes.byref(c), int(width), ctypes.byref(out)))
    return _spectrogram_from_c(out, copy=True)


def fbank_from_spectrogram(
    spec: Spectrogram, n_filters: int, fmin: float = 0.0, fmax: float = 0.0
) -> Spectrogram:
    """Linear triangular filterbank over the bins (the non-mel sibling)."""
    lib = load_library()
    c = _OaSpectrogram()
    n = spec.n_frames * spec.n_bins
    arr = (ctypes.c_float * n)(*spec.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = spec.n_frames
    c.n_bins = spec.n_bins
    c.hop_length = spec.hop_length
    c.n_fft = spec.n_fft
    c.sample_rate = spec.sample_rate
    out = _OaSpectrogram()
    _check(lib.oa_fbank_from_spectrogram(
        ctypes.byref(c), int(n_filters), float(fmin), float(fmax), ctypes.byref(out)))
    return _spectrogram_from_c(out, copy=True)


def power_to_db(spec: Spectrogram, amin: float = 1e-10, top_db: float = 80.0) -> Spectrogram:
    """10*log10(max(v, amin)) referenced to the map max, clamped to top_db."""
    lib = load_library()
    c = _OaSpectrogram()
    n = spec.n_frames * spec.n_bins
    arr = (ctypes.c_float * n)(*spec.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = spec.n_frames
    c.n_bins = spec.n_bins
    c.hop_length = spec.hop_length
    c.n_fft = spec.n_fft
    c.sample_rate = spec.sample_rate
    out = _OaSpectrogram()
    _check(lib.oa_power_to_db(
        ctypes.byref(c), float(amin), float(top_db), ctypes.byref(out)))
    return _spectrogram_from_c(out, copy=True)


def db_to_power(spec: Spectrogram) -> Spectrogram:
    """10^(db/10)."""
    lib = load_library()
    c = _OaSpectrogram()
    n = spec.n_frames * spec.n_bins
    arr = (ctypes.c_float * n)(*spec.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = spec.n_frames
    c.n_bins = spec.n_bins
    c.hop_length = spec.hop_length
    c.n_fft = spec.n_fft
    c.sample_rate = spec.sample_rate
    out = _OaSpectrogram()
    _check(lib.oa_db_to_power(ctypes.byref(c), ctypes.byref(out)))
    return _spectrogram_from_c(out, copy=True)


def cmvn(feats: Spectrogram, variance_normalize: bool = True) -> Spectrogram:
    """Per-bin mean/variance normalization over time."""
    lib = load_library()
    c = _OaSpectrogram()
    n = feats.n_frames * feats.n_bins
    arr = (ctypes.c_float * n)(*feats.data) if n else None
    c.data = ctypes.cast(arr, ctypes.POINTER(ctypes.c_float))
    c.n_frames = feats.n_frames
    c.n_bins = feats.n_bins
    c.hop_length = feats.hop_length
    c.n_fft = feats.n_fft
    c.sample_rate = feats.sample_rate
    out = _OaSpectrogram()
    _check(lib.oa_cmvn(ctypes.byref(c), 1 if variance_normalize else 0, ctypes.byref(out)))
    return _spectrogram_from_c(out, copy=True)
