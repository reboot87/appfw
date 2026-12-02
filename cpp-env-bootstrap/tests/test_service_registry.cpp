#include <foundation/service_registry.h>
#include <gtest/gtest.h>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

// ===== 基本类型 =====
namespace {

struct IFoo {
  virtual ~IFoo() = default;
  virtual int value() const = 0;
};
struct Foo : IFoo {
  int value() const override { return 42; }
};

struct IBar {
  virtual ~IBar() = default;
  virtual const char* name() const = 0;
};
struct Bar : IBar {
  const char* name() const override { return "bar"; }
};

} // namespace

// ===== 基本行为 =====
TEST(ServiceRegistry, RegisterAndGet) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<Foo>());

  EXPECT_TRUE(registry.hasService<IFoo>());
  auto* foo = registry.getService<IFoo>();
  ASSERT_NE(foo, nullptr);
  EXPECT_EQ(foo->value(), 42);
}

TEST(ServiceRegistry, MissingReturnsNull) {
  appfw::ServiceRegistry registry;
  EXPECT_FALSE(registry.hasService<IFoo>());
  EXPECT_EQ(registry.getService<IFoo>(), nullptr);
  EXPECT_EQ(registry.getServiceShared<IFoo>(), nullptr);
}

TEST(ServiceRegistry, EmplaceService) {
  appfw::ServiceRegistry registry;
  registry.emplaceService<Foo>();
  auto* foo = registry.getService<Foo>();
  ASSERT_NE(foo, nullptr);
  EXPECT_EQ(foo->value(), 42);
}

TEST(ServiceRegistry, RemoveService) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<Foo>());
  ASSERT_TRUE(registry.hasService<IFoo>());

  registry.removeService<IFoo>();
  EXPECT_FALSE(registry.hasService<IFoo>());
  EXPECT_EQ(registry.getService<IFoo>(), nullptr);
}

// 按类型索引：注册 IFoo 后按 IBar 取不到（类型键不同）
TEST(ServiceRegistry, TypeIsTheKey_DifferentInterfaceNotFound) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<Foo>());

  EXPECT_TRUE(registry.hasService<IFoo>());
  EXPECT_FALSE(registry.hasService<IBar>());
  EXPECT_EQ(registry.getService<IBar>(), nullptr);
}

// 同名/同类型可并存不同接口，各自独立
TEST(ServiceRegistry, MultipleInterfacesCoexist) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<Foo>());
  registry.registerService<IBar>(std::make_shared<Bar>());

  EXPECT_EQ(registry.getService<IFoo>()->value(), 42);
  EXPECT_STREQ(registry.getService<IBar>()->name(), "bar");
}

// ===== 指针偏移：多继承 =====
// 现在偏移由 shared_ptr<Derived> -> shared_ptr<Interface> 的标准转换完成，
// registerService 只接收已正确指向接口子对象的 shared_ptr<T>。
namespace {
struct IA {
  virtual ~IA() = default;
  virtual int fa() const { return 1; }
};
struct IB {
  virtual ~IB() = default;
  virtual int fb() const = 0;
};
struct MultiImpl : IA, IB {
  int fb() const override { return 42; }
};
} // namespace

TEST(ServiceRegistry, MultipleInheritanceAdjustedPointer) {
  appfw::ServiceRegistry registry;
  std::shared_ptr<IB> iface = std::make_shared<MultiImpl>();  // 转换时标准库做偏移
  registry.registerService<IB>(iface);

  auto* b = registry.getService<IB>();
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->fb(), 42);

  auto shared = registry.getServiceShared<IB>();
  ASSERT_NE(shared, nullptr);
  EXPECT_EQ(shared->fb(), 42);
}

// ===== 指针偏移：虚继承 =====
namespace {
struct IVA {
  virtual ~IVA() = default;
  virtual int va() const { return 1; }
};
struct IVB {
  virtual ~IVB() = default;
  virtual int vb() const = 0;
};
struct VirtualImpl : virtual IVA, virtual IVB {
  int vb() const override { return 77; }
};
} // namespace

TEST(ServiceRegistry, VirtualInheritanceOffset) {
  appfw::ServiceRegistry registry;
  std::shared_ptr<IVB> iface = std::make_shared<VirtualImpl>();
  registry.registerService<IVB>(iface);

  auto* b = registry.getService<IVB>();
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->vb(), 77);

  auto sb = registry.getServiceShared<IVB>();
  ASSERT_NE(sb, nullptr);
  EXPECT_EQ(sb->vb(), 77);
}

// ===== 指针偏移：深层 + 多基 =====
namespace {
struct L1 {
  virtual ~L1() = default;
  virtual int l1() const { return 1; }
};
struct L2 : L1 {
  int l1() const override { return 2; }
};
struct L3 : L2, IVB {
  int vb() const override { return 88; }
};
} // namespace

TEST(ServiceRegistry, DeepHierarchyOffset) {
  appfw::ServiceRegistry registry;

  std::shared_ptr<L1> p = std::make_shared<L3>();
  registry.registerService<L1>(p);
  ASSERT_NE(registry.getService<L1>(), nullptr);
  EXPECT_EQ(registry.getService<L1>()->l1(), 2);

  std::shared_ptr<IVB> q = std::make_shared<L3>();
  registry.registerService<IVB>(q);
  ASSERT_NE(registry.getService<IVB>(), nullptr);
  EXPECT_EQ(registry.getService<IVB>()->vb(), 88);
}

// ===== acquireShared 语义：共享所有权保持存活 =====
TEST(ServiceRegistry, GetServiceSharedKeepsObjectAliveAfterRemove) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<Foo>());

  auto shared = registry.getServiceShared<IFoo>();
  ASSERT_NE(shared, nullptr);

  registry.removeService<IFoo>();
  EXPECT_EQ(registry.getService<IFoo>(), nullptr);   // 注册表里已取不到

  // 但调用方持有 shared_ptr，对象依然有效
  EXPECT_EQ(shared->value(), 42);
}

// ===== 持锁析构：旧服务在锁外析构（重入注册表不死锁）=====
namespace {
struct ReentrantDtorService : IFoo {
  appfw::ServiceRegistry* registry;
  explicit ReentrantDtorService(appfw::ServiceRegistry* r) : registry(r) {}
  ~ReentrantDtorService() override {
    if (registry) registry->hasService<IFoo>();  // 若在锁内析构会死锁
  }
  int value() const override { return 7; }
};
} // namespace

TEST(ServiceRegistry, ReplacingServiceDestroysOldOutsideLock) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<ReentrantDtorService>(&registry));
  registry.registerService<IFoo>(std::make_shared<Foo>());  // 覆盖，旧对象锁外析构

  auto* f = registry.getService<IFoo>();
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(f->value(), 42);
}

TEST(ServiceRegistry, RemoveServiceDestroysOutsideLock) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<ReentrantDtorService>(&registry));
  registry.removeService<IFoo>();   // 旧对象锁外析构
  EXPECT_FALSE(registry.hasService<IFoo>());
}

// ===== 并发压力（无 ASan/TSan 环境，靠不变量 + ctest 超时抓崩溃/死锁）=====
TEST(ServiceRegistry, Stress_ConcurrentRegisterAndGetSameType) {
  appfw::ServiceRegistry registry;
  const int kThreads = 8;
  const int kIters = 3000;
  std::atomic<int> failures{0};

  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < kIters; ++i) {
        registry.registerService<IFoo>(std::make_shared<Foo>());
        // 并发覆盖会销毁旧对象，裸指针会悬空 —— 必须用 shared 持有再解引用
        auto sp = registry.getServiceShared<IFoo>();
        if (sp && sp->value() != 42) failures++;
      }
    });
  }
  for (auto& th : threads) th.join();

  EXPECT_EQ(failures.load(), 0);
}

TEST(ServiceRegistry, Stress_SharedLifetimeUnderOverwriteAndRemove) {
  appfw::ServiceRegistry registry;
  registry.registerService<IFoo>(std::make_shared<Foo>());  // 预先存在
  const int kIters = 3000;
  std::atomic<int> bad_shared{0};

  std::thread writer([&] {
    for (int i = 0; i < kIters; ++i) {
      registry.registerService<IFoo>(std::make_shared<Foo>());
      if (i % 3 == 0) registry.removeService<IFoo>();
    }
  });
  std::thread reader([&] {
    for (int i = 0; i < kIters; ++i) {
      auto sp = registry.getServiceShared<IFoo>();
      // sp 持有所有权，即时 writer 并发覆盖/移除，对象也不析构
      if (sp && sp->value() != 42) bad_shared++;
    }
  });

  writer.join();
  reader.join();
  registry.removeService<IFoo>();

  EXPECT_EQ(bad_shared.load(), 0);
}
