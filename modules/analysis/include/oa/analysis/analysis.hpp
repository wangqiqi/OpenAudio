#pragma once

#include <oa/core/core.hpp>
#include <oa/dnn/dnn.hpp>

#include <utility>
#include <vector>

namespace oa {
namespace analysis {

struct VadOptions {
  int frame_length = 400;   // @16kHz ≈ 25ms
  int hop_length = 160;     // @16kHz ≈ 10ms
  float energy_threshold = 0.01f;
  /// If true, threshold = max(energy_threshold, percentile of frame energies).
  bool adaptive = true;
  float adaptive_percentile = 0.2f;  // relative to max energy
  float zcr_max = 0.35f;             // reject very noisy/fricative-only frames if energy mid
  bool use_zcr = false;
};

struct TimeSegment {
  double start_sec = 0.0;
  double end_sec = 0.0;
};

struct VadResult {
  std::vector<bool> speech;     // per frame
  std::vector<float> energy;    // RMS per frame
  std::vector<float> zcr;       // zero-crossing rate per frame
  int hop_length = 0;
  int frame_length = 0;
  int sample_rate = 0;
};

/// Energy (+ optional ZCR) voice activity detection.
StatusOr<VadResult> vadEnergy(const AudioBuffer& input, const VadOptions& opt = {});

/// Merge contiguous speech frames into time segments (seconds).
std::vector<TimeSegment> speechSegments(const VadResult& vad, int min_speech_frames = 3,
                                        int pad_frames = 1);

struct ValleyOptions {
  /// Moving-average window over the frame energies (odd, clamped to [1, frames]).
  int smooth_frames = 3;
  /// A candidate must dip below this fraction of the range's mean frame energy.
  float depth_ratio = 0.35f;
  /// Greedy thinning: kept valleys are at least this far apart (deepest first).
  double min_separation_sec = 0.08;
  /// Cap on returned valleys (the deepest ones are kept).
  std::size_t max_valleys = 64;
};

/// Candidate word/pause boundary times (seconds, frame-start convention like
/// `speechSegments`) inside `range`: local minima of the smoothed frame energy
/// that fall below `depth_ratio` × the range's mean frame energy, greedily
/// thinned to `min_separation_sec` and returned in time order. Empty when the
/// range holds no frames or no qualifying minimum. Callers snap text boundaries
/// onto these (e.g. ASR prefill word edges); this is a heuristic, not an
/// alignment.
std::vector<double> energyValleys(const VadResult& vad, TimeSegment range,
                                  const ValleyOptions& opt = {});

// --- Spectral voice activity detection ---

struct SpectralVadOptions {
  int n_fft = 512;               // analysis window (≈32 ms @16kHz)
  int hop_length = 160;          // @16kHz ≈ 10ms
  float noise_percentile = 0.1f; // frame-level quantile read as the noise floor
  float level_threshold_db = 8.f;   // frame must stand this far above the noise floor
  float periodicity_min = 0.5f;  // shape gate: a periodic (voiced) spectrum is required ...
  float strong_level_db = 20.f;  // ... unless the frame stands this far above the floor
  float fmin = 80.f;             // periodicity search range (Hz)
  float fmax = 400.f;
  int hangover_frames = 5;       // decisions are widened by this many frames on each side
};

struct SpectralVadResult {
  std::vector<bool> speech;       // per frame
  std::vector<float> level_db;    // level per frame (dB)
  std::vector<float> periodicity; // normalized autocorrelation peak per frame, [0, 1]
  float noise_db = 0.f;           // estimated noise floor
  int hop_length = 0;
  int frame_length = 0;           // == n_fft
  int sample_rate = 0;
};

/// VAD on level plus spectral shape. The noise floor is read from the
/// quietest frames, so the signal needs a share of noise-only frames at
/// least as large as `noise_percentile`; a frame is speech when it is loud
/// enough and periodic enough (voiced), or loud enough on its own
/// (fricatives, bursts). The gate sits on the noise floor where vadEnergy's
/// sits on the peak, so on a clean recording this keeps quiet consonants
/// that a peak-relative gate drops; in steady noise the periodicity gate is
/// what rejects loud noise-like frames that a level gate alone accepts.
StatusOr<SpectralVadResult> vadSpectral(const AudioBuffer& input,
                                        const SpectralVadOptions& opt = {});

/// speechSegments() for vadSpectral() results (same merging rules).
std::vector<TimeSegment> speechSegments(const SpectralVadResult& vad, int min_speech_frames = 3,
                                        int pad_frames = 1);

// --- Neural VAD (silero-vad ONNX via oa::dnn; MIT model in an external bundle) ---

struct NeuralVadOptions {
  /// Bundle directory: silero_vad.onnx + MANIFEST (license-checked on create).
  std::string model_path;
  /// Backend name for dnn::createBackend ("onnxruntime" in production; tests
  /// inject a fake backend through NeuralVad::adopt instead).
  std::string backend = "onnxruntime";
  int sample_rate = 16000;        /// 8000 or 16000 (silero supports both)
  int chunk_samples = 512;        /// 512 @16 kHz, 256 @8 kHz
  float speech_threshold = 0.5f;  /// per-chunk probability gate
  int min_speech_chunks = 3;      /// segment merging (same rules as speechSegments)
  int pad_chunks = 1;
};

struct NeuralVadResult {
  std::vector<float> speech_prob;     /// one probability per chunk, [0, 1]
  std::vector<TimeSegment> segments;  /// merged speech spans (seconds)
  int chunk_samples = 0;
  int sample_rate = 0;
};

/// Streaming neural VAD: feed fixed-size mono chunks, read a speech
/// probability per chunk; the recurrent state AND the trailing 64-sample
/// (16 kHz) / 32-sample (8 kHz) context live in the handle — the v5 ONNX
/// export expects the caller to prepend that context, matching the official
/// Python wrapper. Chunk boundaries must line up with feed() (512 samples
/// @16 kHz / 256 @8 kHz). Not thread-safe. The model file is external
/// (bundle, license-checked); nothing ships in-tree. Default-constructed
/// handles are empty; feed() returns an error on them.
class NeuralVad {
 public:
  NeuralVad() = default;

  /// Load <model_path>/silero_vad.onnx through the named backend after
  /// checking the bundle MANIFEST against the default license policy.
  /// Missing MANIFEST / rejected license / unloadable model return errors.
  static StatusOr<NeuralVad> create(const NeuralVadOptions& opt = {});

  /// Test/driver entry: adopt an already-loaded session (fake backend),
  /// skipping bundle checks; `opt.model_path` is unused on this path.
  static StatusOr<NeuralVad> adopt(dnn::Session session, const NeuralVadOptions& opt = {});

  /// Feed exactly chunk_samples mono samples at the configured rate; returns
  /// the speech probability [0, 1] for this chunk and advances state + the
  /// trailing sample context.
  StatusOr<float> feed(const AudioBuffer& chunk);

  int chunks() const { return chunks_; }

 private:
  dnn::Session session_;
  NeuralVadOptions opt_;
  dnn::Tensor state_;
  dnn::Tensor sr_;
  std::vector<float> context_;  /// trailing samples prepended to the next chunk
  int chunks_ = 0;
};

/// Threshold chunk probabilities and merge runs into time segments (the
/// speechSegments merging rules, one "frame" = one chunk). Chunk i spans
/// [i*chunk, (i+1)*chunk) seconds at `sample_rate`.
std::vector<TimeSegment> neuralSegments(const std::vector<float>& speech_prob,
                                        int chunk_samples, int sample_rate, float threshold,
                                        int min_speech_chunks = 3, int pad_chunks = 1);

/// Whole-clip neural VAD: mix to mono, resample to the option rate, split
/// into chunks (last one zero-padded), run the streaming model and merge.
StatusOr<NeuralVadResult> vadNeural(const AudioBuffer& input,
                                    const NeuralVadOptions& opt = {});

// --- Level statistics and silence segmentation ---

struct SnrOptions {
  int frame_length = 400;           // @16kHz ≈ 25ms
  int hop_length = 160;             // @16kHz ≈ 10ms
  float noise_percentile = 0.1f;    // frame-level quantile read as the noise floor
  float signal_percentile = 0.95f;  // frame-level quantile read as the signal level
};

struct SnrResult {
  double snr_db = 0.0;     // signal_db - noise_db
  double signal_db = 0.0;  // frame level at signal_percentile, dBFS
  double noise_db = 0.0;   // frame level at noise_percentile, dBFS
  std::vector<float> frame_db;  // RMS level of every frame, dBFS
};

/// Blind SNR estimate from the spread of short-time frame levels. Needs a
/// share of noise-only frames (pauses) and of signal frames at least as
/// large as the two percentiles; it is not meaningful for a steady tone or
/// for continuous speech without pauses.
StatusOr<SnrResult> estimateSnr(const AudioBuffer& input, const SnrOptions& opt = {});

struct SilenceOptions {
  int frame_length = 400;  // @16kHz ≈ 25ms
  int hop_length = 160;    // @16kHz ≈ 10ms
  float top_db = 60.f;     // frames more than top_db below the loudest frame are silent
};

/// Spans of non-silence: frames within `top_db` of the loudest frame are
/// merged into [start, end) time segments (seconds).
StatusOr<std::vector<TimeSegment>> nonsilentSegments(const AudioBuffer& input,
                                                     const SilenceOptions& opt = {});

// --- Onset detection ---

struct OnsetOptions {
  int n_fft = 512;       // analysis window
  int hop_length = 160;  // @16kHz ≈ 10ms
  int n_mels = 40;       // mel bands the flux is measured on
  // A peak must rise this far (dB of mean per-band rise) above the local
  // mean flux. Steady frames sit near 0; a note entering over other notes
  // gives a few dB, an onset out of silence tens of dB. Lower it for dense
  // material (music), raise it to keep only strong attacks.
  float delta = 3.f;
  int pre_max = 3;       // local-maximum window (frames) before a candidate ...
  int post_max = 3;      // ... and after
  int pre_avg = 10;      // adaptive-threshold averaging window before a candidate ...
  int post_avg = 10;     // ... and after
  int wait = 3;          // minimum spacing between two onsets (frames)
};

/// Onset times (seconds): peaks of the per-band level rise in the log-power
/// mel spectrogram under an adaptive local-mean threshold. A transient
/// registers in the first analysis frame that reaches it, and the time
/// reported is that frame's right edge — the true onset lies within the
/// preceding hop for a default window, and at most one window earlier
/// otherwise. Only frames whose total level rises qualify, so a stationary
/// or decaying signal yields none; so does a sound that fades in too slowly
/// for any one frame step to stand out. The window and hop defaults are
/// tuned for 16 kHz — scale them with the sample rate.
StatusOr<std::vector<double>> detectOnsets(const AudioBuffer& input,
                                           const OnsetOptions& opt = {});

struct PitchOptions {
  int frame_length = 640;  // longer window helps low F0
  int hop_length = 160;
  float fmin = 80.f;
  float fmax = 400.f;
  float clarity_threshold = 0.35f;  // ACF peak / energy gate
};

struct PitchResult {
  std::vector<float> f0_hz;    // 0 => unvoiced
  std::vector<float> clarity;  // [0,1]-ish peak strength
  int hop_length = 0;
  int frame_length = 0;
  int sample_rate = 0;
};

/// Frame-wise F0 via normalized autocorrelation (in-tree, no third-party).
StatusOr<PitchResult> pitchF0(const AudioBuffer& input, const PitchOptions& opt = {});

}  // namespace analysis
}  // namespace oa
