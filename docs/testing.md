# Testing

## Two layers

| Location | Role |
|----------|------|
| `modules/<name>/test/` | **Unit tests** per module (`oa_test_<name>`) — OpenCV style |
| `tests/` | **Integration tests** spanning multiple modules |
| `testdata/` | Shared audio fixtures |

## Run

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,audioio,highgui
cmake --build build -j
ctest --test-dir build --output-on-failure
```

`audioio` tests soft-skip when no playback device is available.

## Adding tests

- **Unit**: add `test/test_foo.cpp` and list it in the module’s `CMakeLists.txt` via `TEST_SOURCES`.
- **Integration**: add a source under `tests/integration/` and register it in `tests/CMakeLists.txt`. Prefer fixtures from `testdata/`.
