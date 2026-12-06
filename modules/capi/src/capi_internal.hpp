#pragma once

#include <oa/capi/oa_status.h>
#include <oa/core/status.hpp>
#include <oa/core/types.hpp>

#include <cstring>
#include <new>

struct oa_audio {
  oa::AudioBuffer buffer;
};

namespace oa {
namespace capi {

inline oa_status make_ok() {
  oa_status st{};
  st.code = OA_OK;
  st.message[0] = '\0';
  return st;
}

inline oa_status from_status(const Status& s) {
  oa_status st{};
  if (s.ok()) {
    return make_ok();
  }
  switch (s.code()) {
    case StatusCode::InvalidArg:
      st.code = OA_ERR_INVALID_ARG;
      break;
    case StatusCode::IoError:
      st.code = OA_ERR_IO;
      break;
    case StatusCode::NotImplemented:
      st.code = OA_ERR_NOT_IMPLEMENTED;
      break;
    case StatusCode::BackendError:
      st.code = OA_ERR_BACKEND;
      break;
    case StatusCode::OutOfMemory:
      st.code = OA_ERR_OUT_OF_MEMORY;
      break;
    default:
      st.code = OA_ERR_UNKNOWN;
      break;
  }
  std::strncpy(st.message, s.message().c_str(), sizeof(st.message) - 1);
  st.message[sizeof(st.message) - 1] = '\0';
  return st;
}

inline oa_status invalid_arg(const char* msg) {
  oa_status st{};
  st.code = OA_ERR_INVALID_ARG;
  if (msg) {
    std::strncpy(st.message, msg, sizeof(st.message) - 1);
  }
  return st;
}

}  // namespace capi
}  // namespace oa
