#include "oa/core/log.hpp"

#include <mutex>

namespace oa {

namespace {

std::mutex g_mu;
LogSink g_sink = nullptr;
void* g_user = nullptr;

}  // namespace

void set_log_sink(LogSink sink, void* user) {
  const std::lock_guard<std::mutex> lock(g_mu);
  g_sink = sink;
  g_user = user;
}

void log_line(LogLevel level, const std::string& message) {
  const std::lock_guard<std::mutex> lock(g_mu);
  if (g_sink != nullptr) {
    g_sink(g_user, level, message.c_str());
  }
}

}  // namespace oa
