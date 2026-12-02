#pragma once

#include <string>
#include <utility>
#include <variant>

namespace appfw {

// 统一错误载体：所有可失败操作返回 Result<T>，调用方显式处理错误。
struct Error {
  std::string message;
};

// Result<T>：值或错误的二选一。零依赖、纯标准库。
// 约定：仅在 ok()==true 时取 value()，仅在 ok()==false 时取 error()，
// 否则 std::get 抛 std::bad_variant_access（视为编程错误）。
template <typename T>
class Result {
public:
  Result(T value) : storage_(std::move(value)) {}
  Result(Error error) : storage_(std::move(error)) {}

  bool ok() const noexcept { return std::holds_alternative<T>(storage_); }
  explicit operator bool() const noexcept { return ok(); }

  T& value() { return std::get<T>(storage_); }
  const T& value() const { return std::get<T>(storage_); }

  Error& error() { return std::get<Error>(storage_); }
  const Error& error() const { return std::get<Error>(storage_); }

  // 有值则返回该值的拷贝，否则返回 fallback。
  T value_or(T fallback) const {
    return ok() ? std::get<T>(storage_) : std::move(fallback);
  }

private:
  std::variant<T, Error> storage_;
};

} // namespace appfw
