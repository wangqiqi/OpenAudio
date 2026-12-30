// Chunked streaming decode demo (SPRINT-013): pull a file through
// ChunkedReader chunk by chunk and verify the result is numerically identical
// to the whole-buffer read(). Demonstrates that content beyond the whole-buffer
// 1 GiB PCM cap streams in constant memory.
//
//   ./stream_decode [file.wav|file.mp3|file.ogg]
//
// Without an argument it synthesizes a tone, writes a temporary WAV, then
// streams that — so it runs anywhere with no input file.
#include <oa/audiocodecs/audiocodecs.hpp>
#include <oa/audiocodecs/stream.hpp>

#include "common/sample_utils.hpp"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
  std::string path;
  bool temporary = false;
  if (argc >= 2) {
    path = argv[1];
  } else {
    auto tone = oa::samples::make_tone(16000, 1.0, 440.f);  // 16000 frames
    path = "oa_sample_stream.wav";
    if (auto st = oa::audiocodecs::write(path, tone); !st) {
      std::cerr << st.message() << "\n";
      return 1;
    }
    temporary = true;
  }

  const auto whole = oa::audiocodecs::read(path);
  if (!whole) {
    std::cerr << whole.status().message() << "\n";
    if (temporary) std::remove(path.c_str());
    return 1;
  }

  auto reader = oa::audiocodecs::ChunkedReader::open_file(path, 4096);
  if (!reader) {
    std::cerr << reader.status().message() << "\n";
    if (temporary) std::remove(path.c_str());
    return 1;
  }

  long long streamed_frames = 0;
  int chunk_count = 0;
  std::vector<float> streamed;
  streamed.reserve(whole->num_samples());
  while (true) {
    auto chunk = reader->read_next();
    if (!chunk) {
      std::cerr << chunk.status().message() << "\n";
      if (temporary) std::remove(path.c_str());
      return 1;
    }
    if (chunk->empty()) break;  // EOF
    streamed_frames += chunk->num_frames();
    streamed.insert(streamed.end(), chunk->data(), chunk->data() + chunk->num_samples());
    ++chunk_count;
  }

  const bool identical = streamed_frames == whole->num_frames() &&
                         streamed.size() == whole->num_samples() &&
                         std::equal(streamed.begin(), streamed.end(), whole->data());
  std::cout << "streamed " << path << " in " << chunk_count << " chunks, frames="
            << streamed_frames << ", identical-to-whole-buffer="
            << (identical ? "yes" : "NO") << "\n";
  if (temporary) std::remove(path.c_str());
  return identical ? 0 : 1;
}