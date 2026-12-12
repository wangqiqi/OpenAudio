#include <oa/capi/oa_status.h>

#include <oa/core/core.hpp>

#include <cstdlib>

extern "C" {

int oa_status_ok(const oa_status* st) {
  return st && st->code == OA_OK ? 1 : 0;
}

const char* oa_version(void) { return oa::version(); }

int oa_abi_version(void) { return OA_CAPI_ABI_VERSION; }

void oa_free(void* p) { std::free(p); }

void oa_set_num_threads(int n) { oa::setNumThreads(n); }

int oa_get_num_threads(void) { return oa::getNumThreads(); }

}  // extern "C"
