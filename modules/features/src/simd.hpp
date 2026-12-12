#pragma once

namespace oa {
namespace features {
namespace internal {

/// True when the CPU supports AVX2 (x86 only; false elsewhere).
bool avx2_available();

/// True when the SIMD kernels should be used: AVX2 present and not disabled
/// by the OA_DISABLE_SIMD environment variable (the scalar fallback).
bool simd_available();

}  // namespace internal
}  // namespace features
}  // namespace oa