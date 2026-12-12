#include <oa/core/parallel.hpp>

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace oa {
namespace {

std::atomic<int> g_num_threads{1};

}  // namespace

void setNumThreads(int n) {
  g_num_threads.store(n < 1 ? 1 : n, std::memory_order_relaxed);
}

int getNumThreads() {
  return g_num_threads.load(std::memory_order_relaxed);
}

void parallel_for(int begin, int end, int grain_size, const std::function<void(int, int)>& body) {
  if (begin >= end) {
    return;
  }
  if (grain_size < 1) {
    grain_size = 1;
  }
  const int workers =
      std::min(getNumThreads(), (end - begin + grain_size - 1) / grain_size);
  if (workers <= 1) {
    body(begin, end);
    return;
  }

  std::atomic<int> next{begin};
  std::mutex err_mutex;
  std::exception_ptr first_error;
  auto worker = [&] {
    for (;;) {
      const int b = next.fetch_add(grain_size);
      if (b >= end) {
        break;
      }
      const int e = std::min(b + grain_size, end);
      try {
        body(b, e);
      } catch (...) {
        const std::lock_guard<std::mutex> lock(err_mutex);
        if (!first_error) {
          first_error = std::current_exception();
        }
        return;
      }
    }
  };

  std::vector<std::thread> threads;
  threads.reserve(static_cast<std::size_t>(workers - 1));
  for (int i = 0; i < workers - 1; ++i) {
    threads.emplace_back(worker);
  }
  worker();
  for (auto& t : threads) {
    t.join();
  }
  if (first_error) {
    std::rethrow_exception(first_error);
  }
}

}  // namespace oa
