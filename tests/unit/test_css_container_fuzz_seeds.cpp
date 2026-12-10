/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 *
 * Ghoti.io Markup is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Markup is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * Every tracked seed of the container fuzzer, run through the fuzzer's own properties.
 *
 * tests/fuzz/fuzz_css_container.cpp is a libFuzzer harness and needs clang; the properties it checks - the serialization is a fixed point, the
 * summaries agree with the nodes, a failed allocation is OOM and leaks nothing - do not. This test includes the harness as it is and calls its entry
 * point on every file in tests/fuzz/corpus/css-container, so `make test` (and test-asan, and test-tsan) replays the corpus with no fuzzer built. A reproducer
 * the fuzzer finds is kept there as `reproducer-*.seed` and is replayed here on every run.
 *
 * A harness aborts when a property fails; the handler names the file first.
 */

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../tree_test_support.h"

#define LLVMFuzzerTestOneInput css_container_entry
#include "../fuzz/fuzz_css_container.cpp"
#include "../cpu_time.h"
#undef LLVMFuzzerTestOneInput

namespace {

char g_current[512];

void name_the_input(int) {
  std::fprintf(stderr, "\ntest_css_container_fuzz_seeds: the input being replayed was %s\n", g_current);
  std::fflush(stderr);
  std::signal(SIGABRT, SIG_DFL);
  std::raise(SIGABRT);
}

namespace fs = std::filesystem;

std::vector<std::string> seeds(const std::string & directory) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto & entry : fs::directory_iterator(directory, ec)) {
    const std::string name = entry.path().filename().string();
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".seed") == 0) {
      out.push_back(entry.path().generic_string());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string slurp(const std::string & path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string corpus_dir() {
  std::vector<std::string> candidates;
  if (const char * env = std::getenv("GMARK_FUZZ_CORPUS")) {
    candidates.push_back(env);
  }
  candidates.push_back((fs::path(__FILE__).parent_path().parent_path() / "fuzz" / "corpus").generic_string());
  candidates.push_back("tests/fuzz/corpus");
  candidates.push_back("../tests/fuzz/corpus");
  candidates.push_back("../../tests/fuzz/corpus");
  for (const std::string & c : candidates) {
    std::error_code ec;
    if (fs::is_directory(fs::path(c) / "css-container", ec)) {
      return c;
    }
  }
  return "tests/fuzz/corpus";
}

class CssContainerFuzzSeeds : public ::testing::Test {
 protected:
  void SetUp() override {
    std::signal(SIGABRT, name_the_input);
  }
  void TearDown() override {
    std::signal(SIGABRT, SIG_DFL);
  }
};

TEST_F(CssContainerFuzzSeeds, EverySeedHoldsEveryProperty) {
  const std::string dir = corpus_dir() + "/css-container";
  const auto files = seeds(dir);
  // The floor: tools/css/make-fuzz-container-seeds.py writes about 500: deterministic payloads of the generator.
  constexpr size_t kMinSeeds = 400;
  ASSERT_GE(files.size(), kMinSeeds) << "the seed corpus is missing from " << dir << "; tools/css/make-fuzz-container-seeds.py writes it";
  const double start = test_cpu::seconds();   // processor time, not wall time (cpu_time.h)
  for (const std::string & path : files) {
    std::snprintf(g_current, sizeof g_current, "%s", path.c_str());
    const std::string data = slurp(path);
    css_container_entry(reinterpret_cast<const uint8_t *>(data.data()), data.size());
  }
  const double seconds = test_cpu::seconds() - start;
  RecordProperty("replay_seconds", std::to_string(seconds));
  // A known slow host (an emulator, Valgrind, a sanitizer) multiplies the bound, as the other seed replays do: under Valgrind the replay takes 90 to 155 s of the
  // processor, which a fixed 120 s failed now and then.
  const char * slow_env = std::getenv("GMARK_TEST_SLOWDOWN");
  const double slow = slow_env && std::atof(slow_env) >= 1.0 && std::atof(slow_env) <= 1000.0 ? std::atof(slow_env) : 1.0;
  EXPECT_LT(seconds, 60.0 * slow) << files.size() << " seeds took " << seconds << " s";
}

} // namespace
