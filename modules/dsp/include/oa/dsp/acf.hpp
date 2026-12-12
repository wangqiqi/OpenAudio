#pragma once

#include <oa/core/core.hpp>

namespace oa {
namespace dsp {

/// Linear autocorrelation c[lag] = sum_{i<n-lag} x[i]*x[i+lag] for
/// lag = 0..max_lag (inclusive), computed via a zero-padded power-of-two FFT.
/// Uses per-thread workspaces, so it is safe to call from parallel_for.
/// c_out must hold max_lag+1 doubles.
void real_autocorrelation(const float* x, int n, int max_lag, double* c_out);

}  // namespace dsp
}  // namespace oa
