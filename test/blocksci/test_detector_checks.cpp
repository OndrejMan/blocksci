#include "gtest/gtest.h"

#include "../../src/heuristics/detector_checks.hpp"

namespace {
using namespace blocksci::heuristics;

TEST(DetectorChecksTest, OnlyFailedBulkChecksStopEvaluation) {
    DetectorChecks<false> bulk{nullptr};
    CoinJoinExplanation trace{};
    DetectorChecks<true> explain{&trace};

    const auto bulkPass = bulk.atLeast(rules::inputCount, 5, 5);
    EXPECT_TRUE(bulkPass.passed);
    EXPECT_FALSE(bulkPass.shouldStop());
    const auto bulkFail = bulk.atLeast(rules::inputCount, 3, 5);
    EXPECT_FALSE(bulkFail.passed);
    EXPECT_TRUE(bulkFail.shouldStop());

    const auto explainPass = explain.atLeast(rules::inputCount, 5, 5);
    EXPECT_TRUE(explainPass.passed);
    EXPECT_FALSE(explainPass.shouldStop());
    const auto explainFail = explain.atLeast(rules::inputCount, 3, 5);
    EXPECT_FALSE(explainFail.passed);
    EXPECT_FALSE(explainFail.shouldStop());
    EXPECT_FALSE(explain.accepted());
}
}  // namespace
