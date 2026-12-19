// Stub contract: generate() is an explicit NotImplemented, never a silent
// success — guards the facade while the generation pipeline lands.
#include <oa/generation/generation.hpp>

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
  auto r = oa::generation::generate("a soft piano loop", {});
  CHECK(!r.ok());
  CHECK(r.status().code() == oa::StatusCode::NotImplemented);
  CHECK(!r.status().message().empty());

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_generation OK\n";
  return 0;
}
