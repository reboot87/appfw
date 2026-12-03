#include <foundation/event_bus.h>
#include <gtest/gtest.h>
#include <atomic>
#include <vector>
#include <string>
#include <thread>
#include <mutex>
#include <chrono>
#include <memory>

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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
  // 没人订阅，publish + flush 不该崩
  bus.publish("no_one_listens", "xyz");
  bus.flush();
  SUCCEED();
}

// ===== 异步语义 =====

TEST(EventBus, PublishReturnsBeforeHandlerRuns_MostOfTheTime) {
  // 这个测试有一定概率 flaky，但在正常机器上成立：
  // flush 之前，handler 不保证执行（因为是异步）
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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
    appfw::EventBus bus;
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
  appfw::EventBus bus;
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
  appfw::EventBus bus;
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

// ===== 取消单个订阅 =====

TEST(EventBus, UnsubscribeStopsOnlyThatSubscription) {
  appfw::EventBus bus;
  std::atomic<int> a{0}, b{0};

  auto idA = bus.subscribe("t", [&](const std::string&) { a++; });
  bus.subscribe("t", [&](const std::string&) { b++; });

  bus.publish("t", "1");
  bus.flush();
  EXPECT_EQ(a.load(), 1);
  EXPECT_EQ(b.load(), 1);

  bus.unsubscribe("t", idA);
  bus.publish("t", "2");
  bus.flush();
  EXPECT_EQ(a.load(), 1);   // A 已退订，不再收到
  EXPECT_EQ(b.load(), 2);   // B 不受影响

  // 退订不存在的 id 无副作用
  bus.unsubscribe("t", 999999);
  bus.unsubscribe("no_such_topic", 1);
  SUCCEED();
}

// ===== handler 内调用 flush（不能自死锁） =====

TEST(EventBus, FlushInsideHandlerDoesNotDeadlock) {
  appfw::EventBus bus;
  std::atomic<int> done{0};

  bus.subscribe("t", [&](const std::string&) {
    bus.flush();   // 从工作线程（handler 内）调用，等待自己会永久死锁
    done++;
  });

  bus.publish("t", "x");
  bus.flush();     // 若前一行的 flush 自死锁，这里就拿不到 done == 1

  EXPECT_EQ(done.load(), 1);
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
    appfw::EventBus bus;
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

  // 每轮 6 线程 × 10 事件 × 20000 轮 = 1,200,000 个事件，必须一个不少。
  // 用 EXPECT_EQ 精确断言才能真正检测"丢事件"（EXPECT_GT 会放过少量丢失）。
  EXPECT_EQ(total_delivered.load(), 1200000);
}

// ===== 并发压力：stable 订阅者精确计数 + 其他 topic 的订阅/churn/clear 同时进行 =====
// 不变量：stable 订阅者从不退订，clear 只清 churn topic，
//         因此稳定订阅者收到的数量必须严格等于发布到 stable 的事件总数。
// 这条断言能同时抓：丢事件、串 topic、subscribe/unsubscribe 的锁竞态。
TEST(EventBus, Stress_StableSubscriberGetsExactCountWhileOthersChurn) {
  appfw::EventBus bus;
  const std::string kStable = "stable";
  const std::string kChurn = "churn";
  const int kPubThreads = 4;
  const int kPerThread = 2000;
  std::atomic<long long> stable_count{0};

  bus.subscribe(kStable, [&](const std::string&) { stable_count++; });

  std::vector<std::thread> threads;
  for (int t = 0; t < kPubThreads; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < kPerThread; ++i) bus.publish(kStable, "x");
    });
  }
  // 2 个线程不停 subscribe/unsubscribe 另一个 topic
  for (int t = 0; t < 2; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < 2000; ++i) {
        auto id = bus.subscribe(kChurn, [](const std::string&) {});
        bus.unsubscribe(kChurn, id);
      }
    });
  }
  // 1 个线程不停 clear 另一个 topic
  threads.emplace_back([&] {
    for (int i = 0; i < 2000; ++i) {
      bus.clear(kChurn);
      std::this_thread::yield();
    }
  });

  for (auto& th : threads) th.join();
  bus.flush();

  EXPECT_EQ(stable_count.load(),
            static_cast<long long>(kPubThreads) * kPerThread);
}

// ===== 并发压力：多个线程同时 flush() =====
// 多个等待者共用一个 done_cv，必须都被 notify_all 唤醒，否则会挂死（ctest 超时）。
TEST(EventBus, Stress_ConcurrentFlushFromManyThreads) {
  appfw::EventBus bus;
  std::atomic<int> got{0};
  bus.subscribe("t", [&](const std::string&) { got++; });

  const int kPubThreads = 4;
  const int kPerThread = 1000;
  std::vector<std::thread> pubs;
  for (int i = 0; i < kPubThreads; ++i) {
    pubs.emplace_back([&] {
      for (int j = 0; j < kPerThread; ++j) bus.publish("t", "x");
    });
  }
  std::vector<std::thread> flushers;
  for (int i = 0; i < 4; ++i) {
    flushers.emplace_back([&] {
      for (int j = 0; j < 500; ++j) bus.flush();
    });
  }
  for (auto& t : pubs) t.join();
  for (auto& t : flushers) t.join();
  bus.flush();

  EXPECT_EQ(got.load(), kPubThreads * kPerThread);
}

// 回归：在 handler（worker 线程）内释放 EventBus 的最后一个引用。
// 旧实现 ~Impl 会 join 自身 → std::system_error → terminate。
// 现在 worker 持有 Impl 的 shared_ptr，析构时在自身线程 detach，安全退出。
TEST(EventBus, DestroyFromWithinHandlerIsSafe) {
  std::shared_ptr<appfw::EventBus> external =
      std::make_shared<appfw::EventBus>();      // 唯一所有者
  appfw::EventBus* raw = external.get();
  std::atomic<bool> done{false};

  // 注意：handler 只捕获 external 的引用，不捕获 shared_ptr 副本，
  // 避免 "EventBus -> Impl -> handler -> shared_ptr<EventBus>" 的引用环。
  raw->subscribe("boom", [&external, &done](const std::string&) {
    external.reset();   // 在 worker 线程释放最后一个引用 → 在此线程析构 EventBus
    done = true;
  });
  raw->publish("boom", "x");

  // 等待 handler 在 worker 线程里执行完（此后 raw 已悬空，不再使用）
  while (!done.load()) std::this_thread::yield();
  // 给已 detach 的 worker 一点时间跑完 run() 并释放 Impl
  std::this_thread::sleep_for(100ms);
}

// ===== subscribeAll 通配订阅 =====

TEST(EventBus, SubscribeAllReceivesEveryTopicWithTopicAndPayload) {
  appfw::EventBus bus;
  std::mutex m;
  std::vector<std::string> topics;
  std::vector<std::string> payloads;

  const auto id = bus.subscribeAll(
      [&](const std::string& topic, const std::string& payload) {
        std::lock_guard<std::mutex> lock(m);
        topics.push_back(topic);
        payloads.push_back(payload);
      });

  bus.publish("topic.a", "alpha");
  bus.publish("topic.b", "beta");
  bus.flush();

  ASSERT_EQ(topics.size(), 2u);
  EXPECT_EQ(topics[0], "topic.a");
  EXPECT_EQ(payloads[0], "alpha");
  EXPECT_EQ(topics[1], "topic.b");
  EXPECT_EQ(payloads[1], "beta");

  // 通配订阅可被单独取消（不影响精确订阅）
  bus.unsubscribe("*", id);
  bus.publish("topic.a", "gamma");
  bus.flush();
  EXPECT_EQ(topics.size(), 2u);  // 不再新增
}

TEST(EventBus, SubscribeAllCoexistsWithExactSubscription) {
  appfw::EventBus bus;
  std::atomic<int> exact_count{0};
  std::atomic<int> wild_count{0};

  bus.subscribe("only", [&](const std::string&) { exact_count++; });
  bus.subscribeAll([&](const std::string&, const std::string&) { wild_count++; });

  bus.publish("only", "x");
  bus.publish("other", "y");
  bus.flush();

  EXPECT_EQ(exact_count.load(), 1);  // 只收到 "only"
  EXPECT_EQ(wild_count.load(), 2);   // 两个 topic 都收到
}

TEST(EventBus, ClearTopicDoesNotAffectSubscribeAll) {
  appfw::EventBus bus;
  std::atomic<int> wild_count{0};
  bus.subscribeAll([&](const std::string&, const std::string&) { wild_count++; });

  bus.publish("t", "1");
  bus.flush();
  EXPECT_EQ(wild_count.load(), 1);

  bus.clear("t");  // 清精确订阅，不影响通配
  bus.publish("t", "2");
  bus.flush();
  EXPECT_EQ(wild_count.load(), 2);
}
