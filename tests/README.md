# Integration tests

Cross-module pipelines live here. Per-module unit tests stay in `modules/*/test/` (see [docs/testing.md](../docs/testing.md)).

```bash
ctest --test-dir build -R oa_itest --output-on-failure
```
