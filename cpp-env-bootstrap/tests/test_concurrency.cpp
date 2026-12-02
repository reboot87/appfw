#include <foundation/cancellation_token.h>
#include <foundation/task_queue.h>
#include <foundation/thread_pool.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

// ===== CancellationToken =====
TEST(CancellationToken, DefaultTokenNeverCancels) {
  appfw::CancellationToken t;
  EXPECT_FALSE(t.isCanceled());
}

TEST(CancellationToken, CancelIsVisibleToAllTokens) {
  appfw::CancellationTokenSource src;
  auto t1 = src.token();
  auto t2 = src.token();
  EXPECT_FALSE(t1.isCanceled());
  src.cancel();
  EXPECT_TRUE(t1.isCanceled());
  EXPECT_TRUE(t2.isCanceled());
}

TEST(CancellationToken, CancelVisibleAcrossThreads) {
  appfw::CancellationTokenSource src;
  auto token = src.token();
  std::atomic<bool> observed{false};
  std::thread th([&] {
    while (!token.isCanceled()) std::this_thread::yield();
    observed = true;
  });
  std::this_thread::sleep_for(20ms);
  src.cancel();
  th.join();
  EXPECT_TRUE(observed.load());
}

// ===== ThreadPool =====
TEST(ThreadPool, SubmitReturnsResults) {
  appfw::ThreadPool pool(4);
  std::vector<std::future<int>> futures;
  for (int i = 0; i < 50; ++i) futures.push_back(pool.submit([i] { return i * i; }));
  for (int i = 0; i < 50; ++i) EXPECT_EQ(futures[i].get(), i * i);
}

TEST(ThreadPool, ExceptionPropagatesThroughFuture) {
  appfw::ThreadPool pool(1);
  auto f = pool.submit([]() -> int { throw std::runtime_error("boom"); });
  EXPECT_THROW(f.get(), std::runtime_error);
}

TEST(ThreadPool, DestructorRunsRemainingTasks) {
  std::atomic<int> count{0};
  {
    appfw::ThreadPool pool(2);
    for (int i = 0; i < 20; ++i) pool.submit([&] { ++count; });
  }
  EXPECT_EQ(count.load(), 20);
}

// ===== TaskQueue =====
TEST(TaskQueue, PushPopInOrder) {
  appfw::TaskQueue<int> q;
  q.push(1);
  q.push(2);
  EXPECT_EQ(q.pop(), 1);
  EXPECT_EQ(q.pop(), 2);
}

TEST(TaskQueue, PopForTimesOutWhenEmpty) {
  appfw::TaskQueue<int> q;
  EXPECT_EQ(q.popFor(20ms), std::nullopt);
}

TEST(TaskQueue, CloseWakesBlockedPop) {
  appfw::TaskQueue<int> q;
  std::thread consumer([&] { EXPECT_EQ(q.pop(), std::nullopt); });
  std::this_thread::sleep_for(20ms);
  q.close();
  consumer.join();
}

TEST(TaskQueue, PushAfterCloseFails) {
  appfw::TaskQueue<int> q;
  q.close();
  EXPECT_FALSE(q.push(1));
  EXPECT_TRUE(q.closed());
}
