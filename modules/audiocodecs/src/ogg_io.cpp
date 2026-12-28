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
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

// SPRINT-011 (TASK-357): hard ceiling for every stb_vorbis-internal
// allocation (setup + decode temp), served from one fixed buffer via the
// public stb_vorbis_alloc API. A crafted comment header can claim ~2 GB
// string lengths; stb's malloc path overcommits and its EOF-blind fill
// loop then touches every page — the CI OOM artifact oom-fe97affa drove
// 2.05 GB peak RSS from 2497 bytes. With a fixed buffer the overflow
// returns NULL before any touch, and every stb setup allocation site
// checks NULL -> VORBIS_outofmem -> clean rejection. 64 MB = 4.6x the
// legitimate worst case (setup < 5 MB + residue decode temp <= 8.4 MB,
// structurally bounded by part_size <= max_vector); a too-small buffer
// would hit stb's unchecked make_block_array NULLs on exotic-but-legal
// streams (crash), so the margin errs generous. Re-review trigger: any
// stb_vorbis.c version change (ROADMAP ledger).
constexpr int kStbAllocBufferBytes = 64 * 1024 * 1024;  // 67108864

// The buffer must outlive the stb handle (stb points into it for the whole
// decode); both are locals of the same open+drain scope, and drain closes
// the handle before returning. nullptr on bad_alloc (caller maps to
// OutOfMemory) — an exception must not cross the StatusOr boundary.
std::unique_ptr<char[]> make_stb_setup_buffer() {
  try {
    return std::unique_ptr<char[]>(new char[kStbAllocBufferBytes]);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

// Shared decode loop: pull float frames from an opened stb_vorbis handle.
// `ctx` prefixes error messages ("decodeMemory: " / "read: "). Vorbis has
// no cheap frame pre-count, so frames accumulate in a scratch vector before
// the single AudioBuffer copy.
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
    pcm.insert(pcm.end(), outputs[0], outputs[0] + add);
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
  AudioBuffer buf(static_cast<int>(frames), af);
  std::copy(pcm.begin(), pcm.end(), buf.data());
  return buf;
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
