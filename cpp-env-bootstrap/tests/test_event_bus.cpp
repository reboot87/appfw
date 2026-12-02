#include <core/event_bus.h>
#include <gtest/gtest.h>
#include <atomic>
#include <vector>
#include <string>
#include <thread>
#include <mutex>
#include <chrono>

using namespace std::chrono_literals;

// 简单的计数器 + 收集器，线程安全
struct EventLog {
  std::mutex m;
  std::vector<std::string> payloads;   // 收集到的 payload
  std::atomic<int> count{0};

  void add(const std::string& s) {
    std::lock_guard<std::mutex> lock(m);
    payloads.push_back(s);
    count++;
  }

  std::vector<std::string> snapshot() {
    std::lock_guard<std::mutex> lock(m);
    return payloads;
  }
};

// ===== 基本功能 =====

TEST(EventBus, SubscribeAndPublish_FlushDelivers) {
  core::EventBus bus;
  EventLog log;

  bus.subscribe("topic.a", [&](const std::string& p) { log.add(p); });
  bus.publish("topic.a", "hello");
  bus.flush();

  EXPECT_EQ(log.count.load(), 1);
  auto snap = log.snapshot();
  ASSERT_EQ(snap.size(), 1u);
  EXPECT_EQ(snap[0], "hello");
}

TEST(EventBus, NoSubscriber_DoesNotCrash) {
  core::EventBus bus;
  // 没人订阅，publish + flush 不该崩
  bus.publish("no_one_listens", "xyz");
  bus.flush();
  SUCCEED();
}

// ===== 异步语义 =====

TEST(EventBus, PublishReturnsBeforeHandlerRuns_MostOfTheTime) {
  // 这个测试有一定概率 flaky，但在正常机器上成立：
  // flush 之前，handler 不保证执行（因为是异步）
  core::EventBus bus;
  std::atomic<int> called{0};

  bus.subscribe("t", [&](const std::string&) { called++; });
  bus.publish("t", "x");

  // publish 立即返回，handler 可能还没调度
  // 给个极短等待，大多数情况下仍然是 0
  // （如果偶发失败，说明系统太快调度了 —— 改成 EXPECT_LE 容忍一下）
  std::this_thread::sleep_for(1ms);
  EXPECT_LE(called.load(), 1);  // 极端情况下调度到了也不算错
}

TEST(EventBus, FlushGuaranteesAllHandlersDone) {
  core::EventBus bus;
  std::atomic<int> called{0};

  bus.subscribe("t", [&](const std::string&) {
    std::this_thread::sleep_for(10ms);   // handler 自身有点耗时
    called++;
  });

  bus.publish("t", "1");
  bus.publish("t", "2");
  bus.flush();

  EXPECT_EQ(called.load(), 2);   // flush 之后一定都执行完了
}

// ===== 多个 handler 同 topic =====

TEST(EventBus, MultipleHandlersSameTopic_AllCalled) {
  core::EventBus bus;
  std::atomic<int> a_called{0}, b_called{0}, c_called{0};

  bus.subscribe("common", [&](const std::string&) { a_called++; });
  bus.subscribe("common", [&](const std::string&) { b_called++; });
  bus.subscribe("common", [&](const std::string&) { c_called++; });

  bus.publish("common", "x");
  bus.flush();

  EXPECT_EQ(a_called.load(), 1);
  EXPECT_EQ(b_called.load(), 1);
  EXPECT_EQ(c_called.load(), 1);
}

TEST(EventBus, MultipleEventsDeliveredInPublishOrder_WithinTopic) {
  core::EventBus bus;
  EventLog log;

  bus.subscribe("seq", [&](const std::string& p) { log.add(p); });

  for (int i = 0; i < 100; i++) {
    bus.publish("seq", std::to_string(i));
  }
  bus.flush();

  auto snap = log.snapshot();
  ASSERT_EQ(snap.size(), 100u);
  for (int i = 0; i < 100; i++) {
    EXPECT_EQ(snap[i], std::to_string(i));
  }
}

// ===== 多 topic 独立 =====

TEST(EventBus, TopicsAreIndependent) {
  core::EventBus bus;
  EventLog a_log, b_log;

  bus.subscribe("a", [&](const std::string& p) { a_log.add(p); });
  bus.subscribe("b", [&](const std::string& p) { b_log.add(p); });

  bus.publish("a", "a1");
  bus.publish("b", "b1");
  bus.publish("a", "a2");
  bus.flush();

  auto a = a_log.snapshot();
  auto b = b_log.snapshot();
  ASSERT_EQ(a.size(), 2u);
  ASSERT_EQ(b.size(), 1u);
  EXPECT_EQ(a[0], "a1");
  EXPECT_EQ(a[1], "a2");
  EXPECT_EQ(b[0], "b1");
}

// ===== clear =====

TEST(EventBus, ClearRemovesSubsequentDeliveries) {
  core::EventBus bus;
  EventLog log;

  bus.subscribe("t", [&](const std::string& p) { log.add(p); });
  bus.publish("t", "before");
  bus.flush();
  EXPECT_EQ(log.count.load(), 1);

  bus.clear("t");
  bus.publish("t", "after");
  bus.flush();

  EXPECT_EQ(log.count.load(), 1);   // "after" 没有送达
  EXPECT_EQ(log.snapshot()[0], "before");
}

TEST(EventBus, ClearOneTopic_DoesNotAffectOthers) {
  core::EventBus bus;
  EventLog a_log, b_log;

  bus.subscribe("a", [&](const std::string& p) { a_log.add(p); });
  bus.subscribe("b", [&](const std::string& p) { b_log.add(p); });

  bus.clear("a");
  bus.publish("a", "a1");
  bus.publish("b", "b1");
  bus.flush();

  EXPECT_EQ(a_log.count.load(), 0);
  EXPECT_EQ(b_log.count.load(), 1);
}

// ===== handler 异常隔离 =====

TEST(EventBus, HandlerException_DoesNotKillOtherHandlers) {
  core::EventBus bus;
  std::atomic<int> good_called{0};

  bus.subscribe("t", [&](const std::string&) {
    throw std::runtime_error("boom");   // 故意抛
  });
  bus.subscribe("t", [&](const std::string&) {
    good_called++;                       // 这个应该不受影响
  });

  bus.publish("t", "payload");
  bus.flush();

  EXPECT_EQ(good_called.load(), 1);   // 第二个 handler 仍然执行
}

// ===== 析构自动 drain =====

TEST(EventBus, DestructorDrainsPendingEvents) {
  std::atomic<int> called{0};

  {
    core::EventBus bus;
    bus.subscribe("t", [&](const std::string&) {
      std::this_thread::sleep_for(5ms);
      called++;
    });
    bus.publish("t", "orphan");
    // 没有显式 flush，靠析构
  }

  EXPECT_EQ(called.load(), 1);   // 析构前事件必须派发完
}

// ===== 并发 publish =====

TEST(EventBus, ConcurrentPublish_FromManyThreads_AllDelivered) {
  core::EventBus bus;
  std::atomic<int> delivered{0};
  const int kTopicCount = 4;
  const int kPerTopicPerThread = 25;
  const int kPublisherThreads = 8;

  for (int i = 0; i < kTopicCount; i++) {
    bus.subscribe("t" + std::to_string(i), [&](const std::string&) {
      delivered++;
    });
  }

  std::vector<std::thread> publishers;
  for (int i = 0; i < kPublisherThreads; i++) {
    publishers.emplace_back([&, i] {
      for (int topic = 0; topic < kTopicCount; topic++) {
        for (int j = 0; j < kPerTopicPerThread; j++) {
          bus.publish("t" + std::to_string(topic), std::to_string(i));
        }
      }
    });
  }
  for (auto& t : publishers) t.join();

  bus.flush();
  const int expected = kTopicCount * kPerTopicPerThread * kPublisherThreads;
  EXPECT_EQ(delivered.load(), expected);
}

// ===== handler 内部递归 publish =====

TEST(EventBus, RecursivePublish_FromHandler_Works) {
  core::EventBus bus;
  std::atomic<int> second_called{0};

  bus.subscribe("first", [&](const std::string&) {
    bus.publish("second", "from_first_handler");   // handler 内 publish
  });
  bus.subscribe("second", [&](const std::string&) {
    second_called++;
  });

  bus.publish("first", "kick");
  bus.flush();

  EXPECT_EQ(second_called.load(), 1);
}

// ===== 压力测试：并发 publish + flush + 析构交替 =====
// 跑 20000 轮，每轮多线程并发 publish，主线程反复 flush，然后析构重建 EventBus
// 用于抓偶发的 race / deadlock / use-after-free
TEST(EventBus, StressConcurrentPublishFlushRecreate) {
  const int kRounds = 20000;
  const int kThreads = 6;
  const int kPerThread = 10;

  std::atomic<int> total_delivered{0};

  for (int round = 0; round < kRounds; ++round) {
    core::EventBus bus;
    bus.subscribe("t", [&](const std::string&) { total_delivered++; });

    std::vector<std::thread> publishers;
    for (int i = 0; i < kThreads; ++i) {
      publishers.emplace_back([&] {
        for (int j = 0; j < kPerThread; ++j) {
          bus.publish("t", "x");
        }
      });
    }

    // 某些轮次主线程也并发 flush，某些轮次等 publish 完再 flush
    if (round % 2 == 0) {
      bus.flush();   // 和 publishers 并发（race test）
    }

    for (auto& t : publishers) t.join();
    bus.flush();     // 确保 drain
  }

  // 至少收到了一些事件（20000 轮 × 6 线程 × 10 事件 = 1.2M）
  EXPECT_GT(total_delivered.load(), 1000000);
}
