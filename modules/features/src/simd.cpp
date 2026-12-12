#include "simd.hpp"

#include <cstdlib>
#include <cstring>

namespace oa {
namespace features {
namespace internal {

bool avx2_available() {
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
  // CPUID is not free and this is consulted on every frame; cache it.
  static const bool has_avx2 = [] {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") != 0;
  }();
  return has_avx2;
#else
  return false;
#endif
}

bool simd_available() {
  const char* const env = std::getenv("OA_DISABLE_SIMD");
  if (env != nullptr && env[0] != '\0' && std::strcmp(env, "0") != 0) {
    return false;
  }
  return avx2_available();
}

}  // namespace internal
}  // namespace features
}  // namespace oa