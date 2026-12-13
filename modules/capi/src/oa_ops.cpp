#include <oa/capi/oa_ops.h>

#include "capi_internal.hpp"

#include <oa/core/ops.hpp>

#include <new>

namespace {

oa_audio* wrap(oa::StatusOr<oa::AudioBuffer> result) {
  if (!result.ok()) {
    return nullptr;
  }
  try {
    auto* out = new oa_audio;
    out->buffer = std::move(*result);
    return out;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

}  // namespace

extern "C" {

oa_audio* oa_ops_add(const oa_audio* a, const oa_audio* b) {
  if (!a || !b) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::add(a->buffer, b->buffer));
  });
}

oa_audio* oa_ops_mix_weighted(const oa_audio* a, float weight_a, const oa_audio* b, float weight_b) {
  if (!a || !b) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::mix_weighted(a->buffer, weight_a, b->buffer, weight_b));
  });
}

oa_audio* oa_ops_concat(const oa_audio* a, const oa_audio* b) {
  if (!a || !b) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::concat(a->buffer, b->buffer));
  });
}

oa_audio* oa_ops_reverse(const oa_audio* a) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::reverse(a->buffer));
  });
}

oa_audio* oa_ops_pad(const oa_audio* a, int head_frames, int tail_frames) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::pad(a->buffer, head_frames, tail_frames));
  });
}

oa_audio* oa_ops_clip(const oa_audio* a, float lo, float hi) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::clip(a->buffer, lo, hi));
  });
}

oa_audio* oa_ops_normalize_peak(const oa_audio* a, float target) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::normalize_peak(a->buffer, target));
  });
}

oa_audio* oa_ops_normalize_rms(const oa_audio* a, float target_rms) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::normalize_rms(a->buffer, target_rms));
  });
}

oa_audio* oa_ops_quantize(const oa_audio* a, int bits) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::quantize(a->buffer, bits));
  });
}

oa_audio* oa_ops_convert_channels(const oa_audio* a, int target_channels) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::convert_channels(a->buffer, target_channels));
  });
}

oa_audio* oa_ops_swap_stereo(const oa_audio* a) {
  if (!a) {
    return nullptr;
  }
  OA_CAPI_TRY_HANDLE({
    return wrap(oa::swap_stereo(a->buffer));
  });
}

}  // extern "C"
