#!/usr/bin/env python3
"""Fail-closed real-model verification harness for SPRINT-21 task modules.

Usage:
    python3 scripts/verify_real_models.py --suite whisper

Suites:
    whisper  Build the ORT stack (pinned 1.26.0, same flags as the ci.yml
             "onnxruntime" job) in build-ort/ and run oa_test_asr against a
             real whisper bundle. Model root comes from OPENAUDIO_ASR_MODEL_DIR
             (default /data/models); the bundle must contain
             whisper-tiny-timestamped/encoder_model.onnx.

ORT source, in order:
    1. OPENAUDIO_ORT_ROOT env override (an extracted ORT release with lib/);
    2. the pinned 1.26.0 release, downloaded once into ~/.cache/openaudio/.

Fail-closed: a missing ORT or missing model exits non-zero with guidance.
No soft skips, no "model absent = green".
"""

import argparse
import os
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.expanduser("~/.cache/openaudio")
ORT_VERSION = "1.26.0"
ORT_DIRNAME = f"onnxruntime-linux-x64-{ORT_VERSION}"
ORT_URL = (
    f"https://github.com/microsoft/onnxruntime/releases/download/v{ORT_VERSION}/"
    + ORT_DIRNAME
    + ".tgz"
)
BUILD_DIR = "build-ort"
BUILD_LIST = "core,dnn,asr,analysis,audiocodecs"  # ci.yml onnxruntime job parity


def fail(msg, code=3):
    print(msg, file=sys.stderr)
    sys.exit(code)


def run(cmd, env=None):
    print("+ " + " ".join(cmd), flush=True)
    return subprocess.call(cmd, cwd=REPO, env=env)


def ensure_ort():
    root = os.environ.get("OPENAUDIO_ORT_ROOT", "").strip()
    if root:
        if not os.path.isdir(os.path.join(root, "lib")):
            fail(f"OPENAUDIO_ORT_ROOT={root} has no lib/ directory")
        return root
    cached = os.path.join(CACHE, ORT_DIRNAME)
    if os.path.isfile(os.path.join(cached, "lib", "libonnxruntime.so")):
        return cached
    os.makedirs(CACHE, exist_ok=True)
    tgz = os.path.join(CACHE, "ort.tgz")
    print(f"downloading pinned ONNX Runtime {ORT_VERSION} into {CACHE} ...")
    rc = subprocess.call(
        [
            "curl", "--http1.1", "-fL", "--retry", "5", "--retry-delay", "3",
            "--retry-all-errors", "-o", tgz, ORT_URL,
        ]
    )
    if rc != 0:
        fail(
            f"failed to download ORT {ORT_VERSION} (exit {rc}).\n"
            "Either fix connectivity or pin an existing extracted release:\n"
            "  OPENAUDIO_ORT_ROOT=/path/to/onnxruntime-linux-x64-<ver> "
            "python3 scripts/verify_real_models.py --suite whisper"
        )
    subprocess.run(["tar", "-xzf", tgz, "-C", CACHE], check=True)
    if not os.path.isfile(os.path.join(cached, "lib", "libonnxruntime.so")):
        fail(f"extracted ORT missing {cached}/lib/libonnxruntime.so")
    return cached


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", required=True, choices=["whisper"])
    args = parser.parse_args()

    ort_root = ensure_ort()

    model_root = os.environ.get("OPENAUDIO_ASR_MODEL_DIR", "/data/models")
    bundle = (
        model_root
        if os.path.isfile(os.path.join(model_root, "encoder_model.onnx"))
        else os.path.join(model_root, "whisper-tiny-timestamped")
    )
    if not os.path.isfile(os.path.join(bundle, "encoder_model.onnx")):
        fail(
            f"whisper bundle not found under {bundle}.\n"
            "Point OPENAUDIO_ASR_MODEL_DIR at either the bundle directory itself "
            "(whisper-tiny-timestamped/ with encoder_model.onnx + decoder_model.onnx "
            "+ vocab.json) or its parent models root."
        )

    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.path.join(ort_root, "lib") + (
        ":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else ""
    )
    env["OPENAUDIO_ASR_MODEL_DIR"] = bundle

    rc = run(
        [
            "cmake", "-S", REPO, "-B", BUILD_DIR,
            "-DCMAKE_BUILD_TYPE=Release",
            "-DWITH_ONNXRUNTIME=ON",
            f"-DONNXRUNTIME_ROOT={ort_root}",
            f"-DOPENAUDIO_BUILD_LIST={BUILD_LIST}",
        ]
    )
    if rc != 0:
        fail(f"configure FAILED (exit {rc})", rc)
    rc = run(["cmake", "--build", BUILD_DIR, "--target", "oa_test_asr", "-j"])
    if rc != 0:
        fail(f"build FAILED (exit {rc})", rc)
    rc = run(
        ["ctest", "--test-dir", BUILD_DIR, "-R", "oa_test_asr", "--output-on-failure"],
        env=env,
    )
    if rc != 0:
        fail(f"tests FAILED (exit {rc})", rc)
    print(f"{args.suite}: verify OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
