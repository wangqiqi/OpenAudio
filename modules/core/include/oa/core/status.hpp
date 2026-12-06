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

template <typename T>
class StatusOr {
 public:
  StatusOr(T value) : status_(Status::OK()), value_(std::move(value)), has_value_(true) {}
  StatusOr(Status status) : status_(std::move(status)), has_value_(false) {}

  bool ok() const { return status_.ok() && has_value_; }
  explicit operator bool() const { return ok(); }

  const Status& status() const { return status_; }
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
