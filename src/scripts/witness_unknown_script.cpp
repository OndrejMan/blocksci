//
//  witness_unknown_script.cpp
//  blocksci_interface
//
//  Created by Harry Kalodner on 10/22/18.
//

#include <blocksci/scripts/witness_unknown_script.hpp>

#include "bitcoin_segwit_addr.hpp"

#include <internal/address_info.hpp>
#include <internal/data_access.hpp>
#include <internal/script_access.hpp>
#include <internal/script_view.hpp>

#include <range/v3/experimental/view/shared.hpp>

#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace blocksci {

    ScriptAddress<AddressType::WITNESS_UNKNOWN>::ScriptAddress(uint32_t addressNum_, DataAccess &access_) : ScriptAddress(addressNum_, access_.getScripts().getScriptData<dedupType(addressType)>(addressNum_), access_) {}
    
    ScriptAddress<AddressType::WITNESS_TAPROOT>::ScriptAddress(uint32_t num, DataAccess &access)
        : ScriptAddress(num, access.getScripts().getScriptData<dedupType(addressType)>(num), access) {}

    std::string ScriptAddress<AddressType::WITNESS_TAPROOT>::toString() const {
        return "TaprootAddress(" + addressString() + ")";
    }

    uint8_t WitnessProgramBase::witnessVersion() const {
        return getData()->witnessVersion;
    }
    
    ranges::optional<WitnessProgramBase::WitnessStack> WitnessProgramBase::getWitnessStack() const {
        if (!rawInputData) {
            return ranges::nullopt;
        }

        const auto &data = rawInputData->scriptData;
        const CScriptView script{data.begin(), data.end()};
        std::vector<WitnessItem> stack;
        auto cursor = script.begin();
        while (cursor != script.end()) {
            opcodetype opcode;
            ranges::subrange<const unsigned char *> item;
            if (!script.GetOp(cursor, opcode, item) || opcode > OP_PUSHDATA4) {
                throw std::runtime_error("Invalid witness stack in script index");
            }
            stack.emplace_back(std::move(item));
        }
        return ranges::experimental::views::shared(std::move(stack));
    }
    
    CScriptView WitnessProgramBase::getWitnessScript() const {
        return {getData()->scriptData.begin(), getData()->scriptData.end()};
    }
    
    std::string WitnessProgramBase::getWitnessScriptString() const {
        if (getType() == AddressType::WITNESS_TAPROOT) {
            return "1 " + HexStr(getWitnessScript());
        }
        return ScriptToAsmStr(getWitnessScript());
    }

    std::string WitnessProgramBase::addressString() const {
        std::vector<uint8_t> witprog;
        auto witnessScript = getWitnessScript();
        witprog.insert(witprog.end(), witnessScript.begin(), witnessScript.end());
        return segwit_addr::encode(getAccess().config.chainConfig, witnessVersion(), witprog);
    }
    
    std::string ScriptAddress<AddressType::WITNESS_UNKNOWN>::toString() const {
        std::stringstream ss;
        ss << "WitnessUnknownScript()";
        return ss.str();
    }
    
    std::string ScriptAddress<AddressType::WITNESS_UNKNOWN>::toPrettyString() const {
        std::stringstream ss;
        ss << "WitnessUnknownAddress(" << addressString() << ")";
        return ss.str();
    }
} // namespace blocksci
