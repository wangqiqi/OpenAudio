#pragma once

#include <string>

namespace oa {

/// Severity of a log_line() emission. The library stays silent by default:
/// without a sink nothing is recorded anywhere, and Status::message()
/// remains the primary error channel.
enum class LogLevel {
  Error,
  Warning,
  Info,
};

/// A sink receives one line per call: `message` without a trailing
/// newline, valid only for the duration of the call.
using LogSink = void (*)(void* user, LogLevel level, const char* message);

/// Installs the process-wide sink; nullptr removes the current one (this
/// is the default state — the library never prints on its own). The sink
/// must not call set_log_sink — or log_line — from inside the callback
/// (either would deadlock on the non-recursive emit mutex). Emissions
/// from concurrent threads are
/// serialized here; the sink itself must tolerate being called from
/// whatever thread emitted.
void set_log_sink(LogSink sink, void* user = nullptr);

/// Emits one line to the installed sink; no-op without one. Intended for
/// oa module internals making degradation paths observable
/// (docs/review-2026-12.md S-3) — applications normally do not call it.
void log_line(LogLevel level, const std::string& message);

}  // namespace oa
