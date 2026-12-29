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

TEST(DetectorChecksTest, PreservesNumbersAndBooleanExpectationsAfterFailure) {
    CoinJoinExplanation trace{};
    DetectorChecks<true> explain{&trace};
    EXPECT_FALSE(explain.equalTo(rules::uniqueMixValue, 2, 1).passed);
    EXPECT_TRUE(explain.isTrue(rules::inputAddressTypes, true).passed);
    EXPECT_FALSE(explain.isFalse(rules::wasabi2Overlap, true).passed);

    ASSERT_EQ(trace.rules.size(), 3u);
    EXPECT_FALSE(trace.rules[0].isBoolean);
    EXPECT_EQ(trace.rules[0].observed, 2);
    EXPECT_EQ(trace.rules[0].threshold, 1);
    EXPECT_TRUE(trace.rules[1].isBoolean);
    EXPECT_EQ(trace.rules[1].threshold, 1);
    EXPECT_TRUE(trace.rules[2].isBoolean);
    EXPECT_EQ(trace.rules[2].observed, 1);
    EXPECT_EQ(trace.rules[2].threshold, 0);
    EXPECT_FALSE(explain.accepted());
}

TEST(DetectorChecksTest, SkipsDependentRulesInOrderOnlyWhenTheCheckFails) {
    CoinJoinExplanation trace{};
    DetectorChecks<true> explain{&trace};
    const auto skipDependentRulesExplainCallback = skipRules(rules::mixValue, rules::changeValues);
    EXPECT_TRUE(explain.equalTo(rules::uniqueMixValue, 1, 1, skipDependentRulesExplainCallback).passed);
    EXPECT_TRUE(trace.skippedRules.empty());

    explain.skip(rules::inputsPerMixOutputMin, rules::inputsPerMixOutputMax, rules::outputCountMax);
    EXPECT_TRUE(explain.accepted());
    EXPECT_FALSE(explain.equalTo(rules::uniqueMixValue, 2, 1, skipDependentRulesExplainCallback).passed);
    ASSERT_EQ(trace.skippedRules.size(), 5u);
    EXPECT_STREQ(trace.skippedRules[0], "inputs_per_mix_output_min");
    EXPECT_STREQ(trace.skippedRules[1], "inputs_per_mix_output_max");
    EXPECT_STREQ(trace.skippedRules[2], "output_count_max");
    EXPECT_STREQ(trace.skippedRules[3], "mix_value");
    EXPECT_STREQ(trace.skippedRules[4], "change_values");
}
}  // namespace
