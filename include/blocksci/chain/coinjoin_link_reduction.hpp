#ifndef BLOCKSCI_COINJOIN_LINK_REDUCTION_HPP
#define BLOCKSCI_COINJOIN_LINK_REDUCTION_HPP

#include <blocksci/chain/input.hpp>
#include <blocksci/chain/transaction.hpp>

#include <algorithm>
#include <unordered_set>

namespace blocksci {
    namespace detail {

        enum class CoinjoinLinkMode { RemixedInputs, BothEndpoints };

        // Detection requires a remixed input, except for the first candidate in chain order.
        // Graph analysis keeps both endpoints of every direct link and no isolated candidates.
        inline std::unordered_set<Transaction> findLinkedCoinjoinTransactions(
            const std::unordered_set<Transaction> &candidates, CoinjoinLinkMode mode) {
            std::unordered_set<Transaction> result;
            if (mode == CoinjoinLinkMode::RemixedInputs && !candidates.empty()) {
                result.insert(*std::min_element(candidates.begin(), candidates.end()));
            }
            for (const auto &transaction : candidates) {
                for (const auto &input : transaction.inputs()) {
                    const auto spentTransaction = input.getSpentTx();
                    if (candidates.find(spentTransaction) != candidates.end()) {
                        result.insert(transaction);
                        if (mode == CoinjoinLinkMode::RemixedInputs) {
                            break;
                        }
                        result.insert(spentTransaction);
                    }
                }
            }
            return result;
        }

    }  // namespace detail
}  // namespace blocksci

#endif  // BLOCKSCI_COINJOIN_LINK_REDUCTION_HPP
