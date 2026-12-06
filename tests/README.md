# Tests

All automated tests live here.

| Path | Role |
|------|------|
| `unit/` | Per-module unit tests (`oa_test_*`) |
| `integration/` | Cross-module pipelines (`oa_itest_*`) |
| `../samples/testdata/` | Shared fixtures |

```bash
ctest --test-dir build --output-on-failure
ctest --test-dir build -R oa_test --output-on-failure
ctest --test-dir build -R oa_itest --output-on-failure
```

See [docs/testing.md](../docs/testing.md).
