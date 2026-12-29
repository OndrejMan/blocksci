#include "gtest/gtest.h"

#include "../../src/heuristics/witness_unknown_key.hpp"
#include "../../src/internal/data_access.hpp"
#include <blocksci/scripts/witness_unknown_script.hpp>

#include <cstddef>
#include <vector>

TEST(WitnessUnknownKeyTest, IncludesWitnessVersionAndExactProgram) {
    const std::vector<unsigned char> programA = {0x01, 0x00, 0x02};
    const std::vector<unsigned char> programB = {0x01, 0x00, 0x03};

    const auto versionOneA = blocksci::heuristics::detail::witnessUnknownAddressKey(
        1, programA.begin(), programA.end());
    const auto versionTwoA = blocksci::heuristics::detail::witnessUnknownAddressKey(
        2, programA.begin(), programA.end());
    const auto versionOneB = blocksci::heuristics::detail::witnessUnknownAddressKey(
        1, programB.begin(), programB.end());

    EXPECT_NE(versionOneA, versionTwoA);
    EXPECT_NE(versionOneA, versionOneB);
    ASSERT_EQ(versionOneA.size(), programA.size() + 1);
    EXPECT_EQ(static_cast<unsigned char>(versionOneA[0]), 1);
    EXPECT_EQ(static_cast<unsigned char>(versionOneA[2]), 0);
}

TEST(WitnessStackTest, KeepsEmptyItemsAndEmbeddedDelimiterBytes) {
    using namespace blocksci;
    struct TestSpendRecord {
        WitnessUnknownSpendScriptData header{8};
        unsigned char pushes[8] = {0, 3, 0xfe, 0, 0xfe, 1, 0x42, 0};
    } input;
    static_assert(offsetof(TestSpendRecord, pushes) == sizeof(WitnessUnknownSpendScriptData));
    DataAccess access;
    WitnessScriptData output(1, 1, 0);
    script::Taproot address(1, {&output, &input.header}, access);
    auto stack = address.getWitnessStack();
    ASSERT_TRUE(stack.has_value());
    std::vector<std::vector<unsigned char>> actual;
    for (auto item : *stack) {
        actual.emplace_back();
        for (auto byte : item) actual.back().push_back(byte);
    }
    const std::vector<std::vector<unsigned char>> expected = {{}, {0xfe, 0, 0xfe}, {0x42}, {}};
    EXPECT_EQ(actual, expected);
}
