#pragma once

#include <functional>

namespace oa {

/// Maximum worker threads used by oa::parallel_for. Default 1 = fully serial
/// and deterministic output. Values < 1 are clamped to 1.
void setNumThreads(int n);
int getNumThreads();

/// Runs body(b, e) over disjoint chunks covering [begin, end), split across
/// getNumThreads() workers with dynamic scheduling. Serial (direct call) when
/// only one worker is configured. body must not throw and must only touch
/// state that is private to the chunk it is given.
void parallel_for(int begin, int end, int grain_size, const std::function<void(int, int)>& body);

}  // namespace oa
