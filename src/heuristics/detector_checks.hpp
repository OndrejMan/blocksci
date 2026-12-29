#ifndef BLOCKSCI_HEURISTICS_DETECTOR_CHECKS_HPP
#define BLOCKSCI_HEURISTICS_DETECTOR_CHECKS_HPP

#include <algorithm>
#include <blocksci/heuristics/tx_identification.hpp>
#include <type_traits>

namespace blocksci {
    namespace heuristics {
        namespace rules {
            inline constexpr char inputCount[] = "input_count";
            inline constexpr char outputCount[] = "output_count";

            inline constexpr char firstWasabi2Block[] = "first_wasabi2_block";
            inline constexpr char inputAddressTypes[] = "input_address_types";
            inline constexpr char outputAddressTypes[] = "output_address_types";
            inline constexpr char inputValuesDescending[] = "input_values_descending";
            inline constexpr char uniqueInputAddresses[] = "unique_input_addresses";
            inline constexpr char outputValuesDescending[] = "output_values_descending";
            inline constexpr char uniqueOutputAddresses[] = "unique_output_addresses";
            inline constexpr char wasabi2Denominations[] = "wasabi2_denominations";

            inline constexpr char wasabi1Overlap[] = "wasabi1_overlap";
            inline constexpr char wasabi2Overlap[] = "wasabi2_overlap";
            inline constexpr char whirlpoolOverlap[] = "whirlpool_overlap";
            inline constexpr char ashigaruOverlap[] = "ashigaru_overlap";
            inline constexpr char unsupportedOutputScript[] = "unsupported_output_script";
            inline constexpr char mixOutputCount[] = "mix_output_count";
            inline constexpr char uniqueMixValue[] = "unique_mix_value";
            inline constexpr char repeatedChange[] = "repeated_change";
            inline constexpr char inputsPerMixOutputMin[] = "inputs_per_mix_output_min";
            inline constexpr char inputsPerMixOutputMax[] = "inputs_per_mix_output_max";
            inline constexpr char outputCountMax[] = "output_count_max";
            inline constexpr char noAddressReuse[] = "no_address_reuse";
            inline constexpr char mixValue[] = "mix_value";
            inline constexpr char changeValues[] = "change_values";
            inline constexpr char changeOutputCount[] = "change_output_count";
            inline constexpr char segwitInputs[] = "segwit_inputs";
        }

        // Borrow the range until the check runs. Only a failed rule in an explanation iterates it.
        template <typename Range, typename Predicate>
        auto violationsWhere(Range &items, Predicate violates, int occurrences = 0) {
            return [&items, violates, occurrences](const auto &checks, const char *rule) {
                for (const auto &item : items) {
                    if (violates(item)) {
                        checks.violation(rule, item, occurrences);
                    }
                }
            };
        }

        template <typename... Names>
        auto skipRules(Names... names) {
            return [names...](const auto &checks, const char *) {
                checks.skip(names...);
            };
        }

        template <typename Range, typename Count>
        auto occurrencesAbove(Range &items, int maximum, Count count) {
            return [&items, maximum, count](const auto &checks, const char *rule) {
                for (const auto &item : items) {
                    const int occurrences = count(item);
                    if (occurrences > maximum) {
                        checks.violation(rule, item, occurrences);
                    }
                }
            };
        }

        // The bulk detector instantiates the same predicates without recording or allocating a trace.
        template <bool Explain>
        struct DetectorChecks {
            struct [[nodiscard]] CheckResult {
                bool passed;

                constexpr bool shouldStop() const {
                    return !Explain && !passed;
                }
            };

            CoinJoinExplanation *trace;

            template <typename Value, typename... OnFailure>
            CheckResult check(const char *name, bool passed, Value value, const char *comparison, double limit,
                              const OnFailure &...onFailure) const {
                if constexpr (Explain) {
                    trace->rules.push_back({name, passed, std::is_same_v<Value, bool>,
                                            static_cast<double>(value), comparison, limit});
                    if (!passed) {
                        (onFailure(*this, name), ...);
                    }
                }
                return {passed};
            }

            bool accepted() const {
                if constexpr (Explain) {
                    return std::all_of(trace->rules.begin(), trace->rules.end(),
                                       [](const CoinJoinRule &rule) { return rule.passed; });
                }
                return true;
            }

            template <typename... Names>
            void skip(Names... names) const {
                if constexpr (Explain) {
                    (trace->skippedRules.push_back(names), ...);
                }
            }

            template <typename Item>
            void violation(const char *rule, const Item &item, int occurrences = 0) const {
                if constexpr (Explain) {
                    if constexpr (std::is_same_v<Item, Input>) {
                        trace->violations.push_back({rule, "input", item.inputIndex(), item.getValue(), occurrences});
                    } else {
                        trace->violations.push_back({rule, "output", item.outputIndex(), item.getValue(), occurrences});
                    }
                }
            }

            template <typename... OnFailure>
            CheckResult atLeast(const char *name, double value, double minimum, const OnFailure &...onFailure) const {
                return check(name, value >= minimum, value, ">=", minimum, onFailure...);
            }

            template <typename... OnFailure>
            CheckResult atMost(const char *name, double value, double maximum, const OnFailure &...onFailure) const {
                return check(name, value <= maximum, value, "<=", maximum, onFailure...);
            }

            template <typename... OnFailure>
            CheckResult greaterThan(const char *name, double value, double limit, const OnFailure &...onFailure) const {
                return check(name, value > limit, value, ">", limit, onFailure...);
            }

            template <typename... OnFailure>
            CheckResult isTrue(const char *name, bool condition, const OnFailure &...onFailure) const {
                return check(name, condition, condition, "==", true, onFailure...);
            }

            template <typename... OnFailure>
            CheckResult isFalse(const char *name, bool condition, const OnFailure &...onFailure) const {
                return check(name, !condition, condition, "==", false, onFailure...);
            }

            template <typename... OnFailure>
            CheckResult equalTo(const char *name, int value, int expected, const OnFailure &...onFailure) const {
                return check(name, value == expected, value, "==", expected, onFailure...);
            }
        };
    }
}

#endif
