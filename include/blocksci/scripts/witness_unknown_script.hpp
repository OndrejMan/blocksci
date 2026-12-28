//
//  witness_unkown_script.hpp
//  blocksci
//
//  Created by Harry Kalodner on 10/22/18.
//
//

#ifndef witness_unkown_script_hpp
#define witness_unkown_script_hpp

#include "script.hpp"

#include <blocksci/blocksci_export.h>
#include <blocksci/core/hash_combine.hpp>

#include <range/v3/utility/optional.hpp>
#include <range/v3/view/any_view.hpp>

#include <string>

namespace blocksci {
    class BLOCKSCI_EXPORT WitnessProgramBase : public ScriptBase {
        const WitnessUnknownSpendScriptData *rawInputData;
        
        const WitnessScriptData *getData() const {
            return reinterpret_cast<const WitnessScriptData *>(ScriptBase::getData());
        }
        
    protected:
        using Record = std::tuple<const WitnessScriptData *, const WitnessUnknownSpendScriptData *>;
        WitnessProgramBase() = default;
        WitnessProgramBase(uint32_t num, AddressType::Enum type, const Record &data, DataAccess &access)
            : ScriptBase(num, type, access, std::get<0>(data)), rawInputData(std::get<1>(data)) {}

    public:
        using WitnessItem = ranges::any_view<unsigned char>;
        using WitnessStack = ranges::any_view<WitnessItem>;

        CScriptView getWitnessScript() const;
        ranges::optional<WitnessStack> getWitnessStack() const;

        std::string getWitnessScriptString() const;
        uint8_t witnessVersion() const;
        std::string addressString() const;
    };

    template <>
    class BLOCKSCI_EXPORT ScriptAddress<AddressType::WITNESS_UNKNOWN> : public WitnessProgramBase {
    public:
        constexpr static AddressType::Enum addressType = AddressType::WITNESS_UNKNOWN;
        ScriptAddress() = default;
        ScriptAddress(uint32_t num, const Record &data, DataAccess &access)
            : WitnessProgramBase(num, addressType, data, access) {}
        ScriptAddress(uint32_t addressNum, DataAccess &access);
        std::string toString() const;
        std::string toPrettyString() const;
    };

    template <>
    class BLOCKSCI_EXPORT ScriptAddress<AddressType::WITNESS_TAPROOT> : public WitnessProgramBase {
    public:
        constexpr static AddressType::Enum addressType = AddressType::WITNESS_TAPROOT;
        ScriptAddress() = default;
        ScriptAddress(uint32_t num, const Record &data, DataAccess &access)
            : WitnessProgramBase(num, addressType, data, access) {}
        ScriptAddress(uint32_t addressNum, DataAccess &access);
        std::string toString() const;
        std::string toPrettyString() const { return toString(); }
    };
} // namespace blocksci

namespace std {
    template<> struct BLOCKSCI_EXPORT hash<blocksci::ScriptAddress<blocksci::AddressType::WITNESS_UNKNOWN>> {
        size_t operator()(const blocksci::ScriptAddress<blocksci::AddressType::WITNESS_UNKNOWN> &address) const {
            std::size_t seed = 32847956;
            blocksci::hash_combine(seed, static_cast<const blocksci::ScriptBase &>(address));
            return seed;
        }
    };
    template<> struct BLOCKSCI_EXPORT hash<blocksci::script::Taproot> : hash<blocksci::ScriptBase> {};
} // namespace std

#endif /* witness_unkown_script_hpp */
