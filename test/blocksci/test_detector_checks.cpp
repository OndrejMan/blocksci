#include "gtest/gtest.h"

#include "../../src/heuristics/detector_checks.hpp"

namespace {
using namespace blocksci::heuristics;

TEST(DetectorChecksTest, OnlyFailedBulkChecksStopEvaluation) {
    DetectorChecks<false> bulk{nullptr};
    CoinJoinExplanation trace{};
    DetectorChecks<true> explain{&trace};
    int calls = 0;
    const auto countFailuresExplainCallback = [&](const auto &, const char *name) {
        EXPECT_STREQ(name, "input_count");
        ++calls;
    };

    const auto bulkPass = bulk.atLeast(rules::inputCount, 5, 5, countFailuresExplainCallback);
    EXPECT_TRUE(bulkPass.passed);
    EXPECT_FALSE(bulkPass.shouldStop());
    const auto bulkFail = bulk.atLeast(rules::inputCount, 3, 5, countFailuresExplainCallback);
    EXPECT_FALSE(bulkFail.passed);
    EXPECT_TRUE(bulkFail.shouldStop());

    const auto explainPass = explain.atLeast(rules::inputCount, 5, 5, countFailuresExplainCallback);
    EXPECT_TRUE(explainPass.passed);
    EXPECT_FALSE(explainPass.shouldStop());
    EXPECT_EQ(calls, 0);
    const auto explainFail = explain.atLeast(rules::inputCount, 3, 5, countFailuresExplainCallback);
    EXPECT_FALSE(explainFail.passed);
    EXPECT_FALSE(explainFail.shouldStop());
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(explain.accepted());
}

TEST(DetectorChecksTest, SkipsDependentRulesInOrder) {
    CoinJoinExplanation trace{};
    DetectorChecks<true> explain{&trace};
    explain.skip(rules::inputsPerMixOutputMin, rules::inputsPerMixOutputMax, rules::outputCountMax);
    EXPECT_TRUE(explain.accepted());
    ASSERT_EQ(trace.skippedRules.size(), 3u);
    EXPECT_STREQ(trace.skippedRules[0], "inputs_per_mix_output_min");
    EXPECT_STREQ(trace.skippedRules[1], "inputs_per_mix_output_max");
    EXPECT_STREQ(trace.skippedRules[2], "output_count_max");
}
}  // namespace
