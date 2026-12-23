#!/usr/bin/env bash
# OpenAudio · 根目录一键入口
# 用法:
#   ./onekey_start.sh                 交互菜单
#   ./onekey_start.sh <cmd> [args…]   直达子命令
#   ./onekey_start.sh help
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"

BUILD_DIR="${OA_BUILD_DIR:-build}"
JOBS="${OA_JOBS:-$(command -v nproc >/dev/null 2>&1 && nproc || sysctl -n hw.ncpu 2>/dev/null || echo 4)}"
PROFILE="${OA_PROFILE:-desktop}"
WAV_DEFAULT="samples/testdata/speech/sample-speech-short.wav"
TONE_DEFAULT="samples/testdata/synthetic/tone_440_16k_mono.wav"

# --- profiles → OPENAUDIO_BUILD_LIST / OPENAUDIO_SAMPLES_LIST ---
profile_build_list() {
  case "${1:-$PROFILE}" in
    default|core)
      echo "core,annotation,dsp,audiocodecs,features,analysis,capi,gui"
      ;;
    speech)
      echo "core,annotation,dsp,audiocodecs,features,analysis,capi,gui"
      ;;
    desktop)
      echo "core,dsp,audiocodecs,features,audioio,highgui,gui,analysis,capi"
      ;;
    full)
      echo "core,dsp,audiocodecs,features,audioio,highgui,gui,analysis,dnn,asr,tts,generation,capi"
      ;;
    *)
      echo "unknown profile: $1 (use default|speech|desktop|full)" >&2
      return 1
      ;;
  esac
}

profile_samples_list() {
  case "${1:-$PROFILE}" in
    default|core) echo "core,dsp,audiocodecs,features" ;;
    speech) echo "features,analysis" ;;
    desktop|full) echo "all" ;;
    *) echo "all" ;;
  esac
}

log()  { printf '==> %s\n' "$*"; }
ok()   { printf '    OK  %s\n' "$*"; }
warn() { printf '    WARN %s\n' "$*" >&2; }
die()  { printf '    ERR %s\n' "$*" >&2; exit 1; }

usage() {
  cat <<EOF
OpenAudio onekey_start.sh — 环境 / 依赖 / 构建 / 测试 / 样例

用法:
  ./onekey_start.sh                     交互菜单
  ./onekey_start.sh <命令> [参数…]      直达（可加简写）

命令（推荐顺序）:
  1  check|ck          检查编译器 / CMake / 可选 ALSA
  2  deps|install      安装构建依赖（Linux apt；需 sudo）
  3  configure|cfg     cmake -S . -B ${BUILD_DIR}（按 profile）
  4  build|b           编译
  5  test|t            ctest
  6  sample|run        运行样例  sample <name> [wav]
  7  samples|ls        列出已构建样例
  8  all|bootstrap     check → configure → build → test
  9  clean             删除 ${BUILD_DIR}/
  0  help|-h           本帮助

Profile（环境变量 OA_PROFILE 或 --profile=）:
  default   core,annotation,dsp,audiocodecs,features,analysis,capi,gui（与 CMake 默认集一致）
  speech    core,annotation,dsp,audiocodecs,features,analysis,capi,gui（与 default 同集，样例组不同）
  desktop   core,dsp,audiocodecs,features,audioio,highgui,gui,analysis,capi（可跑播放/标注样例）
  full      core,dsp,audiocodecs,features,audioio,highgui,gui,analysis,dnn,asr,tts,generation,capi

环境变量:
  OA_BUILD_DIR   构建目录（默认 build）
  OA_JOBS        并行度（默认 nproc）
  OA_PROFILE     模块 profile（默认 desktop）
  OA_WAV         样例默认 wav

示例:
  ./onekey_start.sh check
  ./onekey_start.sh all --profile=speech
  ./onekey_start.sh build
  ./onekey_start.sh test
  ./onekey_start.sh sample read_mel
  ./onekey_start.sh sample play_mel ${TONE_DEFAULT}
  ./onekey_start.sh sample analyze_speech
EOF
}

# --- helpers ---
have() { command -v "$1" >/dev/null 2>&1; }

detect_os() {
  case "$(uname -s)" in
    Linux*) echo linux ;;
    Darwin*) echo macos ;;
    MINGW*|MSYS*|CYGWIN*) echo windows ;;
    *) echo unknown ;;
  esac
}

parse_global_flags() {
  local out=()
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --profile=*)
        PROFILE="${1#--profile=}"
        shift
        ;;
      --profile)
        PROFILE="${2:-}"
        shift 2
        ;;
      --jobs=*)
        JOBS="${1#--jobs=}"
        shift
        ;;
      --build-dir=*)
        BUILD_DIR="${1#--build-dir=}"
        shift
        ;;
      *)
        out+=("$1")
        shift
        ;;
    esac
  done
  if [[ ${#out[@]} -gt 0 ]]; then
    printf '%s\n' "${out[@]}"
  fi
}

cmd_check() {
  log "检查环境 (OS=$(detect_os))"
  local fail=0

  if have cmake; then
    ok "cmake $(cmake --version | head -1 | awk '{print $3}')"
  else
    warn "缺少 cmake（≥ 3.16）"
    fail=1
  fi

  local cxx=""
  if have c++; then cxx="c++"; elif have g++; then cxx="g++"; elif have clang++; then cxx="clang++"; fi
  if [[ -n "$cxx" ]]; then
    ok "C++ compiler: $($cxx --version | head -1)"
  else
    warn "缺少 C++ 编译器 (g++ / clang++)"
    fail=1
  fi

  if have ninja; then
    ok "ninja (optional)"
  else
    ok "ninja 未安装（可选；将用默认生成器）"
  fi

  case "$(detect_os)" in
    linux)
      if [[ -e /usr/lib/x86_64-linux-gnu/libasound.so.2 ]] || \
         [[ -e /usr/lib/libasound.so.2 ]] || \
         ldconfig -p 2>/dev/null | grep -q 'libasound\.so\.2'; then
        ok "libasound.so.2 (audioio ALSA runtime)"
      else
        warn "未检测到 libasound.so.2 — audioio/highgui 播放可能不可用（apt: libasound2 / libasound2t64）"
      fi
      ;;
    macos)
      ok "CoreAudio 由系统提供 (audioio)"
      ;;
    windows)
      ok "WASAPI 由系统提供 (audioio) — 请在原生/MSVC 环境构建"
      ;;
  esac

  if [[ -d samples/testdata ]]; then
    ok "samples/testdata 存在"
  else
    warn "缺少 samples/testdata"
    fail=1
  fi

  if [[ "$fail" -ne 0 ]]; then
    die "环境检查未通过 — 可先运行: ./onekey_start.sh deps"
  fi
  log "环境检查通过"
}

cmd_deps() {
  local os
  os="$(detect_os)"
  log "安装依赖 (OS=$os)"
  case "$os" in
    linux)
      if ! have sudo; then
        die "需要 sudo 安装 apt 包"
      fi
      local pkgs=(build-essential cmake)
      # runtime for dlopen ALSA; ninja optional. libasound2 was renamed
      # libasound2t64 (time64 transition) on Debian/Ubuntu >= 24.04.
      if apt-cache show libasound2 >/dev/null 2>&1; then
        pkgs+=(libasound2)
      else
        pkgs+=(libasound2t64)
      fi
      if apt-cache show ninja-build >/dev/null 2>&1; then
        pkgs+=(ninja-build)
      fi
      log "将安装: ${pkgs[*]}"
      sudo apt-get update -qq
      sudo DEBIAN_FRONTEND=noninteractive apt-get install -y "${pkgs[@]}"
      ;;
    macos)
      if have brew; then
        brew install cmake ninja || true
      else
        warn "未找到 Homebrew。请安装 Xcode CLT + cmake: xcode-select --install"
      fi
      ;;
    *)
      die "请手动安装 CMake ≥ 3.16 与 C++17 工具链"
      ;;
  esac
  cmd_check
}

cmd_configure() {
  local profile="${1:-$PROFILE}"
  local list samples
  list="$(profile_build_list "$profile")"
  samples="$(profile_samples_list "$profile")"
  PROFILE="$profile"
  log "configure profile=$profile → BUILD_LIST=$list SAMPLES=$samples"
  local gen=()
  # Only pick a generator on a fresh build dir; reconfigure must match the existing cache.
  if [[ ! -f "$BUILD_DIR/CMakeCache.txt" ]]; then
    if have ninja; then
      gen=(-G Ninja)
    fi
  fi
  cmake -S "$ROOT" -B "$ROOT/$BUILD_DIR" \
    "${gen[@]}" \
    -DOPENAUDIO_BUILD_LIST="$list" \
    -DOPENAUDIO_SAMPLES_LIST="$samples" \
    -DBUILD_OA_TESTS=ON \
    -DBUILD_OA_SAMPLES=ON
  ok "configured → $BUILD_DIR/"
}

cmd_build() {
  if [[ ! -d "$BUILD_DIR" ]]; then
    log "无 $BUILD_DIR — 先 configure (profile=$PROFILE)"
    cmd_configure "$PROFILE"
  fi
  log "build -j$JOBS"
  cmake --build "$BUILD_DIR" -j"$JOBS"
  ok "build done"
}

cmd_test() {
  if [[ ! -d "$BUILD_DIR" ]]; then
    die "无 $BUILD_DIR — 先 ./onekey_start.sh build"
  fi
  log "ctest"
  ctest --test-dir "$BUILD_DIR" --output-on-failure
}

cmd_clean() {
  if [[ -d "$BUILD_DIR" ]]; then
    log "删除 $BUILD_DIR/"
    rm -rf "$BUILD_DIR"
    ok "cleaned"
  else
    ok "$BUILD_DIR 不存在"
  fi
}

cmd_all() {
  local profile="${1:-$PROFILE}"
  cmd_check
  cmd_configure "$profile"
  cmd_build
  cmd_test
  log "bootstrap 完成 (profile=$profile)"
  echo
  echo "试跑样例:"
  echo "  ./onekey_start.sh sample read_mel"
  echo "  ./onekey_start.sh sample analyze_speech"
  echo "  ./onekey_start.sh sample play_mel"
}

find_sample_bin() {
  local name="$1"
  local cand
  # Prefer build/samples/<group>/<name> over any flat leftover under samples/
  while IFS= read -r cand; do
    if [[ -f "$cand" && ! -d "$cand" ]]; then
      printf '%s' "$cand"
      return 0
    fi
  done < <(find "$BUILD_DIR/samples" -mindepth 2 -type f -name "$name" 2>/dev/null | sort)
  while IFS= read -r cand; do
    if [[ -f "$cand" && ! -d "$cand" ]]; then
      printf '%s' "$cand"
      return 0
    fi
  done < <(find "$BUILD_DIR/samples" -maxdepth 1 -type f -name "$name" 2>/dev/null | sort)
  return 1
}

cmd_samples_list() {
  if [[ ! -d "$BUILD_DIR/samples" ]]; then
    warn "尚无样例 — 先 build（desktop/full profile）"
    return 1
  fi
  log "已构建样例:"
  local names=(buffer_basics resample_stft wav_roundtrip read_mel mfcc_print
               analyze_speech play_tone play_mel session_stub)
  local n p
  for n in "${names[@]}"; do
    while IFS= read -r p; do
      [[ -n "$p" ]] || continue
      printf '  %s\n' "${p#"$BUILD_DIR/samples/"}"
    done < <(find "$BUILD_DIR/samples" -mindepth 2 -type f -name "$n" 2>/dev/null | sort)
  done
}

default_wav_for_sample() {
  case "$1" in
    play_mel|play_tone) echo "$TONE_DEFAULT" ;;
    *) echo "${OA_WAV:-$WAV_DEFAULT}" ;;
  esac
}

cmd_sample() {
  local name="${1:-}"
  if [[ -z "$name" ]]; then
    echo "用法: ./onekey_start.sh sample <name> [wav]" >&2
    echo "常用: buffer_basics | read_mel | mfcc_print | analyze_speech | play_mel | play_tone | wav_roundtrip" >&2
    cmd_samples_list || true
    return 1
  fi
  shift || true
  local wav="${1:-$(default_wav_for_sample "$name")}"

  if [[ ! -d "$BUILD_DIR" ]]; then
    log "先构建 desktop profile…"
    cmd_all desktop
  fi

  local bin
  if ! bin="$(find_sample_bin "$name")"; then
    warn "未找到样例二进制 '$name' — 尝试重新 configure/build (desktop)"
    cmd_configure desktop
    cmd_build
    bin="$(find_sample_bin "$name")" || die "仍未找到样例: $name（见 ./onekey_start.sh samples）"
  fi

  log "运行 $bin"
  case "$name" in
    buffer_basics|session_stub)
      "$bin"
      ;;
    play_tone)
      "$bin" "$@"
      ;;
    *)
      if [[ ! -f "$wav" ]]; then
        die "wav 不存在: $wav"
      fi
      "$bin" "$wav"
      ;;
  esac
}

interactive_menu() {
  usage
  echo
  while true; do
    printf '选择 [1-9/h/0] (profile=%s): ' "$PROFILE"
    local choice
    read -r choice || exit 0
    case "$choice" in
      1|check|ck) cmd_check || true ;;
      2|deps|install) cmd_deps || true ;;
      3|configure|cfg)
        printf 'profile [%s]: ' "$PROFILE"
        local p
        read -r p || true
        cmd_configure "${p:-$PROFILE}" || true
        ;;
      4|build|b) cmd_build || true ;;
      5|test|t) cmd_test || true ;;
      6|sample|run)
        printf '样例名 [read_mel]: '
        local sn
        read -r sn || true
        sn="${sn:-read_mel}"
        cmd_sample "$sn" || true
        ;;
      7|samples|ls) cmd_samples_list || true ;;
      8|all|bootstrap)
        printf 'profile [%s]: ' "$PROFILE"
        local p
        read -r p || true
        cmd_all "${p:-$PROFILE}" || true
        ;;
      9|clean) cmd_clean || true ;;
      h|H|help) usage ;;
      0|q|Q|exit) exit 0 ;;
      *) echo "无效选项（试 h）" ;;
    esac
    echo
  done
}

dispatch() {
  local -a args
  mapfile -t args < <(parse_global_flags "$@")
  set -- "${args[@]+"${args[@]}"}"

  local cmd="${1:-}"
  if [[ -n "$cmd" ]]; then
    shift || true
  fi

  case "$cmd" in
    "" ) interactive_menu ;;
    help|-h|--help) usage ;;
    check|ck) cmd_check ;;
    deps|install|dep) cmd_deps ;;
    configure|cfg|config) cmd_configure "${1:-$PROFILE}" ;;
    build|b) cmd_build ;;
    test|t|ctest) cmd_test ;;
    sample|run) cmd_sample "$@" ;;
    samples|ls|list) cmd_samples_list ;;
    all|bootstrap|boot) cmd_all "${1:-$PROFILE}" ;;
    clean) cmd_clean ;;
    *)
      echo "未知命令: $cmd（试 ./onekey_start.sh help）" >&2
      exit 1
      ;;
  esac
}

dispatch "$@"
