# `include/oa`

Install / umbrella staging area.

- **C++ API**: headers live in `modules/<name>/include/oa/<name>/…hpp` (not duplicated here).
- **C API (bindings)**: `modules/capi/include/oa/capi/*.h` — include as `#include <oa/capi/oa.h>`.

The install rules (root `CMakeLists.txt`) export the per-module headers plus
the generated umbrella (`oa/oa.hpp`, `oa/core/version.hpp`) under a single
`include/` prefix.
