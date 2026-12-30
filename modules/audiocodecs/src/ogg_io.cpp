// Ogg Vorbis decode via the vendored stb_vorbis single-file library
// (public domain, 3rdparty/stb/stb_vorbis.c). Implementation unit only:
// stb_vorbis is compiled here and never leaks into public headers
// (AGENTS.md hard rule 3).

#define STB_VORBIS_IMPLEMENTATION
#include "stb/stb_vorbis.c"

#include "codecs_internal.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

// Shared decode loop: pull float frames from an opened stb_vorbis handle.
// `ctx` prefixes error messages ("decodeMemory: " / "read: "). Vorbis has
// no cheap frame pre-count, so frames accumulate in a scratch vector, then
// move into the AudioBuffer via AudioBuffer::adopt (SPRINT-013; no copy).
// Low-2 guard (codecs_internal.hpp: kStbSetupProbeBytes): probe the header
// with the reduced budget on the SAME buffer before the real open. Probe
// outofmem → near-cap hostile stream → caller rejects cleanly. Any other
// probe error → fall through to the real open, which produces the canonical
// error message (invalid streams keep their exact old behavior).
bool stb_probe_setup_budget_memory(const std::uint8_t* data, std::size_t size, char* buf) {
  stb_vorbis_alloc probe_alloc;
  probe_alloc.alloc_buffer = buf;
  probe_alloc.alloc_buffer_length_in_bytes = kStbSetupProbeBytes;
  int probe_err = 0;
  stb_vorbis* probe =
      stb_vorbis_open_memory(data, static_cast<int>(size), &probe_err, &probe_alloc);
  if (probe == nullptr) {
    return probe_err != VORBIS_outofmem;  // other errors: defer to the real open
  }
  stb_vorbis_close(probe);
  return true;
}

bool stb_probe_setup_budget_filename(const char* filename, char* buf) {
  stb_vorbis_alloc probe_alloc;
  probe_alloc.alloc_buffer = buf;
  probe_alloc.alloc_buffer_length_in_bytes = kStbSetupProbeBytes;
  int probe_err = 0;
  stb_vorbis* probe =
      stb_vorbis_open_filename(filename, &probe_err, &probe_alloc);
  if (probe == nullptr) {
    return probe_err != VORBIS_outofmem;
  }
  stb_vorbis_close(probe);
  return true;
}

StatusOr<AudioBuffer> drain_stb_vorbis(stb_vorbis* handle, const char* ctx) {
  const stb_vorbis_info info = stb_vorbis_get_info(handle);
  const int sample_rate = static_cast<int>(info.sample_rate);
  const int channels = static_cast<int>(info.channels);
  if (sample_rate <= 0 || channels <= 0) {
    stb_vorbis_close(handle);
    return Status::error(StatusCode::IoError, std::string(ctx) + "ogg: bad stream format");
  }

  std::vector<float> pcm;
  int frame_channels = 0;
  float** outputs = nullptr;
  long frames = 0;
  while (true) {
    const int n = stb_vorbis_get_frame_float(handle, &frame_channels, &outputs);
    if (n == 0) {
      break;
    }
    if (frame_channels != channels) {
      stb_vorbis_close(handle);
      return Status::error(StatusCode::IoError,
                           std::string(ctx) + "ogg: channel count changed mid-stream");
    }
    // SPRINT-010 (TASK-355): early stop — the scratch vector must not grow
    // past the decode cap. Vorbis has no cheap pre-count (header note), so
    // the accumulation loop is the only place a hostile stream can be cut
    // off before the single AudioBuffer allocation.
    const std::size_t add =
        static_cast<std::size_t>(n) * static_cast<std::size_t>(channels);
    if (pcm.size() + add > kMaxDecodedPcmBytes / sizeof(float)) {
      stb_vorbis_close(handle);
      return Status::error(StatusCode::OutOfMemory,
                           std::string(ctx) + "ogg: " + decoded_pcm_cap_message());
    }
    // Interleave per-channel: stb_vorbis hands out one buffer PER CHANNEL
    // (each n floats long), so a contiguous copy from outputs[0] of
    // n*channels floats over-read the heap on multi-channel streams and
    // emitted planar samples, violating the interleaved AudioBuffer contract
    // (types.hpp; ROADMAP FOLLOWUP-OGG-STEREO, fixed). Mirrors the streaming
    // path's interleave_vorbis (stream.cpp) — for mono this is the same
    // sample sequence as the old contiguous copy, bit-identical.
    for (int i = 0; i < n; ++i) {
      for (int c = 0; c < channels; ++c) {
        pcm.push_back(outputs[c][i]);
      }
    }
    frames += n;
  }
  stb_vorbis_close(handle);

  if (frames == 0) {
    return Status::error(StatusCode::IoError, std::string(ctx) + "ogg: no audio frames");
  }
  if (frames > static_cast<long>(std::numeric_limits<int>::max())) {
    // Same int-frame ceiling as the WAV/MP3 paths (review-2026-12 FB-6).
    return Status::error(StatusCode::IoError, std::string(ctx) + "ogg: stream too large");
  }
  if (!decoded_pcm_within_cap(static_cast<std::uint64_t>(frames), channels)) {
    // SPRINT-010: pre-allocation re-check — the loop guard above already
    // bounds it; this keeps the allocation site self-defending.
    return Status::error(StatusCode::OutOfMemory,
                         std::string(ctx) + "ogg: " + decoded_pcm_cap_message());
  }
  AudioFormat af;
  af.sample_rate = sample_rate;
  af.num_channels = channels;
  // SPRINT-013 (TASK-362): steal the accumulation instead of copying it into a
  // second full-size buffer — peak drops from ~2.5xS to ~1.5xS. Numerically
  // identical (same samples, same order); the pinned OOM/cap tests above are
  // untouched, so the reject contract is unchanged.
  return AudioBuffer::adopt(std::move(pcm), static_cast<int>(frames), af);
}

}  // namespace

StatusOr<AudioBuffer> decode_ogg_bytes(const std::uint8_t* data, std::size_t size) {
  if (size > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return Status::error(StatusCode::InvalidArg, "decodeMemory: ogg: input too large");
  }
  std::unique_ptr<char[]> setup_buf = make_stb_setup_buffer();
  if (!setup_buf) {
    return Status::error(StatusCode::OutOfMemory,
                         "decodeMemory: ogg: cannot allocate stb_vorbis setup buffer");
  }
  stb_vorbis_alloc alloc;
  alloc.alloc_buffer = setup_buf.get();
  alloc.alloc_buffer_length_in_bytes = kStbAllocBufferBytes;
  int err = 0;
  if (!stb_probe_setup_budget_memory(data, size, setup_buf.get())) {
    return stb_nearcap_rejection("decodeMemory: ");
  }
  stb_vorbis* handle = stb_vorbis_open_memory(data, static_cast<int>(size), &err, &alloc);
  if (handle == nullptr) {
    if (err == VORBIS_outofmem) {
      // SPRINT-011: the setup ceiling fired — a crafted header claimed
      // allocations beyond the cap (the OOM artifact path: zero bytes
      // touched, clean rejection).
      return Status::error(StatusCode::OutOfMemory,
                           "decodeMemory: ogg: stb_vorbis allocation exceeds " +
                               std::to_string(kStbAllocBufferBytes) + "-byte cap");
    }
    return Status::error(StatusCode::IoError,
                         "decodeMemory: ogg: invalid vorbis stream (stb_vorbis error " +
                             std::to_string(err) + ")");
  }
  return drain_stb_vorbis(handle, "decodeMemory: ");
}

StatusOr<AudioBuffer> read_ogg_file(const std::string& filename) {
  std::unique_ptr<char[]> setup_buf = make_stb_setup_buffer();
  if (!setup_buf) {
    return Status::error(StatusCode::OutOfMemory,
                         "read: ogg: cannot allocate stb_vorbis setup buffer");
  }
  stb_vorbis_alloc alloc;
  alloc.alloc_buffer = setup_buf.get();
  alloc.alloc_buffer_length_in_bytes = kStbAllocBufferBytes;
  int err = 0;
  if (!stb_probe_setup_budget_filename(filename.c_str(), setup_buf.get())) {
    return stb_nearcap_rejection("read: ");
  }
  stb_vorbis* handle = stb_vorbis_open_filename(filename.c_str(), &err, &alloc);
  if (handle == nullptr) {
    if (err == VORBIS_outofmem) {
      // SPRINT-011: same ceiling as the memory path (see decode_ogg_bytes).
      return Status::error(StatusCode::OutOfMemory,
                           "read: ogg: stb_vorbis allocation exceeds " +
                               std::to_string(kStbAllocBufferBytes) + "-byte cap");
    }
    return Status::error(StatusCode::IoError, "read: cannot open or invalid ogg: " + filename);
  }
  return drain_stb_vorbis(handle, "read: ");
}

}  // namespace audiocodecs
}  // namespace oa
