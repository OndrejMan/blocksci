#ifndef BLOCKSCI_COINJOIN_DEGRADATION_HPP
#define BLOCKSCI_COINJOIN_DEGRADATION_HPP

#include <cstdint>

namespace blocksci { namespace coinjoin { namespace detail {

    constexpr bool withinConsolidationWindow(std::uint32_t roundTime, std::uint32_t spendTime, int days) {
        // A later block can have an earlier timestamp. Compare against the inclusive
        // deadline instead of subtracting unsigned block times.
        const auto deadline = roundTime + static_cast<std::int64_t>(days) * 86400;
        return days > 0 && spendTime <= deadline;
    }

}}}  // namespace blocksci::coinjoin::detail

#endif
