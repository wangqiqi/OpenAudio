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
