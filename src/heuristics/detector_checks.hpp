#ifndef BLOCKSCI_HEURISTICS_DETECTOR_CHECKS_HPP
#define BLOCKSCI_HEURISTICS_DETECTOR_CHECKS_HPP

#include <algorithm>
#include <blocksci/heuristics/tx_identification.hpp>
#include <type_traits>

namespace blocksci {
    namespace heuristics {
        namespace rules {
            inline constexpr char inputCount[] = "input_count";

            inline constexpr char firstWasabi2Block[] = "first_wasabi2_block";
            inline constexpr char inputAddressTypes[] = "input_address_types";
            inline constexpr char outputAddressTypes[] = "output_address_types";
            inline constexpr char inputValuesDescending[] = "input_values_descending";
            inline constexpr char uniqueInputAddresses[] = "unique_input_addresses";
            inline constexpr char outputValuesDescending[] = "output_values_descending";
            inline constexpr char uniqueOutputAddresses[] = "unique_output_addresses";
            inline constexpr char wasabi2Denominations[] = "wasabi2_denominations";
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

            template <typename Value>
            CheckResult check(const char *name, bool passed, Value value, const char *comparison, double limit) const {
                if constexpr (Explain) {
                    trace->rules.push_back({name, passed, std::is_same_v<Value, bool>,
                                            static_cast<double>(value), comparison, limit});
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

            CheckResult atLeast(const char *name, double value, double minimum) const {
                return check(name, value >= minimum, value, ">=", minimum);
            }

            CheckResult greaterThan(const char *name, double value, double limit) const {
                return check(name, value > limit, value, ">", limit);
            }

            CheckResult isTrue(const char *name, bool condition) const {
                return check(name, condition, condition, "==", true);
            }
        };
    }
}

#endif
