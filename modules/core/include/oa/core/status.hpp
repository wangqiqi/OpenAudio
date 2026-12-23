#pragma once

#include <string>
#include <utility>

namespace oa {

enum class StatusCode {
  Ok = 0,
  InvalidArg,
  IoError,
  NotImplemented,
  BackendError,
  OutOfMemory,
};

class Status {
 public:
  Status() = default;
  Status(StatusCode code, std::string message = {})
      : code_(code), message_(std::move(message)) {}

  static Status OK() { return Status{}; }
  static Status error(StatusCode code, std::string message) {
    return Status(code, std::move(message));
  }

  bool ok() const { return code_ == StatusCode::Ok; }
  explicit operator bool() const { return ok(); }

  StatusCode code() const { return code_; }
  const std::string& message() const { return message_; }

 private:
  StatusCode code_ = StatusCode::Ok;
  std::string message_;
};

/// Result-or-error carrier: either a `T` value with an OK status, or a
/// failed `Status` with no value. Construct from a `T` (success) or a
/// `Status` (failure); the failure form leaves the value default-constructed
/// and unreachable through the accessors below.
template <typename T>
class StatusOr {
 public:
  StatusOr(T value) : status_(Status::OK()), value_(std::move(value)), has_value_(true) {}
  StatusOr(Status status) : status_(std::move(status)), has_value_(false) {}

  /// True only for the success form: an OK status *and* a held value.
  bool ok() const { return status_.ok() && has_value_; }
  explicit operator bool() const { return ok(); }

  const Status& status() const { return status_; }
  /// Precondition: `ok()` (check first — reading the value of a failed
  /// StatusOr yields the default-constructed T, never an error).
  const T& value() const { return value_; }
  T& value() { return value_; }

  const T& operator*() const { return value_; }
  T& operator*() { return value_; }
  const T* operator->() const { return &value_; }
  T* operator->() { return &value_; }

 private:
  Status status_;
  T value_{};
  bool has_value_ = false;
};

}  // namespace oa
