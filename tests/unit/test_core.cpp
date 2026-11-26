/**
 * @file
 *
 * The result vocabulary and the version.
 *
 * Copyright 2026 by Corey Pennycuff
 */

#include <ghoti.io/markup/markup.h>
#include <gtest/gtest.h>

#include <set>
#include <string>

TEST(Result, ZeroIsSuccess) {
  EXPECT_EQ(GMARK_OK, 0);
}

TEST(Result, EveryCodeHasItsOwnDescription) {
  std::set<std::string> seen;
  for (int i = 0; i < GMARK_RESULT_COUNT; i++) {
    const char * text = gmark_result_string((GMARK_Result)i);
    ASSERT_NE(text, nullptr) << "result " << i;
    EXPECT_STRNE(text, "") << "result " << i;
    EXPECT_STRNE(text, "Unknown error") << "result " << i;
    EXPECT_TRUE(seen.insert(text).second)
        << "result " << i << " repeats \"" << text << "\"";
  }
}

TEST(Result, AValueOutsideTheEnumIsStillDescribed) {
  EXPECT_STREQ(gmark_result_string(GMARK_RESULT_COUNT), "Unknown error");
}

TEST(Version, StringIsTheOneTheBuildGenerated) {
  EXPECT_STREQ(gmark_version_string(), GMARK_VERSION_STRING);
}

TEST(Version, NumberPacksTheThreeComponents) {
  EXPECT_EQ(gmark_version_number(),
      GMARK_MAKE_VERSION(
          GMARK_VERSION_MAJOR, GMARK_VERSION_MINOR, GMARK_VERSION_PATCH));
  EXPECT_EQ(GMARK_MAKE_VERSION(1, 2, 3), 0x010203u);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
