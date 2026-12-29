#pragma once

#include <blocksci/heuristics/tx_identification.hpp>
#include <vector>

inline std::vector<blocksci::heuristics::CoinJoinRule>
failedRules(const blocksci::heuristics::CoinJoinExplanation &trace) {
    std::vector<blocksci::heuristics::CoinJoinRule> failed;
    for (const auto &rule : trace.rules) {
        if (!rule.passed) {
            failed.push_back(rule);
        }
    }
    return failed;
}
