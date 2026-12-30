#include "coinjoin_module_py.hpp"

#include <blocksci/address/address.hpp>
#include <blocksci/chain/access.hpp>
#include <blocksci/chain/blockchain.hpp>
#include <blocksci/chain/coinjoin_degradation.hpp>
#include <blocksci/chain/coinjoin_link_reduction.hpp>
#include <blocksci/chain/coinjoin_mix_events.hpp>
#include <blocksci/cluster/cluster.hpp>
#include <blocksci/heuristics/tx_identification.hpp>
#include <blocksci/scripts/script_range.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string>
#include <unordered_set>

#include "../external/json/single_include/nlohmann/json.hpp"
#include "blocksci/chain/output.hpp"
#include "caster_py.hpp"
#include "sequence.hpp"

struct CoinjoinNamespace {};

namespace py = pybind11;
using namespace blocksci;

using json = nlohmann::json;

namespace {
constexpr const char *subsetDetector = "definite";
constexpr int64_t subsetMinBaseFee = 5000;
constexpr double subsetPercentageFee = 0.00004;
constexpr size_t subsetMaxDepth = 200000;
}  // namespace

void warnSubsetMatchingDeprecated() {
    if (PyErr_WarnEx(PyExc_DeprecationWarning,
                     "scan_coinjoins_by_subset_matching is deprecated: its input-subset backtracking is exponential "
                     "in the number of inputs and impractically slow on mainnet; use "
                     "filter_coinjoin_txes_raw(start, stop, \"joinmarket\") instead",
                     1) != 0) {
        throw py::error_already_set();
    }
}

void validateSubsetMatchingParameters(int64_t minBaseFee, double percentageFee) {
    if (minBaseFee < 0) {
        throw std::invalid_argument("min_base_fee must be non-negative");
    }
    if (!std::isfinite(percentageFee) || percentageFee < 0.0 || percentageFee > 1.0) {
        throw std::invalid_argument("percentage_fee must be finite and between 0 and 1");
    }
}

using coinjoin::MixEventType;
using detail::CoinjoinLinkMode;
using MixEvents = std::unordered_map<std::string, std::vector<MixEventType>>;

/** Liquidity event of every input and output of a CoinJoin, in index order, with coinjoins as the mix. */
MixEvents classifyMixEvents(const Transaction &tx, const std::unordered_set<Transaction> &coinjoins) {
    std::vector<MixEventType> inputs;
    for (const auto &input : tx.inputs()) {
        inputs.push_back(coinjoin::detail::classifyCoinjoinInput(coinjoins, input.getSpentTx()));
    }
    std::vector<MixEventType> outputs;
    for (const auto &output : tx.outputs()) {
        auto spendingTx = output.getSpendingTx();
        auto spending = spendingTx ? std::optional<Transaction>{*spendingTx} : std::nullopt;
        outputs.push_back(coinjoin::detail::classifyCoinjoinOutput(coinjoins, spending));
    }
    return {{"inputs", std::move(inputs)}, {"outputs", std::move(outputs)}};
}

std::unordered_set<Transaction> findLinkedCjTxes(
    int start, int stop, std::string coinjoinType, Blockchain &chain, CoinjoinLinkMode mode,
    std::optional<std::string> subtype = std::nullopt,
    std::optional<std::unordered_set<std::string>> falsePositives = std::nullopt,
    std::optional<uint64_t> minInputCount = std::nullopt) {
    const blocksci::heuristics::CoinjoinDetector detector{coinjoinType, subtype, minInputCount};
    auto txes = chain[{start, stop}].filter([&](const Transaction &tx) {
        return detector.detect(tx);
    });

    if (txes.empty()) {
        return {};
    }

    std::unordered_set<Transaction> txSet;
    for (const auto &tx : txes) {
        if (falsePositives.has_value() &&
            falsePositives.value().find(tx.getHash().GetHex()) != falsePositives.value().end()) {
            continue;
        }
        txSet.insert(tx);
    }

    return detail::findLinkedCoinjoinTransactions(txSet, mode);
}

using LevelType = uint32_t;
using ConsolidationTxCountType = std::unordered_set<Output>;
using OneTxConsolidationType = std::unordered_map<Transaction, ConsolidationTxCountType>;
using ConsolidationType = std::unordered_map<LevelType, OneTxConsolidationType>;
using ConsolidationResultType = std::unordered_map<Transaction, ConsolidationType>;

ConsolidationResultType get_consolidations_for_tx(const Transaction &tx, int maxLevel,
                                                  const blocksci::heuristics::CoinjoinDetector &detector) {
    ConsolidationResultType result;
    result[tx] = {};
    if (!detector.detect(tx)) {
        return result;
    }

    // we build the first level of the consolidation tree by transactions that directly
    // spend the outputs of the coinjoin tx and possibly consolidate them.
    // Then we build other levels by merging the sets of outputs of the transactions in the previous level.
    std::unordered_map<Transaction, std::unordered_set<Output>> seen;
    std::unordered_set<Transaction> bfsProcessed;
    std::queue<std::pair<Transaction, int>> bfsQueue;
    std::unordered_map<int, std::unordered_set<Transaction>> txesByLevel;
    bfsQueue.push({tx, 0});
    bfsProcessed.insert(tx);
    seen[tx] = {};

    while (!bfsQueue.empty()) {
        auto [currentTx, level] = bfsQueue.front();
        bfsQueue.pop();
        for (const auto &output : currentTx.outputs()) {
            if (!output.isSpent()) continue;
            auto spendingTx = output.getSpendingTx().value();
            const auto nextLevel = level + 1;
            if (nextLevel > maxLevel) {
                continue;
            }
            if (bfsProcessed.find(spendingTx) != bfsProcessed.end()) {
                continue;
            }
            bfsProcessed.insert(spendingTx);
            bfsQueue.push({spendingTx, nextLevel});
            if (seen.find(spendingTx) == seen.end()) {
                seen[spendingTx] = {};
            }
            if (txesByLevel.find(level) == txesByLevel.end()) {
                txesByLevel[level] = {};
            }
            txesByLevel[level].insert(spendingTx);

            for (const auto &input : spendingTx.inputs()) {
                auto inputTx = input.getSpentTx();
                // if the input tx is the base tx (coinjoin tx), then we add the output directly to this tx's result
                if (inputTx == tx) {
                    seen[spendingTx].insert(input.getSpentOutput());
                    continue;
                }

                // as we go by levels (bfs), if we haven't seen the input tx, then it's out of the scope
                if (seen.find(inputTx) == seen.end()) {
                    continue;
                }

                // otherwise we say this tx from this level consolidates all outputs of the previous level
                for (const auto &foundOutput : seen[inputTx]) {
                    seen[spendingTx].insert(foundOutput);
                }
            }
        }
    }
    for (const auto &[level, txes] : txesByLevel) {
        for (const auto &processedTx : txes) {
            if (result[tx].find(level) == result[tx].end()) {
                result[tx][level] = {};
            }
            if (result[tx][level].find(processedTx) == result[tx][level].end()) {
                result[tx][level][processedTx] = {};
            }
            result[tx][level][processedTx] = seen[processedTx];
        }
    }

    return result;
}

ConsolidationResultType get_coinjoin_consolidations(Blockchain &chain, BlockHeight start, BlockHeight stop,
                                                    std::string coinjoinType, int maxLevel) {
    const blocksci::heuristics::CoinjoinDetector detector{coinjoinType};
    ConsolidationResultType result;

    using MapType = ConsolidationResultType;
    auto reduceFunc = [](MapType &our, MapType &their) -> MapType & {
        for (const auto &[tx, consolidations] : their) {
            our[tx] = consolidations;
        }
        return our;
    };

    auto mapFunc = [&](const Transaction &tx) -> MapType {
        return get_consolidations_for_tx(tx, maxLevel, detector);
    };

    return chain[{start, stop}].mapReduce<MapType, decltype(mapFunc), decltype(reduceFunc)>(mapFunc, reduceFunc);
}

void init_mix_event_type(py::module &m) {
    // Python names equal coinjoin-analysis' MIX_EVENT_TYPE, so .name compares with it directly.
    py::enum_<MixEventType>(m, "MixEventType",
                            "Liquidity event of a CoinJoin input or output (Svenda et al., PETS 2026, section 4.3.2)")
        .value("MIX_ENTER", MixEventType::Enter)
        .value("MIX_REMIX", MixEventType::Remix)
        .value("MIX_LEAVE", MixEventType::Leave)
        .value("MIX_STAY", MixEventType::Stay);
}

void init_coinjoin_module(py::class_<Blockchain> &cl) {
    cl.def(
          "find_friends_who_dont_pay",
          [](Blockchain &chain, BlockHeight start, BlockHeight stop) {
              using MapType = std::vector<Transaction>;
              auto reduce_func = [](MapType &vec1, MapType &vec2) -> MapType & {
                  vec1.reserve(vec1.size() + vec2.size());
                  vec1.insert(vec1.end(), std::make_move_iterator(vec2.begin()), std::make_move_iterator(vec2.end()));
                  return vec1;
              };

              auto map_func = [](const Transaction &tx) -> MapType {
                  MapType result;
                  // if it is a ww2 coinjoin, then
                  if (blocksci::heuristics::isWasabi2CoinJoin(tx)) {
                      return {};
                  }

                  // go through all the outputs
                  for (const auto &output : tx.outputs()) {
                      if (!output.isSpent()) continue;
                      // ignore direct coinjoin remixes
                      if (blocksci::heuristics::isWasabi2CoinJoin(output.getSpendingTx().value())) {
                          continue;
                      }

                      // find an output that has all inputs from a coinjoin
                      bool all_inputs_from_cj = true;
                      for (auto input : output.getSpendingTx().value().inputs()) {
                          if (!blocksci::heuristics::isWasabi2CoinJoin(input.getSpentTx())) {
                              all_inputs_from_cj = false;
                              break;
                          }
                      }
                      if (!all_inputs_from_cj) {
                          continue;
                      }

                      // and check whether at least one of the outputs is mixed again
                      for (auto output2 : output.getSpendingTx().value().outputs()) {
                          if (!output2.isSpent()) continue;
                          if (blocksci::heuristics::isWasabi2CoinJoin(output2.getSpendingTx().value())) {
                              result.push_back(output.getSpendingTx().value());
                              break;
                          }
                      }
                  }
                  return result;
              };

              return chain[{start, stop}].mapReduce<MapType, decltype(map_func), decltype(reduce_func)>(map_func,
                                                                                                        reduce_func);
          },
          "Filter the blockchain to only include 'friends don't pay' transactions.", pybind11::arg("start"),
          pybind11::arg("stop"))
        .def(
            "find_kruw_paths_to_bybit",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop, pybind11::set kruwTxIds,
               pybind11::set bybitAddresses, int maxHops) {
                std::unordered_set<Address> bybitAddressesSet =
                    pybind11::cast<std::unordered_set<Address>>(bybitAddresses);
                std::unordered_set<Transaction> kruwTxSet = pybind11::cast<std::unordered_set<Transaction>>(kruwTxIds);
                std::cout << "KRUW txes: " << kruwTxSet.size() << std::endl;
                std::cout << "Bybit addresses: " << bybitAddressesSet.size() << std::endl;
                std::cout << "Max hops: " << maxHops << std::endl;

                // MapType = <tx_hash, <address, <<path>>>>
                using TxHashType = std::string;
                using TxPathType = std::vector<TxHashType>;
                using MapType = std::unordered_map<Transaction, std::unordered_map<Address, std::vector<TxPathType>>>;
                auto reduceFunc = [](MapType &our, MapType &their) -> MapType & {
                    for (auto &[tx, addresses] : their) {
                        if (our.find(tx) == our.end()) {
                            our[tx] = {};
                        }
                        auto &ourAddresses = our[tx];
                        for (auto &[address, paths] : addresses) {
                            if (ourAddresses.find(address) == ourAddresses.end()) {
                                ourAddresses[address] = {};
                            }

                            for (auto &path : paths) {
                                auto reversedPath = path;
                                std::reverse(reversedPath.begin(), reversedPath.end());
                                ourAddresses[address].push_back(reversedPath);
                            }
                        }
                    }
                    return our;
                };

                auto mapFunc = [&](const Transaction &tx) -> MapType {
                    if (kruwTxSet.find(tx) == kruwTxSet.end()) {
                        return {};
                    }
                    MapType result;

                    // do a bfs and check if any of the inputs come from the bybit addresses within maxHops
                    std::queue<std::pair<Transaction, TxPathType>> bfsQueue;
                    std::unordered_set<Transaction> visited;
                    bfsQueue.push({tx, {tx.getHash().GetHex()}});
                    while (!bfsQueue.empty()) {
                        auto [currentTx, path] = bfsQueue.front();
                        bfsQueue.pop();

                        if (path.size() > maxHops) {
                            continue;
                        }
                        for (const auto &input : currentTx.inputs()) {
                            // remove non-fresh inputs (coming from a coinjoin)
                            if (blocksci::heuristics::isWasabi2CoinJoin(input.getSpentTx())) {
                                continue;
                            }
                            auto a = input.getAddress();

                            if (bybitAddressesSet.find(a) != bybitAddressesSet.end()) {
                                if (result.find(tx) == result.end()) {
                                    result[tx] = {};
                                }
                                if (result[tx].find(a) == result[tx].end()) {
                                    result[tx][a] = {};
                                }
                                result[tx][a].push_back(path);
                            }

                            auto inputTx = input.getSpentTx();
                            if (visited.find(inputTx) != visited.end()) {
                                continue;
                            }

                            auto newPath = path;
                            newPath.push_back(inputTx.getHash().GetHex());
                            bfsQueue.push({inputTx, newPath});

                            visited.insert(inputTx);
                        }
                    }

                    return result;
                };

                return chain[{start, stop}].mapReduce<MapType, decltype(mapFunc), decltype(reduceFunc)>(mapFunc,
                                                                                                        reduceFunc);
            },
            pybind11::arg("start"), pybind11::arg("stop"), pybind11::arg("kruw_tx_ids"),
            pybind11::arg("bybit_addresses"), pybind11::arg("max_hops"))
        .def(
            "filter_coinjoin_txes",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop, std::string coinjoinType,
               std::optional<uint64_t> minInputCount, bool bothEndpoints) {
                const auto mode = bothEndpoints ? CoinjoinLinkMode::BothEndpoints : CoinjoinLinkMode::RemixedInputs;
                return findLinkedCjTxes(start, stop, coinjoinType, chain, mode, std::nullopt, std::nullopt, minInputCount);
            },
            "Return the first candidate in [start, stop) and candidates spending an output of another "
            "candidate of the same type in that range. With both_endpoints=True, return both ends of "
            "every such link and omit isolated candidates, including an isolated first candidate.",
            pybind11::arg("start"), pybind11::arg("stop"), pybind11::arg("coinjoin_type"),
            pybind11::arg("min_input_count") = std::nullopt, pybind11::arg("both_endpoints") = false)
        .def(
            "filter_coinjoin_txes_raw",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop, std::string coinjoinType,
               std::optional<uint64_t> minInputCount) {
                const blocksci::heuristics::CoinjoinDetector detector{coinjoinType, std::nullopt, minInputCount};
                py::gil_scoped_release release;
                return chain[{start, stop}].filter([&](const Transaction &tx) {
                    return detector.detect(tx);
                });
            },
            "Filter all transaction-level CoinJoin heuristic matches without linked-transaction reduction",
            pybind11::arg("start"), pybind11::arg("stop"), pybind11::arg("coinjoin_type"),
            pybind11::arg("min_input_count") = std::nullopt)
        .def_static(
            "subset_matching_defaults",
            []() {
                py::dict defaults;
                defaults["detector"] = subsetDetector;
                defaults["min_base_fee"] = subsetMinBaseFee;
                defaults["percentage_fee"] = subsetPercentageFee;
                defaults["max_depth"] = subsetMaxDepth;
                return defaults;
            },
            "Return the default options of scan_coinjoins_by_subset_matching in this build.")
        .def(
            "scan_coinjoins_by_subset_matching",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop, std::string detector, int64_t minBaseFee,
               double percentageFee, size_t maxDepth) {
                warnSubsetMatchingDeprecated();
                if (detector != "possible" && detector != "definite") {
                    throw std::invalid_argument("detector must be \"possible\" or \"definite\", got: " + detector);
                }
                validateSubsetMatchingParameters(minBaseFee, percentageFee);
                bool usePossible = detector == "possible";

                std::vector<Transaction> detected;
                std::vector<Transaction> skipped;
                {
                    py::gil_scoped_release release;
                    for (auto block : chain[{start, stop}]) {
                        for (auto tx : block) {
                            auto result =
                                usePossible
                                    ? blocksci::heuristics::isPossibleCoinjoin(tx, minBaseFee, percentageFee, maxDepth)
                                    : blocksci::heuristics::isCoinjoinExtra(tx, minBaseFee, percentageFee, maxDepth);

                            if (result == blocksci::heuristics::CoinJoinResult::True) {
                                detected.push_back(tx);
                            } else if (result == blocksci::heuristics::CoinJoinResult::Timeout) {
                                skipped.push_back(tx);
                            }
                        }
                    }
                }
                return py::make_tuple(detected, skipped);
            },
            "Deprecated: the input-subset backtracking is impractically slow on mainnet; use "
            "filter_coinjoin_txes_raw(start, stop, \"joinmarket\") instead. "
            "Scan the range with the input-subset-matching coinjoin detector. Not protocol-specific: the "
            "\"possible\" and \"definite\" detectors match any transaction with equal-value outputs fundable by "
            "distinct input subsets. Returns (detected, skipped); skipped are searches that hit max_depth.",
            pybind11::arg("start"), pybind11::arg("stop"), pybind11::arg("detector") = subsetDetector,
            pybind11::arg("min_base_fee") = subsetMinBaseFee, pybind11::arg("percentage_fee") = subsetPercentageFee,
            pybind11::arg("max_depth") = subsetMaxDepth)
        .def(
            "classify_coinjoin_mix_events",
            [](Blockchain &, const std::vector<Transaction> &coinjoinTxes) {
                std::unordered_set<Transaction> coinjoins(coinjoinTxes.begin(), coinjoinTxes.end());
                std::unordered_map<Transaction, MixEvents> result;
                py::gil_scoped_release release;
                for (const auto &tx : coinjoins) {
                    result.emplace(tx, classifyMixEvents(tx, coinjoins));
                }
                return result;
            },
            "Classify every input and output of the given CoinJoins as a MixEventType: MIX_ENTER, MIX_REMIX, "
            "MIX_LEAVE or MIX_STAY "
            "(the liquidity events of Svenda et al., PETS 2026, section 4.3.2). The given transactions are the mix: "
            "an input spending one of them is a remix, any other input enters; an output spent by one of them is a "
            "remix, one spent by another transaction leaves, an unspent one stays. Pass the result of a detection "
            "step, e.g. the first result of scan_coinjoins_by_subset_matching. Returns a dict from each transaction "
            "to {'inputs': [...], 'outputs': [...]}, both lists ordered by input or output index.",
            pybind11::arg("coinjoin_txes"))
        .def(
            "find_hw_sw_coinjoins",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop) {
                return chain[{start, stop}].filter([](const Transaction &tx) {
                    auto result = blocksci::heuristics::isLongDormantInRemixes(tx);

                    if (result == blocksci::heuristics::HWWalletRemixResult::False) {
                        return false;
                    }

                    if (result == blocksci::heuristics::HWWalletRemixResult::Trezor) {
                        return true;
                    }

                    return true;
                });
            },
            "Filter hw_sw coinjoin transactions", pybind11::arg("start"), pybind11::arg("stop"))

        .def(
            "find_traverses_between_coinjoins",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop) {
                using MapType = std::unordered_map<int,
                                                   std::unordered_map<uint64_t,  // <from coinjoin type> in uint64_t
                                                                      std::unordered_map<uint64_t,  // <to coinjoin
                                                                                                    // type> in uint64_t
                                                                                         uint64_t>>>;
                auto mapFunc = [](const Transaction &tx) -> MapType {
                    auto tag = blocksci::heuristics::getCoinjoinTag(tx);
                    if (tag == blocksci::heuristics::CoinJoinType::None) {
                        return {};
                    }

                    auto isDifferentCoinJoinThanTag = [&](blocksci::heuristics::CoinJoinType tag,
                                                          blocksci::heuristics::CoinJoinType newTag) {
                        return newTag != tag;
                    };
                    MapType result;

                    if (result.find(tx.block().height()) == result.end()) {
                        result[tx.block().height()] = {};
                    }

                    auto handleWhirlpoolTx0 = [&](const Transaction &tx, blocksci::heuristics::CoinJoinType oldTag) {
                        for (const auto &output : tx.outputs()) {
                            if (!output.isSpent()) continue;
                            auto spendingTx = output.getSpendingTx().value();
                            auto newTag = blocksci::heuristics::getCoinjoinTag(spendingTx);
                            if (newTag == blocksci::heuristics::CoinJoinType::None) {
                                continue;
                            }
                            if (result[spendingTx.block().height()].find(static_cast<uint64_t>(oldTag)) ==
                                result[spendingTx.block().height()].end()) {
                                result[spendingTx.block().height()][static_cast<uint64_t>(oldTag)] = {};
                            }

                            if (isDifferentCoinJoinThanTag(oldTag, newTag)) {
                                result[spendingTx.block().height()][static_cast<uint64_t>(oldTag)]
                                      [static_cast<uint64_t>(newTag)]++;
                            }
                        }
                    };

                    for (const auto &output : tx.outputs()) {
                        if (!output.isSpent()) continue;
                        auto spendingTx = output.getSpendingTx().value();
                        auto newTag = blocksci::heuristics::getCoinjoinTag(spendingTx);
                        if (newTag == blocksci::heuristics::CoinJoinType::None) {
                            handleWhirlpoolTx0(spendingTx, tag);
                            continue;
                        }

                        if (result[spendingTx.block().height()].find(static_cast<uint64_t>(tag)) ==
                            result[spendingTx.block().height()].end()) {
                            result[spendingTx.block().height()][static_cast<uint64_t>(tag)] = {};
                        }

                        if (isDifferentCoinJoinThanTag(tag, newTag)) {
                            result[spendingTx.block().height()][static_cast<uint64_t>(tag)]
                                  [static_cast<uint64_t>(newTag)]++;
                        }
                    }
                    return result;
                };

                auto reduceFunc = [](MapType &our, MapType &their) -> MapType & {
                    for (auto &[blockHeight, traverses] : their) {
                        if (our.find(blockHeight) == our.end()) {
                            our[blockHeight] = {};
                        }
                        auto &ourFrom = our[blockHeight];
                        for (auto &[fromCj, toCjs] : traverses) {
                            if (ourFrom.find(fromCj) == ourFrom.end()) {
                                ourFrom[fromCj] = {};
                            }
                            auto &ourTo = ourFrom[fromCj];
                            for (auto &[toCj, howMany] : toCjs) {
                                if (ourTo.find(toCj) == ourTo.end()) {
                                    ourTo[toCj] = 0;
                                }
                                ourTo[toCj] += howMany;
                            }
                        }
                    }
                    return our;
                };

                try {
                    return chain[{start, stop}].mapReduce<MapType, decltype(mapFunc), decltype(reduceFunc)>(mapFunc,
                                                                                                            reduceFunc);
                } catch (const std::exception &e) {
                    throw std::runtime_error(std::string("Error in mapReduce: ") + e.what());
                }
            },
            "Filter the blockchain to only include transactions that traverse between two coinjoins.",
            pybind11::arg("start"), pybind11::arg("stop"))

        .def(
            "get_coinjoin_consolidations",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop, double inputOutputRatio,
               std::string coinjoinType, int maxHops) {
                const blocksci::heuristics::CoinjoinDetector detector{coinjoinType};
                using ResultType =
                    std::map<std::string, std::vector<Transaction>>;              // consolidation_type, [input_tx_hash]
                using MapType = std::vector<std::pair<Transaction, ResultType>>;  // tx_hash, ResultType

                auto globalVisited = std::unordered_set<uint256>();
                auto reduceFunc = [](MapType &vec1, MapType &vec2) -> MapType & {
                    vec1.reserve(vec1.size() + vec2.size());
                    vec1.insert(vec1.end(), std::make_move_iterator(vec2.begin()), std::make_move_iterator(vec2.end()));
                    return vec1;
                };

                auto mapFunc = [&](const Transaction &tx) -> MapType {
                    if (!detector.detect(tx)) {
                        return {};
                    }

                    ResultType result;
                    result["certain"] = {};
                    result["possible"] = {};

                    std::queue<std::pair<Transaction, int>> bfsQueue;
                    std::unordered_set<uint256> visited;

                    bfsQueue.push({tx, 0});
                    visited.insert(tx.getHash());

                    while (!bfsQueue.empty()) {
                        auto [currentTx, depth] = bfsQueue.front();
                        bfsQueue.pop();

                        if (depth > maxHops) continue;

                        for (const auto &output : currentTx.outputs()) {
                            if (!output.isSpent()) continue;
                            auto spendingTx = output.getSpendingTx().value();

                            if (visited.count(spendingTx.getHash())) continue;
                            visited.insert(spendingTx.getHash());

                            if (detector.detect(spendingTx)) {
                                // bfs_queue.push({spending_tx, depth + 1});
                                continue;
                            }

                            // if depth is 0, then check, if all the inputs are from the coinjoin
                            if (depth == 0) {
                                bool allInputsFromCj = true;
                                for (auto input : spendingTx.inputs()) {
                                    if (!detector.detect(input.getSpentTx())) {
                                        allInputsFromCj = false;
                                        break;
                                    }
                                }
                                if (!allInputsFromCj) {
                                    continue;
                                }
                            }

                            // Check if the spending tx is a consolidation tx
                            auto consolidationType =
                                blocksci::heuristics::getConsolidationType(spendingTx, inputOutputRatio);
                            if (consolidationType == blocksci::heuristics::ConsolidationType::Certain) {
                                result["certain"].push_back(spendingTx);
                                continue;
                            } else if (consolidationType == blocksci::heuristics::ConsolidationType::Possible) {
                                result["possible"].push_back(spendingTx);
                                continue;
                            }

                            // If it's not a consolidation, continue BFS
                            bfsQueue.push({spendingTx, depth + 1});
                        }
                    }

                    // sort "certain" and "possible" txes by total output value
                    auto sortingFn = [](const Transaction &tx1, const Transaction &tx2) {
                        auto sumFn = [](int64_t sum, const Output &output) { return sum + output.getValue(); };
                        return std::accumulate(tx1.outputs().begin(), tx1.outputs().end(), int64_t{0}, sumFn) >
                               std::accumulate(tx2.outputs().begin(), tx2.outputs().end(), int64_t{0}, sumFn);
                    };
                    std::sort(result["certain"].begin(), result["certain"].end(), sortingFn);

                    return {{tx, result}};
                };

                return chain[{start, stop}].mapReduce<MapType, decltype(mapFunc), decltype(reduceFunc)>(mapFunc,
                                                                                                        reduceFunc);
            },
            "Filter certain consolidation transactions", pybind11::arg("start"), pybind11::arg("stop"),
            pybind11::arg("input_output_ratio"), pybind11::arg("coinjoin_type"), pybind11::arg("hops"))
        .def(
            "compute_anonymity_degradation",
            [](Blockchain &chain, BlockHeight start, BlockHeight stop, int daysToConsider, std::string coinjoinType,
               std::optional<std::string> coinjoinSubType, bool ignoreNonStandardDenominations, bool ignoreRemixes,
               std::optional<std::tuple<int64_t, int64_t>> ww2DenomsBucket,
               std::optional<std::unordered_set<std::string>> falseCoinjoins) {
                blocksci::heuristics::validateCoinjoinParameters(coinjoinType, std::nullopt, coinjoinSubType);
                // The CoinJoin sets below keep only CoinJoins linked to another one of the same type. JoinMarket
                // CoinJoins need not spend one another, so a linked set would silently miss standalone rounds.
                if (coinjoinType == "joinmarket") {
                    throw std::invalid_argument("compute_anonymity_degradation does not support coinjoin_type "
                                                "'joinmarket'");
                }
                std::unordered_map<std::string, std::unordered_set<Transaction>> cjsOfGivenType;
                std::unordered_set<Transaction> allCollectedCoinjoins;
                // Anonymity sets use both ends of each remix, including its source round.
                constexpr auto mode = CoinjoinLinkMode::BothEndpoints;
                for (const std::string &type : {"wasabi1", "wasabi2", "whirlpool", "ashigaru"}) {
                    auto coinjoins = findLinkedCjTxes(start, stop, type, chain, mode, std::nullopt, falseCoinjoins);
                    allCollectedCoinjoins.insert(coinjoins.begin(), coinjoins.end());
                    cjsOfGivenType.emplace(type, std::move(coinjoins));
                }
                if (coinjoinSubType.has_value()) {
                    cjsOfGivenType[coinjoinSubType.value()] = findLinkedCjTxes(
                        start, stop, coinjoinType, chain, mode, coinjoinSubType.value(), falseCoinjoins);
                }

                // A spend counts as a remix only when the spending transaction is one of the CoinJoins
                // collected above: not JoinMarket, within [start, stop), not in falseCoinjoins and linked
                // to another CoinJoin of its type. Spends into any other round stay in the anonymity set.
                auto isCollectedCoinjoin = [&](const Transaction &candidate) {
                    return allCollectedCoinjoins.find(candidate) != allCollectedCoinjoins.end();
                };

                // CJTX and its anonymity sets
                using AnonymitySetsFuncType = std::unordered_map<Transaction, std::unordered_map<int64_t, int64_t>>;
                // For txes which consolidate inputs from multiple cjtxes. CJTX = Transaction, map = <value,
                // count> value = the anonymity set, count = how many times it appears in the consolidation tx
                // (how much it degrades the anonymity set)
                using PointingToTransactionsType =
                    std::unordered_map<Transaction, std::unordered_map<int64_t, int64_t>>;

                auto shouldIgnoreDenomination = [&](const int64_t &outputValue) -> bool {
                    if (ww2DenomsBucket.has_value()) {
                        auto [minDenom, maxDenom] = ww2DenomsBucket.value();
                        if (outputValue < minDenom || outputValue >= maxDenom) {
                            return true;
                        }
                    }
                    if (!ignoreNonStandardDenominations) {
                        return false;
                    }
                    if (coinjoinType == "whirlpool") {
                        return false;
                    }
                    // Check if the output is a standard denomination
                    if (coinjoinType == "wasabi1") {
                        return outputValue > 0.12 * 1e8 || outputValue < 0.08 * 1e8;
                    }
                    if (coinjoinType == "wasabi2") {
                        return CoinjoinUtils::ww2_denominations.find(outputValue) ==
                               CoinjoinUtils::ww2_denominations.end();
                    }

                    return false;
                };

                auto getSizesOfAnonymitySetsPerOutput = [&](const Transaction &tx) -> AnonymitySetsFuncType {
                    if (coinjoinSubType.has_value()) {
                        if (cjsOfGivenType[coinjoinSubType.value()].find(tx) ==
                            cjsOfGivenType[coinjoinSubType.value()].end()) {
                            return {};
                        }
                    } else {
                        if (cjsOfGivenType[coinjoinType].find(tx) == cjsOfGivenType[coinjoinType].end()) {
                            return {};
                        }
                    }

                    AnonymitySetsFuncType result;
                    auto anonymitySets = std::unordered_map<int64_t, int64_t>();

                    auto sum = 0;
                    for (const auto &output : tx.outputs()) {
                        // if it is not yet spent we don't really care about it
                        // if it is spent, we need to check if it is a coinjoin
                        if (output.isSpent()) {
                            if (!output.getSpendingTx().has_value()) {
                                continue;
                            }
                            auto spendingTx = output.getSpendingTx().value();
                            if (ignoreRemixes && isCollectedCoinjoin(spendingTx)) {
                                continue;
                            }
                        }
                        if (shouldIgnoreDenomination(output.getValue())) {
                            continue;
                        }

                        if (anonymitySets.find(output.getValue()) == anonymitySets.end()) {
                            anonymitySets[output.getValue()] = 0;
                        }
                        anonymitySets[output.getValue()]++;
                        sum++;
                    }

                    result[tx] = anonymitySets;

                    return result;
                };

                auto combineAnonymitySetSizes = [](AnonymitySetsFuncType &map1,
                                                   AnonymitySetsFuncType &map2) -> AnonymitySetsFuncType & {
                    for (const auto &[key, value] : map2) {
                        if (map1.find(key) == map1.end()) {
                            map1[key] = value;
                            continue;
                        }
                        for (const auto &[key2, value2] : value) {
                            if (map1[key].find(key2) == map1[key].end()) {
                                map1[key][key2] = value2;
                            } else {
                                map1[key][key2] += value2;
                            }
                        }
                    }
                    return map1;
                };

                auto initialAnonymitySets =
                    chain[{start, stop}]
                        .mapReduce<AnonymitySetsFuncType, decltype(getSizesOfAnonymitySetsPerOutput),
                                   decltype(combineAnonymitySetSizes)>(getSizesOfAnonymitySetsPerOutput,
                                                                       combineAnonymitySetSizes);

                auto decreaseAnonymityIfConsolidated = [&](const Transaction &tx) -> PointingToTransactionsType {
                    PointingToTransactionsType result;
                    // A CoinJoin is never a consolidation, with or without ignoreRemixes: its inputs belong to
                    // many owners, so spending two mixed outputs in it links nothing. ignoreRemixes only decides
                    // whether remixed outputs are counted in the initial sets above.
                    if (isCollectedCoinjoin(tx)) {
                        return {};
                    }

                    const auto spendTime = tx.block().timestamp();
                    for (const auto &input : tx.inputs()) {
                        auto inputTx = input.getSpentTx();
                        if (!coinjoin::detail::withinConsolidationWindow(inputTx.block().timestamp(), spendTime,
                                                                         daysToConsider)) {
                            continue;
                        }

                        if (initialAnonymitySets.find(inputTx) == initialAnonymitySets.end()) {
                            continue;
                        }

                        if (shouldIgnoreDenomination(input.getValue())) {
                            continue;
                        }

                        if (result.find(inputTx) == result.end()) {
                            result[inputTx] = {};
                        }

                        if (result[inputTx].find(input.getValue()) == result[inputTx].end()) {
                            result[inputTx][input.getValue()] = 1;
                        } else {
                            result[inputTx][input.getValue()]++;
                        }
                    }
                    auto sum = 0;

                    for (const auto &[cjtx, anonymitySet] : result) {
                        for (const auto &[value, count] : anonymitySet) {
                            sum += count;
                        }
                    }

                    return sum > 1 ? result : PointingToTransactionsType{};
                };

                auto combineDataAfterAnonymityLoss =
                    [&](PointingToTransactionsType &map1,
                        PointingToTransactionsType &map2) -> PointingToTransactionsType & {
                    for (const auto &[tx, anonymitySets] : map2) {
                        if (map1.find(tx) == map1.end()) {
                            map1[tx] = anonymitySets;
                        } else {
                            for (const auto &[value, count] : anonymitySets) {
                                if (map1[tx].find(value) == map1[tx].end()) {
                                    map1[tx][value] = count;
                                } else {
                                    map1[tx][value] += count;
                                }
                            }
                        }
                    }
                    return map1;
                };
                if (daysToConsider > 0) {
                    auto pointingToTransactions =
                        chain[{start, stop}]
                            .mapReduce<PointingToTransactionsType, decltype(decreaseAnonymityIfConsolidated),
                                       decltype(combineDataAfterAnonymityLoss)>(decreaseAnonymityIfConsolidated,
                                                                                combineDataAfterAnonymityLoss);

                    for (const auto &[tx, anonymitySets] : pointingToTransactions) {
                        for (const auto &[value, count] : anonymitySets) {
                            initialAnonymitySets[tx][value] -= count;
                        }
                    }
                }

                std::unordered_map<Transaction, std::unordered_map<std::string, double>> result;
                for (const auto &[tx, anonymitySets] : initialAnonymitySets) {
                    int64_t notIgnoredOutputs = 0;
                    int64_t totalCount = 0;
                    int64_t notRemixedOutputs = 0;
                    int64_t notRemixedNotIgnoredOutputs = 0;
                    for (const auto &output : tx.outputs()) {
                        int raised = 0;
                        if (!shouldIgnoreDenomination(output.getValue())) {
                            notIgnoredOutputs++;
                            raised++;
                        }
                        if (!output.isSpent()) {
                            notRemixedOutputs++;
                            raised++;
                        } else {
                            auto spendingTx = output.getSpendingTx().value();
                            if (!isCollectedCoinjoin(spendingTx)) {
                                notRemixedOutputs++;
                                raised++;
                            }
                        }
                        if (raised == 2) {
                            notRemixedNotIgnoredOutputs++;
                        }
                    }

                    // log2 of the product of the factorials of the anonymity set sizes: the numerator of
                    // the metric A defined in section 4.2.2 of Bobon's thesis. Its denominator is log2(o!)
                    // over the outputs the sets are built from, which differs per variant, so the caller
                    // divides by it with the output count it asked for. The counts above share this map, so
                    // they reach Python as whole-valued floats.
                    double anonymitySetsLog2 = 0;
                    for (const auto &[key, value] : anonymitySets) {
                        totalCount += value;
                        auto setSize = static_cast<double>(std::max<int64_t>(value, 0));
                        anonymitySetsLog2 += std::lgamma(setSize + 1) / std::log(2.0);
                    }
                    result[tx] = {
                        {"total_count", totalCount},
                        {"all_outputs", tx.outputCount()},
                        {"not_remixed_outputs", notRemixedOutputs},
                        {"not_ignored_outputs", notIgnoredOutputs},
                        {"not_remixed_not_ignored_outputs", notRemixedNotIgnoredOutputs},
                        {"anonymity_sets_log2", anonymitySetsLog2},
                    };
                }

                return result;
            },
            "Compute anonymity degradation in coinjoins. JoinMarket is not supported. ignoreRemixes (the default) "
            "leaves outputs spent by another CoinJoin out of the anonymity sets; a CoinJoin is never counted as a "
            "consolidation, with or without it. "
            "Each transaction maps to the output counts and to anonymity_sets_log2, the log2 of the product "
            "of the factorials of the anonymity set sizes; divide it by log2(o!) of the output count the "
            "variant counts to get the metric A. Every value is a float, the counts included.",
            pybind11::arg("start"),
            pybind11::arg("stop"), pybind11::arg("daysToConsider"), pybind11::arg("coinjoinType"),
            pybind11::arg("coinjoinSubType") = py::none(), pybind11::arg("ignoreNonStandardDenominations") = false,
            pybind11::arg("ignoreRemixes") = true, pybind11::arg("ww2DenomsBucket") = py::none(),
            pybind11::arg("falseCoinjoins") = py::none());
    ;
}
