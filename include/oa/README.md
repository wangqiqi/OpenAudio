# `include/oa`

Install / umbrella staging area.

- **C++ API**: headers live in `modules/<name>/include/oa/<name>/…hpp` (not duplicated here).
- **C API (bindings)**: `modules/capi/include/oa/capi/*.h` — include as `#include <oa/capi/oa.h>`.

When an install rule is added, both trees are exported under a single `include/` prefix.
