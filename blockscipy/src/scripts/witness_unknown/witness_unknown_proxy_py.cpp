//
//  witness_unknown_proxy_py.cpp
//  blocksci
//
//  Created by Harry Kalodner on 10/22/18.
//
//

#include "witness_unknown_proxy_py.hpp"
#include "witness_unknown_py.hpp"
#include "scripts/address_py.hpp"
#include "proxy_apply_py.hpp"
#include "proxy/basic.hpp"
#include "proxy/equality.hpp"
#include "proxy/optional.hpp"
#include "proxy/range.hpp"

#include <blocksci/chain/block.hpp>
#include <blocksci/cluster/cluster.hpp>
#include <blocksci/scripts/witness_unknown_script.hpp>

#include <range/v3/range_for.hpp>

using namespace blocksci;
namespace py = pybind11;

template <typename Witness>
struct AddWitnessMethods {
    template <typename FuncApplication>
    void operator()(FuncApplication func) {
        func(property_tag, "witness_version", +[](const Witness &script) -> int64_t { return script.witnessVersion(); }, "Witness version");
        func(property_tag, "witness_script", +[](const Witness &s) { return s.getWitnessScriptString(); }, "Witness output script");
        func(property_tag, "witness_stack", +[](const Witness &script) -> ranges::optional<py::list> {
            auto stack = script.getWitnessStack();
            if (stack) {
                py::list list;
                RANGES_FOR(auto && item, *stack) {
                    auto charVector = item | ranges::views::transform([](auto && c) -> char { return c; } ) | ranges::to_vector;
                    list.append(py::bytes(std::string{charVector.begin(), charVector.end()}));
                }
                return list;
            } else {
                return ranges::nullopt;
            }
        }, "Witness stack of the first spending input");
        func(property_tag, "address_string", +[](const Witness &s) { return s.addressString(); }, "Bitcoin address string");
    }
};

template <typename Witness>
static void addWitnessProxyMethods(AllProxyClasses<Witness, ProxyAddress> &cls) {
    cls.applyToAll(AddProxyMethods{});
    setupRangesProxy(cls);
    addProxyOptionalMethods(cls.optional);
    applyMethodsToProxy(cls.base, AddWitnessMethods<Witness>{});
    addProxyEqualityMethods(cls.base);
}

void addWitnessUnknownProxyMethods(AllProxyClasses<script::WitnessUnknown, ProxyAddress> &cls) {
    addWitnessProxyMethods(cls);
}

void addTaprootProxyMethods(AllProxyClasses<script::Taproot, ProxyAddress> &cls) {
    addWitnessProxyMethods(cls);
}
