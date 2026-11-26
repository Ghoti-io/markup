/**
 * @file
 *
 * The default allocator.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <ghoti.io/cutil/allocator.h>
#include <ghoti.io/markup/markup.h>
#include <gtest/gtest.h>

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

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
