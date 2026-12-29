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

namespace {

constexpr uint16_t inputCount = 3;
constexpr uint16_t mixOutputCount = 5;
constexpr int64_t mixDenomination = 1'000'000;

class SyntheticUnderfundedJoinMarketShape {
    alignas(std::max_align_t)
        std::array<std::byte, sizeof(blocksci::RawTransaction) + (inputCount + mixOutputCount) * sizeof(blocksci::Inout)>
            storage{};
    std::array<uint16_t, inputCount> spentOutputNums{};
    std::array<uint32_t, inputCount> sequenceNums{};
    int32_t version = 1;
    blocksci::uint256 hash;
    blocksci::DataAccess access;
    blocksci::RawTransaction *rawTx;
    blocksci::TxData data;

public:
    blocksci::Transaction transaction;

    explicit SyntheticUnderfundedJoinMarketShape(
        blocksci::AddressType::Enum lastOutputType = blocksci::AddressType::WITNESS_PUBKEYHASH)
        : rawTx(new (storage.data()) blocksci::RawTransaction(0, 0, 0, inputCount, mixOutputCount)),
          data{rawTx, &version, &hash, spentOutputNums.data(), sequenceNums.data()},
          transaction(data, 0, 1, 1, access) {
        auto *inouts = reinterpret_cast<blocksci::Inout *>(rawTx + 1);
        for (uint16_t index = 0; index < inputCount; ++index) {
            new (&inouts[index]) blocksci::Inout(
                0, index, blocksci::AddressType::WITNESS_PUBKEYHASH, mixDenomination);
        }
        for (uint16_t index = 0; index < mixOutputCount; ++index) {
            const auto type =
                index + 1 == mixOutputCount ? lastOutputType : blocksci::AddressType::WITNESS_PUBKEYHASH;
            new (&inouts[inputCount + index]) blocksci::Inout(0, inputCount + index, type, mixDenomination);
        }
    }
};

}  // namespace

TEST(JoinMarketCoinJoinTest, ReportsUnsupportedScriptsAndInsufficientInputs) {
    for (auto type : {blocksci::AddressType::NULL_DATA, blocksci::AddressType::NONSTANDARD}) {
        SyntheticUnderfundedJoinMarketShape round(type);
        EXPECT_FALSE(blocksci::heuristics::isJoinMarketCoinJoin(round.transaction));
        const auto trace = blocksci::heuristics::explainJoinMarket(round.transaction);
        EXPECT_FALSE(trace.isCoinjoin);
        const auto failures = failedRules(trace);
        ASSERT_EQ(failures.size(), 2u);
        const auto &failure = failures.front();
        EXPECT_STREQ(failures[1].name, "inputs_per_mix_output_min");
        EXPECT_STREQ(failure.name, "unsupported_output_script");
        EXPECT_FALSE(failure.passed);
        EXPECT_TRUE(failure.isBoolean);
        EXPECT_EQ(failure.observed, 1);
        EXPECT_STREQ(failure.comparison, "==");
        EXPECT_EQ(failure.threshold, 0);
    }
}

TEST(JoinMarketCoinJoinTest, RejectsFewerInputsThanEqualMixOutputs) {
    SyntheticUnderfundedJoinMarketShape transaction;

    EXPECT_FALSE(blocksci::heuristics::isJoinMarketCoinJoin(transaction.transaction));
    EXPECT_FALSE(blocksci::heuristics::isCoinjoinOfGivenType(transaction.transaction, "joinmarket"));
    const auto trace = blocksci::heuristics::explainJoinMarket(transaction.transaction);
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_FALSE(trace.isCoinjoin);
    EXPECT_STREQ(failures.front().name, "inputs_per_mix_output_min");
}

namespace {

constexpr uint16_t roundInputCount = 5;
// Not a Whirlpool or Ashigaru pool size, so only the JoinMarket detector can match the round.
constexpr int64_t roundMixAmount = 1'500'000;

// One input and one equal mix output per participant, all on distinct addresses unless
// `reuseInputAddress` makes the second input spend from the first input's address.
class SyntheticJoinMarketRound {
    alignas(std::max_align_t) std::array<
        std::byte, sizeof(blocksci::RawTransaction) + (roundInputCount + 2 * mixOutputCount) * sizeof(blocksci::Inout)>
        storage{};
    std::array<uint16_t, roundInputCount> spentOutputNums{};
    std::array<uint32_t, roundInputCount> sequenceNums{};
    int32_t version = 1;
    blocksci::uint256 hash;
    blocksci::DataAccess access;
    blocksci::RawTransaction *rawTx;
    blocksci::TxData data;

public:
    blocksci::Transaction transaction;

    void setOutputAddress(uint16_t index, uint32_t addressNum) {
        auto *outputs = reinterpret_cast<blocksci::Inout *>(rawTx + 1) + roundInputCount;
        new (&outputs[index]) blocksci::Inout(0, addressNum, blocksci::AddressType::WITNESS_PUBKEYHASH, roundMixAmount);
    }

    explicit SyntheticJoinMarketRound(bool reuseInputAddress, uint16_t changeCount = 0, int64_t change = 1'500'100)
        : rawTx(new (storage.data()) blocksci::RawTransaction(0, 0, 0, roundInputCount, mixOutputCount + changeCount)),
          data{rawTx, &version, &hash, spentOutputNums.data(), sequenceNums.data()},
          transaction(data, 0, 1, 1, access) {
        auto *inouts = reinterpret_cast<blocksci::Inout *>(rawTx + 1);
        for (uint16_t index = 0; index < roundInputCount; ++index) {
            const uint32_t addressNum = reuseInputAddress && index == 1 ? 0 : index;
            new (&inouts[index]) blocksci::Inout(
                0, addressNum, blocksci::AddressType::WITNESS_PUBKEYHASH, roundMixAmount);
        }
        for (uint16_t index = 0; index < mixOutputCount + changeCount; ++index) {
            new (&inouts[roundInputCount + index]) blocksci::Inout(
                0, roundInputCount + index, blocksci::AddressType::WITNESS_PUBKEYHASH,
                index < mixOutputCount ? roundMixAmount : change);
        }
    }

    void setChange(uint16_t index, int64_t value) {
        auto *outputs = reinterpret_cast<blocksci::Inout *>(rawTx + 1) + roundInputCount;
        new (&outputs[mixOutputCount + index]) blocksci::Inout(
            0, roundInputCount + mixOutputCount + index, blocksci::AddressType::WITNESS_PUBKEYHASH, value);
    }
};

}  // namespace

TEST(JoinMarketCoinJoinTest, AcceptsOneInputAddressPerParticipant) {
    SyntheticJoinMarketRound round(false);

    EXPECT_TRUE(blocksci::heuristics::isJoinMarketCoinJoin(round.transaction));
    const auto trace = blocksci::heuristics::explainJoinMarket(round.transaction);
    EXPECT_TRUE(trace.isCoinjoin);
    EXPECT_TRUE(trace.violations.empty());
    ASSERT_FALSE(trace.rules.empty());
    for (const auto &rule : trace.rules) {
        EXPECT_TRUE(rule.passed) << rule.name;
    }
}

TEST(JoinMarketCoinJoinTest, ExplainsRepeatedChangeEvenWhenItIsLessFrequentThanTheMix) {
    SyntheticJoinMarketRound round(false, 4);
    const auto trace = blocksci::heuristics::explainJoinMarket(round.transaction);
    EXPECT_EQ(trace.isCoinjoin, blocksci::heuristics::isJoinMarketCoinJoin(round.transaction));
    EXPECT_FALSE(trace.isCoinjoin);
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 1u);
    const auto &failure = failures.front();
    EXPECT_FALSE(failure.passed);
    EXPECT_STREQ(failure.name, "repeated_change");
    EXPECT_EQ(failure.observed, 4);
    EXPECT_EQ(failure.threshold, 1);
}

TEST(JoinMarketCoinJoinTest, ReportsEveryRepeatedAndSmallChangeOutput) {
    SyntheticJoinMarketRound round(true, 5, 4000);
    round.setChange(2, 1000);
    round.setChange(3, 9000);
    round.setChange(4, 9000);
    const auto trace = blocksci::heuristics::explainJoinMarket(round.transaction);
    EXPECT_FALSE(trace.isCoinjoin);
    EXPECT_EQ(trace.isCoinjoin, blocksci::heuristics::isJoinMarketCoinJoin(round.transaction));
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 3u);
    EXPECT_STREQ(failures[0].name, "repeated_change");
    EXPECT_STREQ(failures[1].name, "no_address_reuse");
    EXPECT_STREQ(failures[2].name, "change_values");
    EXPECT_TRUE(trace.rules.back().passed);
    std::vector<uint32_t> repeated, small;
    for (const auto &item : trace.violations) {
        if (std::string(item.rule) == "repeated_change") {
            EXPECT_EQ(item.occurrences, 2);
            repeated.push_back(item.index);
        } else if (std::string(item.rule) == "change_values") {
            EXPECT_LT(item.value, 5000);
            small.push_back(item.index);
        }
    }
    EXPECT_EQ(repeated, (std::vector<uint32_t>{5, 6, 8, 9}));
    EXPECT_EQ(small, (std::vector<uint32_t>{5, 6, 7}));
}

TEST(JoinMarketCoinJoinTest, DistinguishesTiedMixAmountsAndSmallChange) {
    SyntheticJoinMarketRound tie(true, mixOutputCount);
    SyntheticJoinMarketRound small(false, 1, 4999);
    const auto tied = blocksci::heuristics::explainJoinMarket(tie.transaction);
    const auto dust = blocksci::heuristics::explainJoinMarket(small.transaction);
    const auto tieFailures = failedRules(tied);
    const auto dustFailures = failedRules(dust);
    ASSERT_EQ(tieFailures.size(), 2u);
    ASSERT_EQ(dustFailures.size(), 1u);
    EXPECT_FALSE(tied.isCoinjoin);
    EXPECT_FALSE(blocksci::heuristics::isJoinMarketCoinJoin(tie.transaction));
    EXPECT_FALSE(dust.isCoinjoin);
    EXPECT_STREQ(tieFailures[0].name, "unique_mix_value");
    EXPECT_FALSE(tieFailures[0].isBoolean);
    EXPECT_EQ(tieFailures[0].observed, 2);
    EXPECT_STREQ(tieFailures[0].comparison, "==");
    EXPECT_EQ(tieFailures[0].threshold, 1);
    EXPECT_STREQ(tieFailures[1].name, "no_address_reuse");
    EXPECT_EQ(std::vector<std::string>(tied.skippedRules.begin(), tied.skippedRules.end()),
              (std::vector<std::string>{"repeated_change", "mix_value", "change_values", "change_output_count"}));
    size_t tiedOutputs = 0;
    for (const auto &item : tied.violations) {
        if (std::string(item.rule) == "unique_mix_value") {
            EXPECT_STREQ(item.side, "output");
            EXPECT_EQ(item.index, tiedOutputs);
            EXPECT_EQ(item.occurrences, mixOutputCount);
            ++tiedOutputs;
        }
    }
    EXPECT_EQ(tiedOutputs, 2u * mixOutputCount);
    EXPECT_TRUE(dust.skippedRules.empty());
    EXPECT_STREQ(dustFailures.front().name, "change_values");
}

// Two inputs from one address leave fewer unique input addresses than participants. The
// address-reuse filter rejects that, so no separate input-uniqueness check is needed.
TEST(JoinMarketCoinJoinTest, RejectsParticipantsSharingAnInputAddress) {
    SyntheticJoinMarketRound round(true);

    EXPECT_FALSE(blocksci::heuristics::isJoinMarketCoinJoin(round.transaction));
    const auto trace = blocksci::heuristics::explainJoinMarket(round.transaction);
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_STREQ(failures.front().name, "no_address_reuse");
    ASSERT_EQ(trace.violations.size(), 2u);
    for (const auto &item : trace.violations) {
        EXPECT_STREQ(item.side, "input");
        EXPECT_EQ(item.occurrences, 2);
    }
}

TEST(JoinMarketCoinJoinTest, ReportsEachReusedAddressWithItsOwnCountAcrossBothSides) {
    SyntheticJoinMarketRound round(true);
    round.setOutputAddress(1, 0);  // Same address as inputs 0 and 1.
    round.setOutputAddress(3, roundInputCount + 2);  // Same address as output 2.

    const auto trace = blocksci::heuristics::explainJoinMarket(round.transaction);
    EXPECT_FALSE(blocksci::heuristics::isJoinMarketCoinJoin(round.transaction));
    EXPECT_FALSE(trace.isCoinjoin);
    const auto failures = failedRules(trace);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_STREQ(failures.front().name, "no_address_reuse");
    EXPECT_EQ(failures.front().observed, 3);
    ASSERT_EQ(trace.violations.size(), 5u);
    const auto expectItem = [&](size_t position, const char *side, uint32_t index, int uses) {
        const auto &item = trace.violations[position];
        EXPECT_STREQ(item.rule, "no_address_reuse");
        EXPECT_STREQ(item.side, side);
        EXPECT_EQ(item.index, index);
        EXPECT_EQ(item.occurrences, uses);
    };
    expectItem(0, "input", 0, 3);
    expectItem(1, "input", 1, 3);
    expectItem(2, "output", 1, 3);
    expectItem(3, "output", 2, 2);
    expectItem(4, "output", 3, 2);
}
