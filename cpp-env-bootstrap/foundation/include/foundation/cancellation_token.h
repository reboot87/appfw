#pragma once

#include <atomic>
#include <memory>

namespace appfw {

// 协作式取消：Source 持有状态并触发 cancel，Token 被工作方持有用于轮询。
// 共享状态用 shared_ptr<atomic<bool>>，Source 与多个 Token 跨线程安全。
// 纯轮询模型（无回调），零依赖、header-only。
class CancellationToken {
public:
  CancellationToken() = default;

  // 默认构造的 token 永不取消（无共享状态）。
  bool isCanceled() const noexcept {
    return state_ != nullptr && state_->load(std::memory_order_acquire);
  }

private:
  explicit CancellationToken(std::shared_ptr<std::atomic<bool>> state)
      : state_(std::move(state)) {}
  std::shared_ptr<std::atomic<bool>> state_;
  friend class CancellationTokenSource;
};

class CancellationTokenSource {
public:
  CancellationTokenSource() : state_(std::make_shared<std::atomic<bool>>(false)) {}

  CancellationToken token() const { return CancellationToken(state_); }

  // 幂等；对所有由本 source 派生的 token 立即可见。
  void cancel() noexcept { state_->store(true, std::memory_order_release); }

private:
  std::shared_ptr<std::atomic<bool>> state_;
};

} // namespace appfw
