# Testing

All automated tests are under **`tests/`** (not inside `modules/`).

| Path | CTest name | Role |
|------|------------|------|
| `tests/unit/` | `oa_test_<module>` | Module unit tests |
| `tests/integration/` | `oa_itest_<name>` | Cross-module pipelines |
| `samples/testdata/` | — | Shared audio fixtures |

## Run

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,audioio,highgui
cmake --build build -j
ctest --test-dir build --output-on-failure
```

`audioio` tests soft-skip when no playback device is available.

## Adding tests

1. Add `tests/unit/test_<module>.cpp` or `tests/integration/test_<name>.cpp`.
2. Register it in [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) with `oa_add_test(...)`.
3. Prefer fixtures from `samples/testdata/` via `OA_TESTDATA_DIR`.
