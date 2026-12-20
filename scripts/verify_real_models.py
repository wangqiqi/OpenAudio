#!/usr/bin/env python3
"""Fail-closed real-model verification harness for SPRINT-21 task modules.

Usage:
    python3 scripts/verify_real_models.py --suite whisper

Suites:
    whisper     Build the ORT stack (pinned 1.26.0, same flags as the ci.yml
                "onnxruntime" job) in build-ort/ and run oa_test_asr against a
                real whisper bundle.
    silero-vad  Same ORT stack, run oa_test_analysis against a real
                silero-vad ONNX bundle.
    moonshine   Same ORT stack, run oa_test_asr against a real moonshine
                tiny-en ORT bundle (architecture=moonshine MANIFEST).
    sherpa-offline  Same ORT stack, run oa_test_asr against a real
                sherpa-onnx zipformer-small int8 transducer bundle
                (architecture=sherpa-zipformer-transducer MANIFEST).
    sherpa-stream   Same ORT stack, run oa_test_asr against a real
                sherpa-onnx streaming zipformer2 int8 bundle
                (architecture=sherpa-zipformer-streaming MANIFEST,
                StreamingRecognizer chunked feed + finish).
    tts         Same ORT stack, run oa_test_tts against a real piper
                voice bundle (architecture=piper-vits-1 MANIFEST;
                synthesizePhonemeIds, zh_CN-chaowen-medium, MIT + CC0
                dataset per MODEL_CARD).

Model root comes from OPENAUDIO_ASR_MODEL_DIR / OPENAUDIO_VAD_MODEL_DIR
(default /data/models); the bundle directory itself also works.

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
# ci.yml onnxruntime job parity plus tts (the --suite tts test target).
BUILD_LIST = "core,dnn,asr,analysis,audiocodecs,tts"

SUITES = {
    "whisper": {
        "test": "oa_test_asr",
        "env": "OPENAUDIO_ASR_MODEL_DIR",
        "bundle": "whisper-tiny-timestamped",
        "marker": "encoder_model.onnx",
    },
    "silero-vad": {
        "test": "oa_test_analysis",
        "env": "OPENAUDIO_VAD_MODEL_DIR",
        "bundle": "silero-vad",
        "marker": "silero_vad.onnx",
    },
    "sherpa-offline": {
        "test": "oa_test_asr",
        "env": "OPENAUDIO_SHERPA_MODEL_DIR",
        "bundle": "sherpa-zipformer-small-en-2023-06-26",
        "marker": "encoder-epoch-99-avg-1.int8.onnx",
    },
    "sherpa-stream": {
        "test": "oa_test_asr",
        "env": "OPENAUDIO_SHERPA_STREAM_MODEL_DIR",
        "bundle": "sherpa-streaming-zipformer-en-2023-06-26",
        "marker": "encoder-epoch-99-avg-1-chunk-16-left-128.int8.onnx",
    },
    "tts": {
        "test": "oa_test_tts",
        "env": "OPENAUDIO_TTS_MODEL_DIR",
        "bundle": "piper-zh_CN-chaowen-medium",
        "marker": "voice.onnx",
    },
    # "moonshine" is BLOCKED (SPIKE-281): the quantized tiny-en .ort bundle
    # produces correct text only under moonshine-voice's bundled vcpkg ORT
    # build (v1.18.0); PyPI/C++ ORT 1.18~1.26 all hallucinate. Re-enable once
    # a compatible export (e.g. fp16 ONNX + dnn Float16) is validated. The
    # in-tree moonshine path, tokenizer reader and MANIFEST routing stay.
}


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
    parser.add_argument("--suite", required=True, choices=sorted(SUITES))
    args = parser.parse_args()
    spec = SUITES[args.suite]

    ort_root = ensure_ort()

    model_root = os.environ.get(spec["env"], "/data/models")
    bundle = (
        model_root
        if os.path.isfile(os.path.join(model_root, spec["marker"]))
        else os.path.join(model_root, spec["bundle"])
    )
    if not os.path.isfile(os.path.join(bundle, spec["marker"])):
        fail(
            f"{args.suite} bundle not found under {bundle} (missing {spec['marker']}).\n"
            f"Point {spec['env']} at either the bundle directory itself or its "
            "parent models root."
        )

    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.path.join(ort_root, "lib") + (
        ":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else ""
    )
    env[spec["env"]] = bundle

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
    rc = run(["cmake", "--build", BUILD_DIR, "--target", spec["test"], "-j"])
    if rc != 0:
        fail(f"build FAILED (exit {rc})", rc)
    rc = run(
        ["ctest", "--test-dir", BUILD_DIR, "-R", spec["test"], "--output-on-failure"],
        env=env,
    )
    if rc != 0:
        fail(f"tests FAILED (exit {rc})", rc)
    print(f"{args.suite}: verify OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
