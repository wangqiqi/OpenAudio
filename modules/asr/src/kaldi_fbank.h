#pragma once

// Module-private kaldi fbank front end shared by the offline (sherpa.cpp) and
// streaming (sherpa_stream.cpp) sherpa paths. Reference semantics:
// kaldi-native-fbank v1.23 (see sherpa.hpp for the exact parameter notes).
// Not installed — the public oa/asr surface stays front-end agnostic.

#include <oa/core/core.hpp>
#include <oa/dnn/dnn.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

namespace oa {
namespace asr {
namespace kaldi_fbank {

constexpr int kSampleRate = 16000;
constexpr int kFeatDim = 80;
constexpr int kFrameShift = 160;    // 10 ms
constexpr int kFrameLength = 400;   // 25 ms
constexpr int kFftLength = 512;     // round_to_power_of_two(400)
constexpr int kNumBins = kFftLength / 2 + 1;  // 257 power bins
constexpr int kMelLowFreq = 20;     // knf/sherpa defaults
constexpr int kMelHighFreq = 7600;  // high_freq = -400 -> nyquist - 400
constexpr float kPreemphCoeff = 0.97f;

// ─────────────────────────────────────────────────────────────────────────────
// Radix-2 in-place FFT (n a power of two; the fbank only ever calls it with
// kFftLength). Split re/im arrays, decimation-in-time.
// ─────────────────────────────────────────────────────────────────────────────

inline void fftInPlace(std::vector<float>& re, std::vector<float>& im, int n) {
  // Bit-reversal permutation.
  for (int i = 1, j = 0; i < n; ++i) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) {
      j ^= bit;
    }
    j ^= bit;
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }
  for (int len = 2; len <= n; len <<= 1) {
    const double ang = -2.0 * 3.14159265358979323846 / len;
    const double wr = std::cos(ang);
    const double wi = std::sin(ang);
    for (int i = 0; i < n; i += len) {
      double cr = 1.0;
      double ci = 0.0;
      for (int k = 0; k < len / 2; ++k) {
        const float ur = re[i + k];
        const float ui = im[i + k];
        const float vr = static_cast<float>(re[i + k + len / 2] * cr - im[i + k + len / 2] * ci);
        const float vi = static_cast<float>(re[i + k + len / 2] * ci + im[i + k + len / 2] * cr);
        re[i + k] = ur + vr;
        im[i + k] = ui + vi;
        re[i + k + len / 2] = ur - vr;
        im[i + k + len / 2] = ui - vi;
        const double nr = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = nr;
      }
    }
  }
}

// HTK mel scale (knf MelScale / InverseMelScale).
inline float hzToMel(float f) {
  return 1127.0f * std::log(1.0f + f / 700.0f);
}

inline float melToHz(float m) {
  return 700.0f * (std::exp(m / 1127.0f) - 1.0f);
}

/// Sparse kaldi mel filterbank, [num_bins][kNumBins-power-bin grid). knf
/// builds it over the first PaddedWindowSize()/2 = 256 FFT bins at
/// sample_freq/512 Hz spacing, with strictly-interior triangles
/// (mel > left && mel < right) spaced by (mel_high - mel_low)/(bins + 1).
struct KaldiMelFilterbank {
  std::vector<int> offset;
  std::vector<std::vector<float>> weights;
};

inline KaldiMelFilterbank make_kaldi_mel_filterbank() {
  const float bin_width = static_cast<float>(kSampleRate) / kFftLength;
  const int num_fft_bins = kFftLength / 2;  // 256: the nyquist bin never joins
  const float mel_low = hzToMel(static_cast<float>(kMelLowFreq));
  const float mel_high = hzToMel(static_cast<float>(kMelHighFreq));
  const float mel_delta = (mel_high - mel_low) / (kFeatDim + 1);

  KaldiMelFilterbank fb;
  fb.offset.resize(kFeatDim, 0);
  fb.weights.resize(kFeatDim);
  for (int b = 0; b < kFeatDim; ++b) {
    const float left = mel_low + b * mel_delta;
    const float center = mel_low + (b + 1) * mel_delta;
    const float right = mel_low + (b + 2) * mel_delta;
    int first = -1;
    int last = -1;
    std::vector<float> row(static_cast<std::size_t>(num_fft_bins), 0.0f);
    for (int i = 0; i < num_fft_bins; ++i) {
      const float mel = hzToMel(bin_width * i);
      if (mel > left && mel < right) {
        row[static_cast<std::size_t>(i)] =
            (mel <= center) ? (mel - left) / (center - left)
                            : (right - mel) / (right - center);
        if (first == -1) first = i;
        last = i;
      }
    }
    if (first == -1) {
      // knf tolerates an empty triangle with an all-zero filter (only bin 0
      // is silent about it); keep the same behaviour.
      fb.offset[static_cast<std::size_t>(b)] = 0;
      fb.weights[static_cast<std::size_t>(b)] = {};
      continue;
    }
    fb.offset[static_cast<std::size_t>(b)] = first;
    fb.weights[static_cast<std::size_t>(b)].assign(
        row.begin() + first, row.begin() + last + 1);
  }
  return fb;
}

/// Povey window: (0.5 - 0.5*cos(2*pi*i/(N-1)))^0.85 — Hann-like with zeros at
/// the edges; knf keeps the N-1 denominator for povey (only "hann" gets the
/// periodic N denominator).
inline std::vector<float> make_povey_window() {
  std::vector<float> povey(static_cast<std::size_t>(kFrameLength));
  for (int i = 0; i < kFrameLength; ++i) {
    const double t = 3.14159265358979323846 * 2.0 * i / (kFrameLength - 1);
    povey[static_cast<std::size_t>(i)] =
        static_cast<float>(std::pow(0.5 - 0.5 * std::cos(t), 0.85));
  }
  return povey;
}

/// Window/mel bundle built once per recognizer (fbank_frame is the hot loop).
struct KaldiFbank {
  std::vector<float> povey = make_povey_window();
  KaldiMelFilterbank mel = make_kaldi_mel_filterbank();
};

/// One frame of kFrameLength samples → kFeatDim log-fbank values (knf
/// ProcessWindow order: DC removal, pre-emphasis, povey window; then rfft +
/// power + mel + log).
inline void fbank_frame(const float* frame, const KaldiFbank& fbank,
                        std::vector<float>& out_80) {
  const auto& povey = fbank.povey;
  const auto& mel = fbank.mel;
  // RemoveDcOffset.
  float mean = 0.0f;
  for (int i = 0; i < kFrameLength; ++i) mean += frame[i];
  mean /= kFrameLength;
  std::vector<float> w(frame, frame + kFrameLength);
  for (auto& v : w) v -= mean;

  // Preemphasize (knf variant: sample 0 is scaled too: d[0] -= c*d[0]).
  for (int i = kFrameLength - 1; i > 0; --i) {
    w[static_cast<std::size_t>(i)] -= kPreemphCoeff * w[static_cast<std::size_t>(i - 1)];
  }
  w[0] -= kPreemphCoeff * w[0];

  for (int i = 0; i < kFrameLength; ++i) {
    w[static_cast<std::size_t>(i)] *= povey[static_cast<std::size_t>(i)];
  }

  // Zero-pad to kFftLength, rfft, kaldi power spectrum (bin 0 and the
  // nyquist bin are real: power = re^2; interior bins re^2 + im^2).
  std::vector<float> re(static_cast<std::size_t>(kFftLength), 0.0f);
  std::vector<float> im(static_cast<std::size_t>(kFftLength), 0.0f);
  std::copy(w.begin(), w.end(), re.begin());
  fftInPlace(re, im, kFftLength);
  std::vector<float> power(static_cast<std::size_t>(kNumBins));
  power[0] = re[0] * re[0];
  power[static_cast<std::size_t>(kNumBins - 1)] =
      re[static_cast<std::size_t>(kFftLength / 2)] *
      re[static_cast<std::size_t>(kFftLength / 2)];
  for (int i = 1; i < kFftLength / 2; ++i) {
    power[static_cast<std::size_t>(i)] =
        re[static_cast<std::size_t>(i)] * re[static_cast<std::size_t>(i)] +
        im[static_cast<std::size_t>(i)] * im[static_cast<std::size_t>(i)];
  }

  // Mel filterbank + log (kaldi hard floor at FLT_EPSILON).
  for (int b = 0; b < kFeatDim; ++b) {
    float energy = 0.0f;
    const auto& weights = mel.weights[static_cast<std::size_t>(b)];
    const int off = mel.offset[static_cast<std::size_t>(b)];
    for (std::size_t k = 0; k < weights.size(); ++k) {
      energy += weights[k] * power[static_cast<std::size_t>(off) + k];
    }
    out_80[static_cast<std::size_t>(b)] =
        std::log(std::max(energy, std::numeric_limits<float>::epsilon()));
  }
}

/// Incremental knf frame extraction with snip_edges=false semantics: frame t
/// is centered on shift*t + shift/2 (start = 160t - 120), samples outside the
/// accepted range are reflected (-s-1 / 2*n-1-s, repeatedly until inside).
/// accept() emits frames that fit entirely inside the received samples;
/// flush() emits the remaining frames (tail reflection over the full
/// buffer), after which no more samples may be accepted.
///
/// Memory (S-9): `buffer_` retains every accepted sample for the lifetime of
/// the utterance — it is not drained as frames are emitted, because snip_edges
/// reflection reads both ends of the accepted range (frame 0 reflects over the
/// head, the flush tail reflects over the end), so a consumed prefix can still
/// be referenced by a later reflected index. At 16 kHz mono that is ~64 KB/s,
/// so a very long single utterance grows linearly (~230 MB/hour). Callers that
/// run for a long time should reset per utterance (StreamingRecognizer::reset /
/// clear()), which releases the buffer; this front end targets utterance-scale
/// clips, not unbounded live streams.
class StreamingFbank {
 public:
  explicit StreamingFbank(const KaldiFbank& fbank) : fbank_(fbank) {}

  /// Append samples and emit every frame that became fully available.
  void accept(const float* samples, std::size_t n) {
    buffer_.insert(buffer_.end(), samples, samples + n);
    total_in_ += static_cast<std::int64_t>(n);
    drain(false);
  }

  /// End of samples: emit the remaining frames (tail reflection).
  void flush() {
    flushed_ = true;
    drain(true);
  }

  /// Clear everything for a fresh utterance (same front-end settings).
  void clear() {
    buffer_.clear();
    total_in_ = 0;
    frames_emitted_ = 0;
    flushed_ = false;
    frames_.clear();
  }

  bool frameReady() const { return !frames_.empty(); }

  /// Pop the oldest emitted frame into out_80 (kFeatDim values).
  void popFrame(std::vector<float>& out_80) {
    out_80.swap(frames_.front());
    frames_.pop_front();
  }

  std::int64_t framesEmitted() const { return frames_emitted_; }

 private:
  /// knf NumFrames: rounding n/shift to the nearest integer; with
  /// flush=false only frames that end inside the buffer count.
  std::int64_t totalFrames(bool flush) const {
    const std::int64_t num =
        (total_in_ + kFrameShift / 2) / kFrameShift;
    if (flush) {
      return num;
    }
    std::int64_t frames = num;
    while (frames > 0 &&
           firstSampleOfFrame(frames - 1) + kFrameLength > total_in_) {
      --frames;
    }
    return frames;
  }

  /// knf FirstSampleOfFrame for snip_edges=false (may be negative).
  static std::int64_t firstSampleOfFrame(std::int64_t frame) {
    return kFrameShift * frame + kFrameShift / 2 - kFrameLength / 2;
  }

  void drain(bool flush) {
    const std::int64_t want = totalFrames(flush);
    while (frames_emitted_ < want) {
      const std::int64_t start = firstSampleOfFrame(frames_emitted_);
      frame_buf_.resize(static_cast<std::size_t>(kFrameLength));
      for (int i = 0; i < kFrameLength; ++i) {
        std::int64_t s = start + i;
        while (s < 0 || s >= total_in_) {
          s = (s < 0) ? -s - 1 : 2 * total_in_ - 1 - s;
        }
        frame_buf_[static_cast<std::size_t>(i)] = buffer_[static_cast<std::size_t>(s)];
      }
      frames_.emplace_back(kFeatDim);
      fbank_frame(frame_buf_.data(), fbank_, frames_.back());
      ++frames_emitted_;
    }
  }

  const KaldiFbank& fbank_;
  std::vector<float> buffer_;   // accepted samples, retained for the utterance (see Memory note above — reflection reads both ends, so no prefix drain)
  std::int64_t total_in_ = 0;
  std::int64_t frames_emitted_ = 0;
  bool flushed_ = false;
  std::vector<float> frame_buf_;
  std::deque<std::vector<float>> frames_;
};

}  // namespace kaldi_fbank
}  // namespace asr
}  // namespace oa
