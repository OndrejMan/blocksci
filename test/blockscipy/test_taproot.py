"""Taproot round trips, including reuse across incremental parser runs."""
import json
from pathlib import Path
import subprocess

import blocksci
import pytest


FIXTURE = Path(__file__).resolve().parents[1] / "files/taproot/btc"
pytestmark = pytest.mark.btc


@pytest.fixture(scope="module")
def taproot_chain(tmp_path_factory):
    dest = tmp_path_factory.mktemp("taproot")
    config = dest / "config.json"
    parser = ["blocksci_parser", str(config)]
    generate = parser + [
        "generate-config", "bitcoin_regtest", str(dest), "--disk", str(FIXTURE / "regtest")
    ]
    # First index the funding tx, then spend the outputs and reuse the keys.
    for options in (["--max-block", "103"], []):
        subprocess.run(generate + options, check=True, capture_output=True)
        subprocess.run(parser + ["update"], check=True, capture_output=True)
    return blocksci.Blockchain(str(config)), json.loads((FIXTURE / "output.json").read_text())


def test_taproot_lookup_and_reuse(taproot_chain):
    chain, data = taproot_chain
    funding = chain.tx_with_hash(data["fund"])
    spend = chain.tx_with_hash(data["taproot"])
    address = spend.outputs[0].address
    assert isinstance(address, blocksci.TaprootAddress)
    assert address.type == blocksci.address_type.witness_taproot
    assert address.type in blocksci.address_type.types
    assert address.witness_version == 1
    assert address.address_string == data["address"]
    assert str(address) == "TaprootAddress({})".format(data["address"])
    assert chain.address_from_string(data["address"]) == address
    assert chain.addresses_with_prefix(data["address"][:20]) == [address]
    assert address.witness_script.startswith("1 ")
    assert len(address.witness_script.split()[1]) == 64
    wrong_last = "q" if data["address"][-1] != "q" else "p"
    assert chain.address_from_string(data["address"][:-1] + wrong_last) is None
    assert any(out.address == address for out in funding.outputs)
    assert len(address.outputs.to_list()) == 2
    assert len(address.inputs.to_list()) == 1
    assert len(address.witness_stack) == 1
    assert len(address.witness_stack[0]) == 64
    assert all(isinstance(item.address, blocksci.TaprootAddress) for item in spend.inputs)
    assert spend.is_wasabi2_coinjoin_with_input_count(5)


def test_taproot_address_ranges(taproot_chain):
    chain, data = taproot_chain
    addresses = chain.addresses(blocksci.address_type.witness_taproot)
    assert data["address"] in addresses.address_string
    spent = addresses.where(lambda addr: addr.has_been_spent)
    assert data["address"] in spent.address_string


def test_taproot_witness_bytes_match_the_block(taproot_chain):
    chain, data = taproot_chain
    raw = (FIXTURE / "regtest/blocks/blk00000.dat").read_bytes()
    signatures = []
    for name in ("taproot", "v2", "anchor"):
        tx = chain.tx_with_hash(data[name])
        stacks = [item.address.witness_stack for item in tx.inputs]
        assert len(stacks) == 5
        assert all(len(stack) == 1 and len(stack[0]) == 64 for stack in stacks)
        # Each input in these key-path spends has one 64-byte item on the wire.
        assert b"".join(b"\x01\x40" + stack[0] for stack in stacks) in raw
        signatures.extend(stack[0] for stack in stacks)
    assert any(b"\xfe" in signature for signature in signatures)


@pytest.mark.parametrize("name, version", [("v2", 2), ("anchor", 1)])
def test_unknown_witness_remains_eligible_for_wasabi2(taproot_chain, name, version):
    chain, data = taproot_chain
    spend = chain.tx_with_hash(data[name])
    address = spend.outputs[0].address
    assert isinstance(address, blocksci.WitnessUnknownAddress)
    assert address.type == blocksci.address_type.witness_unknown
    assert address.witness_version == version
    assert address.address_string != data["address"]
    program = chain.tx_with_hash(data["taproot"]).outputs[0].address.witness_script.split()[1]
    assert address.witness_script == ("2 " + program if name == "v2" else "1 4e73")
    assert spend.is_wasabi2_coinjoin_with_input_count(5)


@pytest.mark.parametrize("minimum", [None, 5, 6])
def test_wasabi_explanation_uses_bulk_filter_parameters(taproot_chain, minimum):
    chain, data = taproot_chain
    hits = {str(tx.hash) for tx in chain.filter_coinjoin_txes_raw(0, len(chain), "wasabi2", minimum)}
    amounts = blocksci.heuristics.wasabi2_denominations()
    assert amounts == sorted(set(amounts))
    assert 5_000_000 in amounts
    for name in ("taproot", "v2", "anchor"):
        tx = chain.tx_with_hash(data[name])
        decision = blocksci.heuristics.explain_wasabi2(tx, min_input_count=minimum)
        assert decision["heuristic"] == "wasabi2"
        assert decision["is_coinjoin"] == (data[name] in hits)
        assert decision["failed_rules"] == ([] if minimum == 5 else ["input_count"])
        assert decision["failed_rules"] == [r["name"] for r in decision["rules"] if not r["passed"]]
        assert decision["rules"][-1]["name"] == "wasabi2_denominations"
        assert decision["rules"][-1]["passed"]
        json.dumps(decision)
