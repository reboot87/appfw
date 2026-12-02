#include <core/service_registry.h>
#include <gtest/gtest.h>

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

TEST(ServiceRegistry, RegisterAndAcquire) {
  core::ServiceRegistry registry;
  registry.registerService<IFoo>("foo", std::make_unique<Foo>());
  ASSERT_TRUE(registry.has("foo"));
  auto* foo = registry.acquire<IFoo>("foo");
  ASSERT_NE(foo, nullptr);
  EXPECT_EQ(foo->value(), 42);
}

TEST(ServiceRegistry, MissingReturnsNull) {
  core::ServiceRegistry registry;
  EXPECT_EQ(registry.acquire<IFoo>("missing"), nullptr);
}

TEST(ServiceRegistry, Release) {
  core::ServiceRegistry registry;
  registry.registerService<IFoo>("foo", std::make_unique<Foo>());
  registry.releaseService("foo");
  EXPECT_FALSE(registry.has("foo"));
}

// 类型不匹配：注册时声明了接口 A，acquire 时用接口 B 去取 → 安全返回 nullptr
// 这修复了之前 shared_ptr<void> + static_cast 导致的 silent UB
TEST(ServiceRegistry, TypeMismatchReturnsNull) {
  core::ServiceRegistry registry;
  registry.registerService<IFoo>("svc", std::make_unique<Foo>());

  // 用错误的接口类型去取 —— 以前会 silent 强转，现在安全返回 nullptr
  auto* bar = registry.acquire<IBar>("svc");
  EXPECT_EQ(bar, nullptr);

  // 原接口类型仍然能正常取到
  auto* foo = registry.acquire<IFoo>("svc");
  ASSERT_NE(foo, nullptr);
  EXPECT_EQ(foo->value(), 42);
}
