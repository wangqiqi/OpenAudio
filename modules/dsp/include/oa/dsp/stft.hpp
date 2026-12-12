#pragma once

#include <oa/core/core.hpp>
#include <oa/dsp/window.hpp>

#include <cstdint>
#include <vector>

namespace oa {
namespace dsp {

struct StftOptions {
  int n_fft = 512;
  int hop_length = 160;
  int win_length = 0;  // 0 => n_fft
  WindowType window = WindowType::Hann;
  bool center = true;
};

/// Magnitude STFT for mono (or mixes down to mono). Output bins = n_fft/2+1.
StatusOr<Spectrogram> stft(const AudioBuffer& input, const StftOptions& opt = {});

/// Complex-valued STFT: keeps phase so the transform is invertible via
/// istft(). Same framing/mono-mixdown conventions as stft().
struct ComplexSpectrogram {
  std::vector<float> re;  // [n_frames, n_bins] row-major
  std::vector<float> im;  // [n_frames, n_bins] row-major
  int n_frames = 0;
  int n_bins = 0;
  AudioFormat source_format{};
  int hop_length = 0;
  int n_fft = 0;
  int win_length = 0;  // 0 => n_fft
  WindowType window = WindowType::Hann;
  bool center = true;

  float& re_at(int frame, int bin) { return re[static_cast<std::size_t>(frame) * n_bins + bin]; }
  float re_at(int frame, int bin) const {
    return re[static_cast<std::size_t>(frame) * n_bins + bin];
  }
  float& im_at(int frame, int bin) { return im[static_cast<std::size_t>(frame) * n_bins + bin]; }
  float im_at(int frame, int bin) const {
    return im[static_cast<std::size_t>(frame) * n_bins + bin];
  }
};

StatusOr<ComplexSpectrogram> stft_complex(const AudioBuffer& input, const StftOptions& opt = {});

/// Overlap-add inverse of stft_complex(): synthesizes a mono signal of
/// (n_frames-1)*hop + win_length samples (center padding trimmed when
/// center=true). Serial by design — adjacent frames share OLA taps.
StatusOr<AudioBuffer> istft(const ComplexSpectrogram& spec);

// --- Per-channel transforms (no downmix) ---

/// stft() without the mono mixdown: one magnitude spectrogram per input
/// channel, index = channel. A mono input yields a single spectrogram equal
/// to stft().
StatusOr<std::vector<Spectrogram>> stft_channels(const AudioBuffer& input,
                                                 const StftOptions& opt = {});

/// stft_complex() without the mono mixdown; invert with istft_channels().
StatusOr<std::vector<ComplexSpectrogram>> stft_complex_channels(const AudioBuffer& input,
                                                                const StftOptions& opt = {});

/// Overlap-add inverse of stft_complex_channels(): one output channel per
/// spectrogram, in order. All channels must share one framing.
StatusOr<AudioBuffer> istft_channels(const std::vector<ComplexSpectrogram>& channels);

// --- Spectral reconstruction ---

struct GriffinLimOptions {
  int iterations = 32;    // stft/istft projection rounds after the initial estimate
  unsigned seed = 0;      // 0 => start from zero phase; otherwise random phases (reproducible)
};

/// Griffin-Lim: estimates a signal whose magnitude STFT matches `mag`
/// (a magnitude spectrogram as produced by stft(), n_bins == n_fft/2+1) by
/// alternating istft with re-imposing the magnitudes. The framing comes
/// from `opt` and must agree with the n_fft / hop_length stored in `mag`.
/// Deterministic for a given seed. The result is the istft() length for
/// that framing; the phase is recovered, not the alignment, so a copy
/// shifted in time or sign is an equally good answer. Quality improves with
/// more iterations and with overlap (hop <= n_fft/2; n_fft/4 recommended).
StatusOr<AudioBuffer> griffin_lim(const Spectrogram& mag, const StftOptions& opt = {},
                                  const GriffinLimOptions& gl = {});

/// Incremental istft for center=false framings: push complex frames one at
/// a time, receive samples that no future frame can touch. flush() emits
/// the tail with incomplete window normalization (edge fade).
class IstftStream {
 public:
  /// Default-constructed streams are inert; obtain a working instance via
  /// create() (StatusOr needs the public default constructor).
  IstftStream() = default;

  /// n_fft must be a power of two; hop < win_length is required for full
  /// window normalization (not enforced).
  static StatusOr<IstftStream> create(int n_fft, int hop_length, int win_length,
                                      WindowType window, int sample_rate);

  /// Push one complex frame (n_bins() re/im values); completed samples are
  /// appended to *out. Invalid after flush().
  Status push(const float* re_bins, const float* im_bins, std::vector<float>* out);

  /// Signal end of frames: emits the remaining samples. Idempotent (a
  /// second flush appends nothing).
  Status flush(std::vector<float>* out);

  int n_bins() const { return n_bins_; }
  std::int64_t frames_pushed() const { return frames_pushed_; }
  std::int64_t samples_emitted() const { return head_; }

 private:
  Status emit_ready(std::vector<float>* out, bool flushing);

  int n_fft_ = 0;
  int hop_ = 0;
  int win_ = 0;
  int n_bins_ = 0;
  bool flushed_ = false;
  std::int64_t frames_pushed_ = 0;
  std::int64_t head_ = 0;      // absolute index of the first un-emitted sample
  std::vector<float> window_;
  std::vector<double> acc_;
  std::vector<double> norm_;
  std::vector<double> xre_, xim_, seg_;
};

/// Incremental STFT: push arbitrary-size mono chunks and receive frames as
/// soon as their window is fully available; flush() applies the same tail
/// padding as batch stft(), so emitted frames match the batch output exactly.
/// Not thread-safe (like the rest of the library); use one instance per
/// stream and pre-build a MelFilterbank to mel-transform frames in flight.
class StftStream {
 public:
  /// Default-constructed streams are inert; obtain a working instance via
  /// create() (StatusOr needs the public default constructor).
  StftStream() = default;

  /// Validates opt (same rules as stft()).
  static StatusOr<StftStream> create(const StftOptions& opt = {});

  /// Append n mono samples; frames completed by these samples are appended
  /// to *out (row-major [new_frames][n_bins]). Invalid after flush().
  Status push(const float* samples, int n, Spectrogram* out);

  /// Signal end of input: emits the frames the batch path would produce via
  /// tail zero-padding (0 frames if the input is shorter than the window).
  Status flush(Spectrogram* out);

  int n_bins() const { return n_bins_; }
  std::int64_t frames_emitted() const { return frames_emitted_; }

 private:
  Status emit(bool flushing, Spectrogram* out);

  StftOptions opt_;
  int win_length_ = 0;
  int n_bins_ = 0;
  bool use_dft_ = false;
  bool flushed_ = false;
  std::vector<float> window_;
  std::vector<float> frame_buf_;  // zero-padded frame per opt_.n_fft
  std::vector<float> buffer_;     // pending samples [buffer_begin_, pushed_)
  std::int64_t buffer_begin_ = 0;
  std::int64_t pushed_ = 0;
  std::int64_t next_start_ = 0;   // absolute start of the next frame
  std::int64_t last_start_ = 0;   // computed at flush()
  std::int64_t frames_emitted_ = 0;
};

}  // namespace dsp
}  // namespace oa
