#include <core/service_registry.h>
#include <gtest/gtest.h>

struct IFoo {
  virtual ~IFoo() = default;
  virtual int value() const = 0;
};
struct Foo : IFoo {
  int value() const override { return 42; }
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
