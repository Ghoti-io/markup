/**
 * @file
 *
 * The default allocator, and the accessors that take NULL as it.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <ghoti.io/cutil/allocator.h>
#include <ghoti.io/markup/markup.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>

TEST(Allocator, DefaultIsCutilsDefault) {
  EXPECT_EQ(gmark_allocator_default(), gcu_allocator_default())
      << "the library shares cutil's allocator rather than defining another";
}

TEST(Allocator, DefaultAllocatesAndFrees) {
  const GMARK_Allocator * a = gmark_allocator_default();
  ASSERT_NE(a, nullptr);
  void * p = gcu_allocator_malloc(a, 16);
  ASSERT_NE(p, nullptr);
  gcu_allocator_free(a, p);
}

namespace {

// An allocator that counts what it is asked for and hands every call to the C
// library, so a test can tell whether a call reached it.
struct Counting {
  GMARK_Allocator a;
  int mallocs = 0, callocs = 0, reallocs = 0, frees = 0;
  Counting() {
    a.ctx = this;
    a.malloc_fn = [](void * ctx, size_t n) -> void * {
      static_cast<Counting *>(ctx)->mallocs++;
      return std::malloc(n ? n : 1);
    };
    a.calloc_fn = [](void * ctx, size_t k, size_t n) -> void * {
      static_cast<Counting *>(ctx)->callocs++;
      return std::calloc(k ? k : 1, n ? n : 1);
    };
    a.realloc_fn = [](void * ctx, void * p, size_t n) -> void * {
      static_cast<Counting *>(ctx)->reallocs++;
      return std::realloc(p, n ? n : 1);
    };
    a.free_fn = [](void * ctx, void * p) {
      static_cast<Counting *>(ctx)->frees++;
      std::free(p);
    };
  }
};

} // namespace

// allocator.h: "A NULL `GMARK_Allocator *` anywhere in this library means
// use gmark_allocator_default()".
TEST(Allocator, TheAccessorsTakeNullAsTheDefault) {
  void * p = gmark_allocator_malloc(nullptr, 16);
  ASSERT_NE(p, nullptr);
  p = gmark_allocator_realloc(nullptr, p, 64);
  ASSERT_NE(p, nullptr);
  gmark_allocator_free(nullptr, p);
  unsigned char * z = static_cast<unsigned char *>(gmark_allocator_calloc(nullptr, 4, 8));
  ASSERT_NE(z, nullptr);
  for (int i = 0; i < 32; i++) {
    EXPECT_EQ(z[i], 0) << i;
  }
  gmark_allocator_free(nullptr, z);
}

TEST(Allocator, TheAccessorsCallTheAllocatorTheyAreGiven) {
  Counting c;
  void * p = gmark_allocator_malloc(&c.a, 8);
  p = gmark_allocator_realloc(&c.a, p, 32);
  void * q = gmark_allocator_calloc(&c.a, 2, 4);
  gmark_allocator_free(&c.a, p);
  gmark_allocator_free(&c.a, q);
  EXPECT_EQ(c.mallocs, 1);
  EXPECT_EQ(c.reallocs, 1);
  EXPECT_EQ(c.callocs, 1);
  EXPECT_EQ(c.frees, 2);
}

// "Release an allocation through an allocator ... NULL is ignored": the
// allocator is not called for it.
TEST(Allocator, FreeOfNullCallsNothing) {
  Counting c;
  gmark_allocator_free(&c.a, nullptr);
  gmark_allocator_free(nullptr, nullptr);
  EXPECT_EQ(c.frees, 0);
}

// "NULL on failure (including overflow)", from the default allocator's calloc.
TEST(Allocator, CallocRefusesAProductThatOverflows) {
  EXPECT_EQ(gmark_allocator_calloc(nullptr, SIZE_MAX / 2, 3), nullptr);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
