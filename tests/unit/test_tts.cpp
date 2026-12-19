// Stub contract: synthesize() is an explicit NotImplemented, never a silent
// success — guards the facade while the TTS pipeline lands (SPRINT-21).
#include <oa/tts/tts.hpp>

#include <iostream>

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

int main() {
  auto r = oa::tts::synthesize("hello world", {});
  CHECK(!r.ok());
  CHECK(r.status().code() == oa::StatusCode::NotImplemented);
  CHECK(!r.status().message().empty());

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_tts OK\n";
  return 0;
}
