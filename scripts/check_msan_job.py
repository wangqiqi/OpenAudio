#!/usr/bin/env python3
"""Structural check: ci.yml must carry the MSan job (SPRINT-19 TASK-247).

Lightweight validation only — the real execution happens on GitHub Actions
(owner 2026-12: CI job deliveries are validated structurally, no local
docker reproduction). Asserts the job exists and carries both the MSan
flags and the MSan-instrumented libc++ acquisition step; without the
instrumented libc++, a plain MSan build false-positives wholesale.
"""
import pathlib

import yaml

jobs = yaml.safe_load(pathlib.Path(".github/workflows/ci.yml").read_text())["jobs"]
msan = [
    (name, str(body))
    for name, body in jobs.items()
    if "msan" in name.lower() or "msan" in str(body.get("name", "")).lower()
]
assert msan, "no msan job in ci.yml"
name, body = msan[0]
assert "-fsanitize=memory" in body, f"{name}: missing -fsanitize=memory"
assert "libc++" in body, f"{name}: missing MSan-instrumented libc++ step"
print(f"msan job ok: {name} ({len(jobs)} jobs total)")
