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

inline oa_status unknown_error(const char* msg) {
  oa_status st{};
  st.code = OA_ERR_UNKNOWN;
  if (msg) {
    std::strncpy(st.message, msg, sizeof(st.message) - 1);
  }
  return st;
}

}  // namespace capi
}  // namespace oa

// No C++ exception may cross an extern "C" boundary: unwinding into the
// C caller (or a bindings runtime) runs std::terminate and kills the
// host process. Every entry point that calls library code or allocates
// wraps that part of its body in OA_CAPI_TRY_STAT (oa_status return) or
// OA_CAPI_TRY_HANDLE (pointer return, failure = nullptr); the pure
// argument-check prologue stays outside — it cannot throw. Void
// *_default/*_free entry points only assign PODs / delete non-throwing
// types and stay unwrapped. (docs/review-2026-12.md FB-4; the old
// per-call bad_alloc catches missed several entries and caught only one
// exception type.)
#define OA_CAPI_TRY_STAT(...)                                     \
  do {                                                            \
    try {                                                         \
      __VA_ARGS__                                                 \
    } catch (const std::bad_alloc&) {                             \
      return oa::capi::from_status(oa::Status::error(             \
          oa::StatusCode::OutOfMemory, "out of memory"));         \
    } catch (const std::exception& e) {                           \
      return oa::capi::unknown_error(e.what());                   \
    } catch (...) {                                               \
      return oa::capi::unknown_error("non-standard exception");   \
    }                                                             \
  } while (0)

#define OA_CAPI_TRY_HANDLE(...)  \
  do {                           \
    try {                        \
      __VA_ARGS__                \
    } catch (...) {              \
      return nullptr;            \
    }                            \
  } while (0)
