# Testing

All automated tests are under **`tests/`** (not inside `modules/`).

| Path | CTest name | Role |
|------|------------|------|
| `tests/unit/` | `oa_test_<module>` | Module unit tests |
| `tests/unit/test_golden.cpp` | `oa_test_golden` | Numerical baselines (stft/mel/pitch) — regenerate via `unit/gen_golden.py` (numpy) only for deliberate behavior changes |
| `tests/integration/` | `oa_itest_<name>` | Cross-module pipelines |
| `samples/testdata/` | — | Shared audio fixtures |

## Run

```bash
cmake -S . -B build -DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,audioio,highgui
cmake --build build -j
ctest --test-dir build --output-on-failure
```

`audioio` tests soft-skip when no playback device is available (the capture
checks skip likewise, and have been verified against a real device locally).
Performance is measured outside ctest: configure with `-DBUILD_OA_BENCH=ON`
and run `./build/bench/oa_bench_dsp` (see [../ROADMAP.md](../ROADMAP.md)).

## Adding tests

1. Add `tests/unit/test_<module>.cpp` or `tests/integration/test_<name>.cpp`.
2. Register it in [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) with `oa_add_test(...)`.
3. Prefer fixtures from `samples/testdata/` via `OA_TESTDATA_DIR`.

## Fuzzing

The parser/decoder surfaces (WAV, MP3, Ogg Vorbis, Opus, FLAC, JSON v2,
TextGrid, CTM, RTTM) have coverage-guided fuzzing entries under
[`tests/fuzz/`](../tests/fuzz/). Every toolchain gets
regression coverage through the corpus replay driver
(`oa_test_fuzz_replay`, part of ctest); the libFuzzer engine itself is
clang-only, gated behind `BUILD_OA_FUZZ=ON`, and runs in a dedicated CI job
with a per-target timebox (ASan+UBSan instrumented).

### Crash handling

1. The fuzz job turns red and uploads the crashing input as an artifact.
2. Minimize it locally:
   `./build/tests/fuzz/fuzz_<surface> -minimize_crash=1 <artifact>`.
3. Add the minimized bytes to `tests/fuzz/corpus/<surface>/` as a permanent
   replay case and update that directory's `SHA256SUMS`.
4. Fix the parser, land both together. A crash is a bug, not noise.

### Corpus policy

- `tests/fuzz/corpus/<surface>/` holds committed seeds and historical crash
  regressions, pinned by the directory's `SHA256SUMS`. It must stay
  byte-stable: never point the fuzz engine directly at it — libFuzzer writes
  minimized inputs back into the corpus directory it is given. Copy the seeds
  into a scratch directory first (CI does exactly this).
- Grown corpus lives only in the CI job cache and is periodically pruned;
  it never lands in the repository.

### Degradation trigger

If the fuzz job goes two consecutive sprints with no new finding and is
unstable (OOM / slow-unit flakiness), downgrade it to a scheduled nightly
(`on: schedule`) rather than removing it; keep the engine targets and the
replay driver regardless.
