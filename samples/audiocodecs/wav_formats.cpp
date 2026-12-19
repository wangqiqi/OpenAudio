// Multi-format decode demo: point it at any supported audio file and it
// prints a PCM summary through the two-level dispatching reader (extension
// first, magic-byte sniffing fallback). WAV / MP3 / OGG Vorbis decode in
// the default build; FLAC and Opus when built with WITH_FLAC / WITH_OPUS.
#include <oa/audiocodecs/audiocodecs.hpp>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: " << argv[0] << " <audio file (wav/mp3/ogg[/flac/opus])>\n";
    return 2;
  }
  auto buf = oa::audiocodecs::read(argv[1]);
  if (!buf.ok()) {
    std::cerr << "read: " << buf.status().message() << "\n";
    return 1;
  }

  double peak = 0.0;
  double sum_sq = 0.0;
  for (std::size_t i = 0; i < buf->num_samples(); ++i) {
    const double v = static_cast<double>(buf->data()[i]);
    peak = std::max(peak, std::fabs(v));
    sum_sq += v * v;
  }
  const double rms =
      buf->num_samples() > 0 ? std::sqrt(sum_sq / static_cast<double>(buf->num_samples())) : 0.0;
  const double duration = static_cast<double>(buf->num_frames()) /
                          static_cast<double>(buf->sample_rate());

  std::cout << argv[1] << ": " << buf->sample_rate() << " Hz, " << buf->num_channels()
            << " ch, " << buf->num_frames() << " frames (" << duration << " s), peak=" << peak
            << ", rms=" << rms << "\n";
  return 0;
}
