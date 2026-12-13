#include "alsa_dyn.hpp"

#include <dlfcn.h>
#include <mutex>

namespace oa {
namespace audioio {
namespace alsa {
namespace {

template <typename T>
bool load_sym(void* h, T& fn, const char* name) {
  dlerror();
  fn = reinterpret_cast<T>(dlsym(h, name));
  return fn != nullptr && dlerror() == nullptr;
}

Api g_api;
// First-load synchronization: player/writer threads can race into load()
// (two dlopens, torn Api writes) without it (review-2026-12 S-9).
std::once_flag g_once;

}  // namespace

const Api& load() {
  std::call_once(g_once, [] {
    void* h = dlopen("libasound.so.2", RTLD_LAZY | RTLD_LOCAL);
    if (!h) {
      return;  // leave g_api zeroed: callers treat a null handle as no ALSA
    }
    g_api.handle = h;

    bool ok = true;
    ok = load_sym(h, g_api.snd_pcm_open, "snd_pcm_open") && ok;
    ok = load_sym(h, g_api.snd_pcm_close, "snd_pcm_close") && ok;
    ok = load_sym(h, g_api.snd_pcm_set_params, "snd_pcm_set_params") && ok;
    ok = load_sym(h, g_api.snd_pcm_writei, "snd_pcm_writei") && ok;
    ok = load_sym(h, g_api.snd_pcm_readi, "snd_pcm_readi") && ok;
    ok = load_sym(h, g_api.snd_pcm_drain, "snd_pcm_drain") && ok;
    ok = load_sym(h, g_api.snd_pcm_prepare, "snd_pcm_prepare") && ok;
    ok = load_sym(h, g_api.snd_pcm_drop, "snd_pcm_drop") && ok;
    ok = load_sym(h, g_api.snd_pcm_recover, "snd_pcm_recover") && ok;
    ok = load_sym(h, g_api.snd_strerror, "snd_strerror") && ok;

    if (!ok) {
      dlclose(h);
      g_api = Api{};
    }
  });
  return g_api;
}

}  // namespace alsa
}  // namespace audioio
}  // namespace oa
