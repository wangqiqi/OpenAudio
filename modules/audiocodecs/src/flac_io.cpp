// FLAC decode via libFLAC (BSD-3), enabled with WITH_FLAC. Implementation
// unit only: libFLAC headers link privately here and never leak into public
// headers (AGENTS.md hard rule 3). Lossless: decoded float samples use the
// same v / 2^(bps-1) scaling as the WAV PCM paths, so FLAC roundtrips of a
// PCM WAV compare bit-exactly.

#include "codecs_internal.hpp"

#include <FLAC/stream_decoder.h>
#include <FLAC/stream_encoder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace audiocodecs {
namespace {

struct FlacContext {
  // Memory-source fields, consumed only by the read callback (flac_read) on
  // the decode_flac_bytes init_stream path. They live here — not in a separate
  // FlacMemSource — because libFLAC's init_stream has a single client_data
  // slot: keeping two structs meant the write/metadata/error callbacks (which
  // cast client to FlacContext*) and flac_read (which cast it to
  // FlacMemSource*) disagreed on the type, corrupting the source pointer
  // (ROADMAP FOLLOWUP-FLAC-MEM, fixed). The file path (read_flac_file /
  // init_file) never registers flac_read, so these fields stay unused there.
  const std::uint8_t* data = nullptr;
  std::size_t size = 0;
  std::size_t pos = 0;

  int sample_rate = 0;
  int channels = 0;
  bool has_error = false;
  bool cap_exceeded = false;  // SPRINT-010: write callback hit the decode cap
  std::vector<float> pcm;
};

FLAC__StreamDecoderWriteStatus flac_write(const FLAC__StreamDecoder*,
                                          const FLAC__Frame* frame,
                                          const FLAC__int32* const* input, void* client) {
  auto* ctx = static_cast<FlacContext*>(client);
  const int channels = static_cast<int>(frame->header.channels);
  const int bps = static_cast<int>(frame->header.bits_per_sample);
  if (bps <= 0 || bps > 32 || frame->header.blocksize == 0) {
    ctx->has_error = true;
    return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
  }
  const float scale = ldexpf(1.0f, bps - 1);  // 2^(bps-1), same as WAV paths
  // SPRINT-010 (TASK-355): early stop in the write callback. The frames ==
  // actual-decoded-count invariant bounds the FINAL allocation, not the
  // accumulation: a hostile stream can feed the decoder forever, so the
  // callback cuts it off at the cap instead of growing ctx->pcm unboundedly.
  const std::size_t add =
      static_cast<std::size_t>(channels) * static_cast<std::size_t>(frame->header.blocksize);
  if (ctx->pcm.size() + add > kMaxDecodedPcmBytes / sizeof(float)) {
    ctx->cap_exceeded = true;
    return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
  }
  for (int c = 0; c < channels; ++c) {
    for (unsigned i = 0; i < frame->header.blocksize; ++i) {
      ctx->pcm.push_back(static_cast<float>(input[c][i]) / scale);
    }
  }
  return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
}

void flac_metadata(const FLAC__StreamDecoder*, const FLAC__StreamMetadata* meta, void* client) {
  if (meta->type == FLAC__METADATA_TYPE_STREAMINFO) {
    auto* ctx = static_cast<FlacContext*>(client);
    ctx->sample_rate = static_cast<int>(meta->data.stream_info.sample_rate);
    ctx->channels = static_cast<int>(meta->data.stream_info.channels);
  }
}

void flac_error(const FLAC__StreamDecoder*, FLAC__StreamDecoderErrorStatus, void* client) {
  static_cast<FlacContext*>(client)->has_error = true;
}

// Read callback for FLAC__stream_decoder_init_stream (the decoder has no
// init_mem: sequential read over a byte buffer, no seek/tell). The client is
// the unified FlacContext (see its memory-source fields) — the same pointer
// the write/metadata/error callbacks receive.
FLAC__StreamDecoderReadStatus flac_read(const FLAC__StreamDecoder*, FLAC__byte buffer[],
                                        std::size_t* bytes, void* client) {
  auto* ctx = static_cast<FlacContext*>(client);
  if (ctx->pos >= ctx->size) {
    *bytes = 0;
    return FLAC__STREAM_DECODER_READ_STATUS_END_OF_STREAM;
  }
  const std::size_t take = std::min<std::size_t>(*bytes, ctx->size - ctx->pos);
  std::memcpy(buffer, ctx->data + ctx->pos, take);
  ctx->pos += take;
  *bytes = take;
  return FLAC__STREAM_DECODER_READ_STATUS_CONTINUE;
}

// Shared tail: validate and reshape decoded samples into an AudioBuffer.
// Takes ctx by reference (SPRINT-013 TASK-362): the by-value form deep-copied
// the accumulation at every call site — a third full-size transient on top of
// the accumulate + output-buffer copies. The decoder is deleted below before
// ctx.pcm is consumed, so the &ctx the decoder was initialized with is never
// touched after the move.
StatusOr<AudioBuffer> finish_flac(FlacContext& ctx, FLAC__StreamDecoder* decoder,
                                  const char* ctx_prefix) {
  FLAC__stream_decoder_delete(decoder);
  if (ctx.cap_exceeded) {
    // SPRINT-010: the callback's early stop outranks the generic corrupt
    // report — name the cap on the OutOfMemory channel.
    return Status::error(StatusCode::OutOfMemory,
                         std::string(ctx_prefix) + "flac: " + decoded_pcm_cap_message());
  }
  if (ctx.sample_rate <= 0 || ctx.channels <= 0) {
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + "flac: missing StreamInfo");
  }
  if (ctx.has_error) {
    return Status::error(StatusCode::IoError,
                         std::string(ctx_prefix) + "flac: corrupt stream");
  }
  const long frames = static_cast<long>(ctx.pcm.size() / static_cast<std::size_t>(ctx.channels));
  if (frames == 0) {
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + "flac: no audio frames");
  }
  if (frames > static_cast<long>(std::numeric_limits<int>::max())) {
    // Same int-frame ceiling as the WAV/MP3/OGG paths (review-2026-12 FB-6).
    return Status::error(StatusCode::IoError, std::string(ctx_prefix) + "flac: stream too large");
  }
  if (!decoded_pcm_within_cap(static_cast<std::uint64_t>(frames), ctx.channels)) {
    // SPRINT-010: pre-allocation re-check (the callback guard already
    // bounds it; this keeps the allocation site self-defending).
    return Status::error(StatusCode::OutOfMemory,
                         std::string(ctx_prefix) + "flac: " + decoded_pcm_cap_message());
  }
  AudioFormat af;
  af.sample_rate = ctx.sample_rate;
  af.num_channels = ctx.channels;
  // SPRINT-013 (TASK-362): steal ctx.pcm instead of copying into a second
  // buffer. Numerically identical (same samples, same order); the cap checks
  // above are untouched, so the reject contract is unchanged.
  return AudioBuffer::adopt(std::move(ctx.pcm), static_cast<int>(frames), af);
}

}  // namespace

StatusOr<AudioBuffer> decode_flac_bytes(const std::uint8_t* data, std::size_t size) {
  FLAC__StreamDecoder* decoder = FLAC__stream_decoder_new();
  if (decoder == nullptr) {
    return Status::error(StatusCode::OutOfMemory, "decodeMemory: flac: decoder alloc failed");
  }
  FlacContext ctx;
  ctx.data = data;
  ctx.size = size;
  ctx.pos = 0;
  const FLAC__StreamDecoderInitStatus st =
      FLAC__stream_decoder_init_stream(decoder, flac_read, nullptr, nullptr, nullptr, nullptr,
                                       flac_write, flac_metadata, flac_error, &ctx);
  if (st != FLAC__STREAM_DECODER_INIT_STATUS_OK) {
    FLAC__stream_decoder_delete(decoder);
    return Status::error(StatusCode::IoError,
                         "decodeMemory: flac: init failed (status " + std::to_string(st) + ")");
  }
  if (!FLAC__stream_decoder_process_until_end_of_stream(decoder)) {
    ctx.has_error = true;
  }
  return finish_flac(ctx, decoder, "decodeMemory: ");
}

StatusOr<AudioBuffer> read_flac_file(const std::string& filename) {
  FLAC__StreamDecoder* decoder = FLAC__stream_decoder_new();
  if (decoder == nullptr) {
    return Status::error(StatusCode::OutOfMemory, "read: flac: decoder alloc failed");
  }
  FlacContext ctx;
  const FLAC__StreamDecoderInitStatus st =
      FLAC__stream_decoder_init_file(decoder, filename.c_str(), flac_write, flac_metadata,
                                     flac_error, &ctx);
  if (st != FLAC__STREAM_DECODER_INIT_STATUS_OK) {
    FLAC__stream_decoder_delete(decoder);
    return Status::error(StatusCode::IoError, "read: cannot open or invalid flac: " + filename);
  }
  if (!FLAC__stream_decoder_process_until_end_of_stream(decoder)) {
    ctx.has_error = true;
  }
  return finish_flac(ctx, decoder, "read: ");
}

// Encode: float → int32 with the same 2^(bps-1) scaling the decoder uses,
// so a 16-bit PCM WAV → FLAC → read roundtrip is bit-exact (the symmetric
// scale, unlike the WAV writer's asymmetric x32767, keeps k/2^(bps-1)
// recoverable exactly).
Status write_flac_file(const std::string& path, const AudioBuffer& buffer, int bits) {
  if (buffer.empty()) {
    return Status::error(StatusCode::InvalidArg, "write: empty buffer");
  }
  if (bits != 16 && bits != 24) {
    return Status::error(StatusCode::InvalidArg, "write: flac: bits must be 16 or 24");
  }
  FLAC__StreamEncoder* encoder = FLAC__stream_encoder_new();
  if (encoder == nullptr) {
    return Status::error(StatusCode::OutOfMemory, "write: flac: encoder alloc failed");
  }
  FLAC__stream_encoder_set_channels(encoder, static_cast<unsigned>(buffer.num_channels()));
  FLAC__stream_encoder_set_sample_rate(encoder,
                                       static_cast<unsigned>(buffer.sample_rate()));
  FLAC__stream_encoder_set_bits_per_sample(encoder, static_cast<unsigned>(bits));
  if (FLAC__stream_encoder_init_file(encoder, path.c_str(), nullptr, nullptr) !=
      FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
    FLAC__stream_encoder_delete(encoder);
    return Status::error(StatusCode::IoError, "write: flac: init failed (bad path?)");
  }

  const float scale = ldexpf(1.0f, bits - 1);
  const float max_v = scale - 1.0f;
  std::vector<FLAC__int32> pcm(buffer.num_samples());
  for (std::size_t i = 0; i < buffer.num_samples(); ++i) {
    float v = std::max(-1.0f, std::min(1.0f, buffer.data()[i]));
    float s = std::lrintf(v * scale);
    if (s > max_v) {
      s = max_v;
    }
    if (s < -scale) {
      s = -scale;
    }
    pcm[i] = static_cast<FLAC__int32>(s);
  }

  bool ok = FLAC__stream_encoder_process_interleaved(
      encoder, pcm.data(), static_cast<unsigned>(buffer.num_frames()));
  ok = FLAC__stream_encoder_finish(encoder) && ok;
  FLAC__stream_encoder_delete(encoder);
  if (!ok) {
    return Status::error(StatusCode::IoError, "write: flac: encode failed");
  }
  return Status::OK();
}

}  // namespace audiocodecs
}  // namespace oa
