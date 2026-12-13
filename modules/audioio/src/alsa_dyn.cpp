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
std::once_flag g_load_once;

void load_impl() {
  void* h = dlopen("libasound.so.2", RTLD_LAZY | RTLD_LOCAL);
  if (!h) {
    return;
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
}

}  // namespace

const Api& load() {
  // First load runs exactly once: the old g_tried bool was a plain flag two
  // threads could race on (both dlopening; one overwriting the other's
  // half-filled Api).
  std::call_once(g_load_once, load_impl);
  return g_api;
}

}  // namespace alsa
}  // namespace audioio
}  // namespace oa
