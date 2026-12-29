#include "gtest/gtest.h"
#include "coinjoin_test_utils.hpp"

#include <blocksci/chain/transaction.hpp>
#include <blocksci/core/inout.hpp>
#include <blocksci/core/raw_transaction.hpp>
#include <blocksci/heuristics/tx_identification.hpp>

#include "../../src/internal/data_access.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <stdexcept>

namespace {

constexpr uint16_t participantCount = 20;
constexpr int64_t wasabi2Denomination = 10'000'000;

// This transaction deliberately satisfies the broad JoinMarket shape while
// satisfying every Wasabi 2 invariant by default: 20 ordered, unique P2WPKH
// inputs and 20 ordered, unique equal-valued Wasabi 2-denomination outputs.
class SyntheticWasabi2JoinMarketOverlap {
    alignas(std::max_align_t)
        std::array<std::byte, sizeof(blocksci::RawTransaction) + 2 * participantCount * sizeof(blocksci::Inout)>
            storage{};
    std::array<uint16_t, participantCount> spentOutputNums{};
    std::array<uint32_t, participantCount> sequenceNums{};
    int32_t version = 1;
    blocksci::uint256 hash;
    blocksci::DataAccess access;
    blocksci::RawTransaction *rawTx;
    blocksci::TxData data;

public:
    blocksci::Transaction transaction;

    explicit SyntheticWasabi2JoinMarketOverlap(
        blocksci::AddressType::Enum inputType = blocksci::AddressType::WITNESS_PUBKEYHASH,
        blocksci::AddressType::Enum outputType = blocksci::AddressType::WITNESS_PUBKEYHASH,
        uint16_t uniqueOutputs = participantCount)
        : rawTx(new (storage.data()) blocksci::RawTransaction(0, 0, 0, participantCount, participantCount)),
          data{rawTx, &version, &hash, spentOutputNums.data(), sequenceNums.data()},
          // At this height Wasabi 2's production minimum is 20 inputs.
          transaction(data, 0, 900'000, 1, access) {
        auto *inouts = reinterpret_cast<blocksci::Inout *>(rawTx + 1);
        for (uint16_t index = 0; index < participantCount; ++index) {
            new (&inouts[index]) blocksci::Inout(
                0, index, inputType, wasabi2Denomination);
            new (&inouts[participantCount + index]) blocksci::Inout(
                0, participantCount + index % uniqueOutputs, outputType, wasabi2Denomination);
        }
    }

    void setInputType(uint16_t index, blocksci::AddressType::Enum type) {
        auto *inputs = reinterpret_cast<blocksci::Inout *>(rawTx + 1);
        new (&inputs[index]) blocksci::Inout(0, index, type, wasabi2Denomination);
    }

    void setOutput(uint16_t index, blocksci::AddressType::Enum type, int64_t value) {
        auto *outputs = reinterpret_cast<blocksci::Inout *>(rawTx + 1) + participantCount;
        new (&outputs[index]) blocksci::Inout(0, participantCount + index, type, value);
    }
};

}  // namespace

TEST(Wasabi2CoinJoinTest, AcceptsTaprootAndStillRejectsP2WSH) {
    using blocksci::AddressType;
    SyntheticWasabi2JoinMarketOverlap taproot(AddressType::WITNESS_TAPROOT, AddressType::WITNESS_TAPROOT);
    SyntheticWasabi2JoinMarketOverlap p2wshInput(AddressType::WITNESS_SCRIPTHASH, AddressType::WITNESS_TAPROOT);
    SyntheticWasabi2JoinMarketOverlap p2wshOutput(AddressType::WITNESS_TAPROOT, AddressType::WITNESS_SCRIPTHASH);
    SyntheticWasabi2JoinMarketOverlap reused(AddressType::WITNESS_PUBKEYHASH, AddressType::WITNESS_TAPROOT, 4);

    EXPECT_TRUE(blocksci::heuristics::isWasabi2CoinJoin(taproot.transaction));
    EXPECT_FALSE(blocksci::heuristics::isWasabi2CoinJoin(p2wshInput.transaction));
    EXPECT_FALSE(blocksci::heuristics::isWasabi2CoinJoin(p2wshOutput.transaction));
    EXPECT_FALSE(blocksci::heuristics::isWasabi2CoinJoin(reused.transaction));
}

TEST(Wasabi2CoinJoinTest, ExplanationUsesActualTypesAndMinimum) {
    using namespace blocksci;
    SyntheticWasabi2JoinMarketOverlap good;
    const auto pass = heuristics::explainWasabi2(good.transaction);
    EXPECT_TRUE(pass.isCoinjoin);
    EXPECT_EQ(pass.isCoinjoin, heuristics::isWasabi2CoinJoin(good.transaction));
    for (const auto &rule : pass.rules) {
        EXPECT_TRUE(rule.passed) << rule.name;
    }

    const auto highMinimum = heuristics::explainWasabi2(good.transaction, 50);
    const auto minimumFailures = failedRules(highMinimum);
    ASSERT_EQ(minimumFailures.size(), 1u);
    EXPECT_FALSE(highMinimum.isCoinjoin);
    EXPECT_STREQ(minimumFailures.front().name, "input_count");
    EXPECT_EQ(minimumFailures.front().threshold, 50);
    EXPECT_EQ(minimumFailures.front().observed, participantCount);

    for (const auto type : {AddressType::PUBKEYHASH, AddressType::SCRIPTHASH, AddressType::WITNESS_SCRIPTHASH}) {
        SyntheticWasabi2JoinMarketOverlap bad;
        bad.setOutput(3, type, wasabi2Denomination);
        const auto rejected = heuristics::explainWasabi2(bad.transaction);
        EXPECT_FALSE(rejected.isCoinjoin);
        EXPECT_EQ(rejected.isCoinjoin, heuristics::isWasabi2CoinJoin(bad.transaction));
        const auto failures = failedRules(rejected);
        ASSERT_EQ(failures.size(), 1u);
        EXPECT_STREQ(failures.front().name, "output_address_types");
        ASSERT_EQ(rejected.violations.size(), 1u);
        EXPECT_EQ(rejected.violations.front().index, 3u);
    }
}

TEST(Wasabi2CoinJoinTest, ExplainsIndependentFailuresInDetectorOrder) {
    using namespace blocksci;
    SyntheticWasabi2JoinMarketOverlap round(AddressType::PUBKEYHASH);
    for (uint16_t i = 0; i < 6; ++i) {
        round.setOutput(i, AddressType::SCRIPTHASH, wasabi2Denomination - 1);
    }
    const auto trace = heuristics::explainWasabi2(round.transaction, 50);
    EXPECT_FALSE(trace.isCoinjoin);
    EXPECT_EQ(trace.isCoinjoin, heuristics::isWasabi2CoinJoin(round.transaction, 50));
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 5u);
    EXPECT_STREQ(failures[0].name, "input_address_types");
    EXPECT_STREQ(failures[1].name, "output_address_types");
    EXPECT_STREQ(failures[2].name, "input_count");
    EXPECT_STREQ(failures[3].name, "output_values_descending");
    EXPECT_STREQ(failures[4].name, "wasabi2_denominations");
    EXPECT_EQ(failures[4].observed, 14);
    EXPECT_EQ(trace.violations.size(), 20u + 6u + 1u + 6u);
}

TEST(Wasabi2CoinJoinTest, ExplainsOrderingAndStrictDenominationShare) {
    using namespace blocksci;
    SyntheticWasabi2JoinMarketOverlap round;
    // At height 900000 exactly 15 out of 20 standard amounts is insufficient.
    for (uint16_t i = 15; i < participantCount; ++i) {
        round.setOutput(i, AddressType::WITNESS_PUBKEYHASH, wasabi2Denomination - 1);
    }
    const auto boundary = heuristics::explainWasabi2(round.transaction);
    EXPECT_FALSE(heuristics::isWasabi2CoinJoin(round.transaction));
    EXPECT_FALSE(boundary.isCoinjoin);
    ASSERT_FALSE(boundary.rules.empty());
    EXPECT_STREQ(boundary.rules.back().name, "wasabi2_denominations");
    EXPECT_STREQ(boundary.rules.back().comparison, ">");
    EXPECT_EQ(boundary.rules.back().observed, 15);
    EXPECT_EQ(boundary.rules.back().threshold, 15);
    ASSERT_EQ(boundary.violations.size(), 5u);
    for (size_t i = 0; i < boundary.violations.size(); ++i) {
        const auto &item = boundary.violations[i];
        EXPECT_STREQ(item.rule, "wasabi2_denominations");
        EXPECT_STREQ(item.side, "output");
        EXPECT_EQ(item.index, 15u + i);
    }

    round.setOutput(15, AddressType::WITNESS_PUBKEYHASH, wasabi2Denomination);
    EXPECT_TRUE(heuristics::isWasabi2CoinJoin(round.transaction));
    const auto above = heuristics::explainWasabi2(round.transaction);
    EXPECT_TRUE(above.isCoinjoin);
    EXPECT_TRUE(above.violations.empty());

    round.setOutput(18, AddressType::WITNESS_PUBKEYHASH, wasabi2Denomination);
    const auto unsorted = heuristics::explainWasabi2(round.transaction);
    EXPECT_FALSE(heuristics::isWasabi2CoinJoin(round.transaction));
    EXPECT_FALSE(unsorted.isCoinjoin);
    const auto failures = failedRules(unsorted);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_STREQ(failures.front().name, "output_values_descending");
}

TEST(JoinMarketCoinJoinTest, ExcludesTransactionsRecognizedAsWasabi2) {
    SyntheticWasabi2JoinMarketOverlap overlap;

    ASSERT_TRUE(blocksci::heuristics::isWasabi2CoinJoin(overlap.transaction));
    const auto trace = blocksci::heuristics::explainJoinMarket(overlap.transaction);
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_FALSE(trace.isCoinjoin);
    EXPECT_STREQ(failures.front().name, "wasabi2_overlap");
    EXPECT_FALSE(blocksci::heuristics::isJoinMarketCoinJoin(overlap.transaction));
    EXPECT_FALSE(blocksci::heuristics::isCoinjoinOfGivenType(overlap.transaction, "joinmarket"));
}

TEST(JoinMarketCoinJoinTest, ReportsNonSegwitInputsOnlyBelowTheMinimumShare) {
    using namespace blocksci;
    SyntheticWasabi2JoinMarketOverlap round;
    // Six of twenty inputs meet the inclusive 30% threshold.
    for (uint16_t i = 6; i < participantCount; ++i) {
        round.setInputType(i, AddressType::PUBKEYHASH);
    }
    const auto boundary = heuristics::explainJoinMarket(round.transaction);
    EXPECT_TRUE(heuristics::isJoinMarketCoinJoin(round.transaction));
    EXPECT_TRUE(boundary.isCoinjoin);
    EXPECT_TRUE(boundary.violations.empty());

    round.setInputType(5, AddressType::PUBKEYHASH);
    const auto below = heuristics::explainJoinMarket(round.transaction);
    EXPECT_FALSE(heuristics::isJoinMarketCoinJoin(round.transaction));
    EXPECT_FALSE(below.isCoinjoin);
    const auto failures = failedRules(below);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_STREQ(failures.front().name, "segwit_inputs");
    EXPECT_EQ(failures.front().observed, 0.25);
    ASSERT_EQ(below.violations.size(), 15u);
    for (size_t i = 0; i < below.violations.size(); ++i) {
        const auto &item = below.violations[i];
        EXPECT_STREQ(item.rule, "segwit_inputs");
        EXPECT_STREQ(item.side, "input");
        EXPECT_EQ(item.index, 5u + i);
    }
}

TEST(JoinMarketCoinJoinTest, RejectsWasabi2OnlyMinInputCountOverride) {
    SyntheticWasabi2JoinMarketOverlap overlap;

    EXPECT_THROW(blocksci::heuristics::isCoinjoinOfGivenType(
                     overlap.transaction, "joinmarket", std::nullopt, std::optional<uint64_t>{5}),
                 std::invalid_argument);
}

TEST(Wasabi2CoinJoinTest, AppliesMinInputCountOverride) {
    SyntheticWasabi2JoinMarketOverlap transaction;

    EXPECT_FALSE(blocksci::heuristics::isCoinjoinOfGivenType(
        transaction.transaction, "wasabi2", std::nullopt, std::optional<uint64_t>{50}));
    EXPECT_TRUE(blocksci::heuristics::isCoinjoinOfGivenType(
        transaction.transaction, "wasabi2", std::nullopt, std::optional<uint64_t>{20}));
}

TEST(CoinjoinDetectorTest, MatchesStatelessCompatibilityWrappersAcrossRepeatedCalls) {
    SyntheticWasabi2JoinMarketOverlap transaction;
    blocksci::heuristics::CoinjoinDetector joinmarketDetector{"joinmarket"};
    blocksci::heuristics::CoinjoinDetector wasabi1Detector{"wasabi1"};

    for (int attempt = 0; attempt < 2; ++attempt) {
        EXPECT_EQ(joinmarketDetector.detect(transaction.transaction),
                  blocksci::heuristics::isCoinjoinOfGivenType(transaction.transaction, "joinmarket"));
        EXPECT_EQ(wasabi1Detector.detect(transaction.transaction),
                  blocksci::heuristics::isCoinjoinOfGivenType(transaction.transaction, "wasabi1"));
    }
}

TEST(CoinjoinDetectorTest, MatchesWasabi2CompatibilityWrapperWithInputOverrides) {
    SyntheticWasabi2JoinMarketOverlap transaction;
    blocksci::heuristics::CoinjoinDetector strictDetector{
        "wasabi2", std::nullopt, std::optional<uint64_t>{50}};
    blocksci::heuristics::CoinjoinDetector matchingDetector{
        "wasabi2", std::nullopt, std::optional<uint64_t>{20}};

    EXPECT_EQ(strictDetector.detect(transaction.transaction),
              blocksci::heuristics::isCoinjoinOfGivenType(
                  transaction.transaction, "wasabi2", std::nullopt, std::optional<uint64_t>{50}));
    EXPECT_EQ(matchingDetector.detect(transaction.transaction),
              blocksci::heuristics::isCoinjoinOfGivenType(
                  transaction.transaction, "wasabi2", std::nullopt, std::optional<uint64_t>{20}));
    EXPECT_TRUE(matchingDetector.detect(transaction.transaction));
}
