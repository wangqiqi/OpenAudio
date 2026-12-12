# Tests

All automated tests live here.

| Path | Role |
|------|------|
| `unit/` | Per-module unit tests (`oa_test_*`) |
| `unit/test_golden.cpp` | Numerical baselines for stft/mel/pitch (regenerate via `unit/gen_golden.py`, numpy required) |
| `integration/` | Cross-module pipelines (`oa_itest_*`) |
| `../samples/testdata/` | Shared fixtures |

```bash
ctest --test-dir build --output-on-failure
ctest --test-dir build -R oa_test --output-on-failure
ctest --test-dir build -R oa_itest --output-on-failure
```

Performance harness (not part of ctest): configure with `-DBUILD_OA_BENCH=ON`,
then run `./build/bench/oa_bench_dsp` (see `bench/`).

See [docs/testing.md](../docs/testing.md).
