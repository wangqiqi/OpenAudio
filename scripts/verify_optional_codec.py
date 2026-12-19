#!/usr/bin/env python3
"""Fail-closed verification for the optional codec stacks.

Usage:
    python3 scripts/verify_optional_codec.py {flac|opus}

Each subcommand: locates the codec dev install (env FLAC_ROOT / OPUS_ROOT
pinned prefix first, then system paths), configures a dedicated build
directory with the matching WITH_* option, rebuilds oa_test_audiocodecs,
and runs the audiocodecs test target. Missing dev packages exit non-zero
with install guidance — there are no soft skips.

Default (optional-codec-free) builds are unaffected: this script always
builds in its own directory, never the default `build/`.
"""

import os
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SPECS = {
    "flac": {
        "option": "WITH_FLAC",
        "root_env": "FLAC_ROOT",
        "build_dir": "build-flac",
        "headers": ["FLAC/stream_decoder.h"],
        "libs": ["libFLAC", "libflac"],
        "hint": (
            "libFLAC dev files not found. Either:\n"
            "  - sudo apt install libflac-dev\n"
            "  - or build/extract a libFLAC prefix (include/ + lib/) and "
            "pin it: FLAC_ROOT=/path/to/libFLAC python3 scripts/verify_optional_codec.py flac"
        ),
    },
    "opus": {
        "option": "WITH_OPUS",
        "root_env": "OPUS_ROOT",
        "build_dir": "build-opus",
        "headers": ["opus/opus.h"],
        "libs": ["libopus"],
        "hint": (
            "libopus dev files not found. Either:\n"
            "  - sudo apt install libopus-dev\n"
            "  - or build/extract a libopus prefix (include/ + lib/) and "
            "pin it: OPUS_ROOT=/path/to/libopus python3 scripts/verify_optional_codec.py opus"
        ),
    },
}

LIB_DIRS_SYSTEM = [
    "/usr/lib",
    "/usr/local/lib",
    "/usr/lib/x86_64-linux-gnu",
    "/usr/local/lib/x86_64-linux-gnu",
]


def locate(name):
    """Return (root, header_dir, lib_dir) or None. root '' = system paths."""
    spec = SPECS[name]
    pinned = os.environ.get(spec["root_env"], "").strip()
    inc_candidates = []
    if pinned:
        inc_candidates += [os.path.join(pinned, "include"), pinned]
    inc_candidates += ["/usr/include", "/usr/local/include", "/usr/include/x86_64-linux-gnu"]

    for inc in inc_candidates:
        if not all(os.path.exists(os.path.join(inc, rel)) for rel in spec["headers"]):
            continue
        prefix = os.path.dirname(inc) if os.path.basename(inc) == "include" else ""
        lib_dirs = (
            [os.path.join(prefix, "lib"), os.path.join(prefix, "lib64")]
            if prefix
            else LIB_DIRS_SYSTEM
        )
        for lib_dir in lib_dirs:
            for lib in spec["libs"]:
                for suffix in (".a", ".so"):
                    if os.path.exists(os.path.join(lib_dir, lib + suffix)):
                        return prefix, inc, lib_dir
    return None


def run(cmd, cwd=REPO):
    print("+ " + " ".join(cmd), flush=True)
    return subprocess.call(cmd, cwd=cwd)


def main(argv):
    if len(argv) != 2 or argv[1] not in SPECS:
        print(__doc__)
        return 2
    name = argv[1]
    spec = SPECS[name]

    found = locate(name)
    if found is None:
        print(spec["hint"], file=sys.stderr)
        return 3
    prefix, _, _ = found
    print(f"{name}: dev install found (root: {prefix or 'system paths'})")

    cmake_args = ["cmake", "-S", REPO, "-B", spec["build_dir"], f"-D{spec['option']}=ON"]
    if prefix:
        cmake_args.append(f"-D{name.split('_')[0].upper()}_ROOT={prefix}")

    rc = run(cmake_args)
    if rc != 0:
        print(f"{name}: configure FAILED", file=sys.stderr)
        return rc
    rc = run(["cmake", "--build", spec["build_dir"], "--target", "oa_test_audiocodecs", "-j"])
    if rc != 0:
        print(f"{name}: build FAILED", file=sys.stderr)
        return rc
    rc = run(
        [
            "ctest",
            "--test-dir",
            spec["build_dir"],
            "-R",
            "oa_test_audiocodecs",
            "--output-on-failure",
        ]
    )
    if rc != 0:
        print(f"{name}: tests FAILED", file=sys.stderr)
        return rc
    print(f"{name}: verify OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
