#pragma once

/**
 * OpenAudio C API — status codes (stable ABI for bindings).
 * Implementation lives in modules/capi; do not include C++ headers from here.
 */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef OA_API
#if defined(_WIN32) && defined(OA_CAPI_EXPORTS)
#define OA_API __declspec(dllexport)
#elif defined(_WIN32) && defined(OA_CAPI_SHARED)
#define OA_API __declspec(dllimport)
#else
#define OA_API
#endif
#endif

typedef enum oa_status_code {
  OA_OK = 0,
  OA_ERR_INVALID_ARG = 1,
  OA_ERR_IO = 2,
  OA_ERR_NOT_IMPLEMENTED = 3,
  OA_ERR_BACKEND = 4,
  OA_ERR_OUT_OF_MEMORY = 5,
  OA_ERR_UNKNOWN = 100
} oa_status_code;

typedef struct oa_status {
  oa_status_code code;
  char message[256];
} oa_status;

/** True if code == OA_OK. */
OA_API int oa_status_ok(const oa_status* st);

/** Library version string (same as oa::version()). */
OA_API const char* oa_version(void);

/** Free memory returned by C API helpers (e.g. mel planar buffer). */
OA_API void oa_free(void* p);

/** Worker-count control for parallel entry points (same semantics as
 * oa::setNumThreads / getNumThreads; n < 1 clamps to 1 = serial default). */
OA_API void oa_set_num_threads(int n);
OA_API int oa_get_num_threads(void);

#ifdef __cplusplus
} /* extern "C" */
#endif
