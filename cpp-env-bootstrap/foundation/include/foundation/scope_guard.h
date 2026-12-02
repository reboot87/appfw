#pragma once

#include <type_traits>
#include <utility>

namespace appfw {

// RAII 作用域守卫：离开作用域时执行动作（除非 dismiss）。
// 用于"无论正常返回还是异常都要清理"的场景，替代手写 try/catch 清理。
template <typename F>
class ScopeGuard {
public:
  explicit ScopeGuard(F action) : action_(std::move(action)) {}

  ~ScopeGuard() {
    if (active_) action_();
  }

  ScopeGuard(const ScopeGuard&) = delete;
  ScopeGuard& operator=(const ScopeGuard&) = delete;
  ScopeGuard& operator=(ScopeGuard&&) = delete;

  ScopeGuard(ScopeGuard&& other) noexcept(std::is_nothrow_move_constructible_v<F>)
      : action_(std::move(other.action_)), active_(other.active_) {
    other.dismiss();
  }

  // 放弃执行（资源已被接管/已手动清理）。
  void dismiss() noexcept { active_ = false; }

private:
  F action_;
  bool active_ = true;
};

template <typename F>
ScopeGuard<F> make_scope_guard(F action) {
  return ScopeGuard<F>(std::move(action));
}

} // namespace appfw
