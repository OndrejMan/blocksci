#include "gtest/gtest.h"

#include <blocksci/chain/coinjoin_degradation.hpp>

#include <limits>

using blocksci::coinjoin::detail::withinConsolidationWindow;

TEST(AnonymityDegradationTest, LaterBlockCanHaveAnEarlierTimestamp) {
    EXPECT_TRUE(withinConsolidationWindow(1000, 880, 1));
    EXPECT_TRUE(withinConsolidationWindow(1000, 1000, 1));
    EXPECT_FALSE(withinConsolidationWindow(1000, 880, 0));
}

TEST(AnonymityDegradationTest, ConsolidationDeadlineIsInclusive) {
    EXPECT_TRUE(withinConsolidationWindow(1000, 1000 + 86400, 1));
    EXPECT_FALSE(withinConsolidationWindow(1000, 1000 + 86401, 1));
}

TEST(AnonymityDegradationTest, DeadlineCanExceedTheBlockTimestampRange) {
    constexpr auto lastTime = std::numeric_limits<std::uint32_t>::max();
    EXPECT_TRUE(withinConsolidationWindow(lastTime - 60, lastTime, 1));
    EXPECT_TRUE(withinConsolidationWindow(1000, lastTime, 50000));
}
