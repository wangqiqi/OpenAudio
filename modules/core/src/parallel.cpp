#include <oa/core/parallel.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace oa {
namespace {

std::atomic<int> g_num_threads{1};

// Persistent worker pool: threads spawn lazily (first parallel call that
// needs them) and consume a shared chunk queue, so repeated parallel_for
// calls pay no spawn cost and thread-local workspaces (FFT buffers etc.)
// stay warm. Serial calls (getNumThreads() == 1) never touch the pool.
//
// Synchronization contract:
//  - enqueue()/try_run_one() synchronize on mu_ (the task queue).
//  - Chunk completion is signaled on the caller's done_cv, never on mu_'s
//    cv_, so no participant ever sleeps waiting for a queue that another
//    thread is still draining.
//  - Nested parallel_for degenerates gracefully (the waiting caller wakes
//    on the done_cv timeout and drains the shared queue); avoid nesting.
class Pool {
 public:
  static Pool& instance() {
    // Process-lifetime singleton, deliberately never destroyed. A
    // function-local static would run ~Pool during process exit; on
    // Windows that is DLL_PROCESS_DETACH, where joining a worker deadlocks:
    // thread exit wants the loader lock the detach handler still holds.
    // The symptom is a process that hangs right after the last test
    // passed — oa_test_capi burned ctest's 1500 s timeout on the Windows
    // CI job with no failing check. The OS reaps the idle workers at
    // process exit, and the static pointer keeps the pool reachable, so
    // LeakSanitizer reports nothing.
    static Pool* pool = new Pool();
    return *pool;
  }

  /// Not reached in normal use — instance() intentionally leaks the pool
  /// so no destructor runs under the Windows loader lock. Kept for an
  /// explicit shutdown should one ever be needed.
  ~Pool() {
    {
      const std::lock_guard<std::mutex> lock(mu_);
      stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) {
      t.join();
    }
  }

  // Grows the pool up to `count` workers (hardware-capped).
  void ensure_workers(int count) {
    const std::lock_guard<std::mutex> lock(mu_);
    const unsigned hw = std::thread::hardware_concurrency();
    const int cap = hw > 1 ? static_cast<int>(std::min(hw, 16u)) - 1 : 1;
    const int target = std::min(count, cap);
    while (static_cast<int>(workers_.size()) < target) {
      workers_.emplace_back([this] { worker_loop(); });
    }
  }

  void enqueue(std::function<void()> task) {
    {
      const std::lock_guard<std::mutex> lock(mu_);
      tasks_.emplace_back(std::move(task));
    }
    cv_.notify_one();
  }

  /// Pops and runs one task; false when the queue is empty (never blocks).
  bool try_run_one() {
    std::function<void()> task;
    {
      const std::lock_guard<std::mutex> lock(mu_);
      if (tasks_.empty()) {
        return false;
      }
      task = std::move(tasks_.front());
      tasks_.pop_front();
    }
    task();
    return true;
  }

 private:
  void worker_loop() {
    for (;;) {
      {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
        if (stop_ && tasks_.empty()) {
          return;
        }
      }
      while (try_run_one()) {
      }
    }
  }

  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<std::function<void()>> tasks_;
  std::vector<std::thread> workers_;
  bool stop_ = false;
};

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
  const int workers = std::min(getNumThreads(), (end - begin + grain_size - 1) / grain_size);
  if (workers <= 1) {
    body(begin, end);
    return;
  }

  Pool::instance().ensure_workers(workers - 1);

  std::atomic<int> pending{0};
  std::mutex err_mu;
  std::exception_ptr first_error;
  std::mutex done_mu;
  std::condition_variable done_cv;

  auto run_chunk = [&](int b, int e) {
    try {
      body(b, e);
    } catch (...) {
      const std::lock_guard<std::mutex> lock(err_mu);
      if (!first_error) {
        first_error = std::current_exception();
      }
    }
    // Notify before decrementing: `pending` hitting 0 is the caller's green
    // light to return — and to destroy these frame locals, cv included. The
    // decrement is a worker's last touch of anything owned by this frame,
    // so once it has run for every chunk, no one here can be inside
    // notify_all() on a cv the caller has already torn down. (Notifying
    // with the decrement after it cost exactly that race: the caller saw 0
    // and returned while a worker was still mid-notify, and glibc's
    // broadcast futex-waited forever on the dead cv. With no waiter a
    // notify_all is only an atomic check, so the extra cost is negligible.)
    done_cv.notify_all();
    pending.fetch_sub(1);
  };

  for (int b = begin; b < end; b += grain_size) {
    const int e = std::min(b + grain_size, end);
    // Count first: a chunk must never run before it is counted, or its
    // completion drops `pending` one short and nobody signals the caller.
    pending.fetch_add(1);
    Pool::instance().enqueue([&run_chunk, b, e] { run_chunk(b, e); });
  }
  // The calling thread participates: drain the queue without ever blocking
  // on it, then wait for chunks still held by pool workers. The timeout
  // re-check exists so nested parallel_for (rare) cannot deadlock.
  for (;;) {
    while (Pool::instance().try_run_one()) {
    }
    if (pending.load() == 0) {
      break;
    }
    std::unique_lock<std::mutex> lock(done_mu);
    done_cv.wait_for(lock, std::chrono::milliseconds(1), [&] { return pending.load() == 0; });
  }
  if (first_error) {
    std::rethrow_exception(first_error);
  }
}

}  // namespace oa
