# Bindings

Language bindings should target the **C API** (`#include <oa/capi/oa.h>`, link `oa_capi` /
`OpenAudio::capi`), not C++ headers. That keeps ABI stable across Python / Rust / Go / etc.

## Status

Skeleton only — no generated wrappers yet.

| Layer | Location |
|-------|----------|
| C headers | `modules/capi/include/oa/capi/` |
| C++ wrappers | `modules/capi/src/` |
| Smoke test | `tests/unit/test_capi.c` |
| Sample | `samples/capi/hello_c.c` |

## Suggested next bindings

1. **ctypes / cffi** (Python) against `liboa_capi`
2. **cbindgen** + `cc` (Rust)
3. **cgo** (Go)

Build with `capi` in `OPENAUDIO_BUILD_LIST` (default includes it).
