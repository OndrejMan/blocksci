import json
from collections import Counter

import pytest

import blocksci


def txids(transactions):
    return {str(tx.hash) for tx in transactions}


# Every protocol detector except JoinMarket is gated on a first-seen block
# height. Regtest chains sit far below the mainnet values, so the thresholds
# have to be zeroed in the chain configuration or detection can never fire on
# emulated data.
COINJOIN_THRESHOLDS = [
    "FirstSamouraiBlock",
    "FirstWasabiBlock",
    "FirstWasabi2Block",
    "FirstWasabiNoCoordAddressBlock",
    "FirstAshigaruBlock",
]


@pytest.mark.btc
def test_regtest_config_disables_coinjoin_height_thresholds(linked_coinjoin_chain):
    with open(linked_coinjoin_chain.config_location) as config_file:
        coinjoin_config = json.load(config_file)["chainConfig"]["coinJoinConfiguration"]

    for threshold in COINJOIN_THRESHOLDS:
        assert coinjoin_config[threshold] == 0, threshold


@pytest.mark.btc
def test_wasabi2_threshold_change_block_is_read_only():
    height = blocksci.heuristics.wasabi2_threshold_change_block
    assert isinstance(height, int) and height > 0
    with pytest.raises(AttributeError):
        blocksci.heuristics.wasabi2_threshold_change_block = 0


@pytest.mark.btc
def test_joinmarket_explanation_agrees_with_bulk_filter(linked_coinjoin_chain):
    chain = linked_coinjoin_chain
    detected = txids(chain.filter_coinjoin_txes_raw(0, len(chain), "joinmarket"))
    decisions = set()
    for block in chain:
        for tx in block:
            result = blocksci.heuristics.explain_joinmarket(tx)
            assert result["heuristic"] == "joinmarket"
            assert result["is_coinjoin"] == (str(tx.hash) in detected)
            assert result["rules"]
            failures = [rule["name"] for rule in result["rules"] if not rule["passed"]]
            assert result["failed_rules"] == failures
            assert result["is_coinjoin"] == (not failures)
            assert not set(failures).intersection(result["skipped_rules"])
            assert all(item["rule"] in failures for item in result["violations"])
            decisions.add(result["is_coinjoin"])
            json.dumps(result)
    assert decisions == {False, True}


@pytest.mark.btc
def test_joinmarket_repeated_change_reason(repeated_change_chain, repeated_change_data):
    for txid in repeated_change_data.values():
        tx = repeated_change_chain.tx_with_hash(txid)
        result = blocksci.heuristics.explain_joinmarket(tx)
        assert not result["is_coinjoin"]
        assert "repeated_change" in result["failed_rules"]
        rules = {rule["name"]: rule for rule in result["rules"]}
        assert rules["unsupported_output_script"]["observed"] is False
        assert rules["unsupported_output_script"]["expected"] is False
        unique = rules["unique_mix_value"]
        assert unique["observed"] == 1 and not isinstance(unique["observed"], bool)
        assert unique["expected"] == "== 1"
        assert rules["repeated_change"]["observed"] > 1
        assert rules["repeated_change"]["expected"] == "<= 1"
        counts = Counter(out.value for out in tx.outputs)
        assert [item for item in result["violations"] if item["rule"] == "repeated_change"] == [
            {"rule": "repeated_change", "side": "output", "index": i, "value": out.value,
             "occurrences": counts[out.value]}
            for i, out in enumerate(tx.outputs) if 1 < counts[out.value] < max(counts.values())
        ]


@pytest.mark.btc
def test_linked_coinjoin_filter_keeps_first_candidate_and_spender(linked_coinjoin_chain, linked_coinjoin_data):
    first_txid = linked_coinjoin_data["linked-joinmarket-first-tx"]
    second_txid = linked_coinjoin_data["linked-joinmarket-second-tx"]

    # The fixture's second CoinJoin spends five mix outputs from the first one.
    # A linked result must still contain exactly the two distinct endpoints.
    linked = linked_coinjoin_chain.filter_coinjoin_txes(0, len(linked_coinjoin_chain), "joinmarket")
    assert len(linked) == 2
    assert txids(linked) == {first_txid, second_txid}


@pytest.mark.btc
def test_anonymity_degradation_rejects_joinmarket(linked_coinjoin_chain):
    with pytest.raises(ValueError, match="does not support coinjoin_type 'joinmarket'"):
        linked_coinjoin_chain.compute_anonymity_degradation(0, len(linked_coinjoin_chain), 0, "joinmarket")


@pytest.mark.btc
def test_only_both_endpoints_drops_an_isolated_first_candidate(linked_coinjoin_chain):
    linked = linked_coinjoin_chain.filter_coinjoin_txes(0, len(linked_coinjoin_chain), "joinmarket")
    first_coinjoin_height = min(tx.block.height for tx in linked)

    # The first fixture CoinJoin is linked only by the second one, in the next
    # block. A single-block range therefore has a heuristic match but no
    # in-range CoinJoin-to-CoinJoin link to reduce to.
    raw = linked_coinjoin_chain.filter_coinjoin_txes_raw(
        first_coinjoin_height, first_coinjoin_height + 1, "joinmarket"
    )
    default = linked_coinjoin_chain.filter_coinjoin_txes(
        first_coinjoin_height, first_coinjoin_height + 1, "joinmarket"
    )
    endpoints = linked_coinjoin_chain.filter_coinjoin_txes(
        first_coinjoin_height, first_coinjoin_height + 1, "joinmarket", both_endpoints=True
    )

    assert len(raw) == 1
    assert txids(default) == txids(raw)
    assert not endpoints


@pytest.mark.btc
def test_linked_coinjoin_filter_rejects_negative_min_input_count(linked_coinjoin_chain):
    with pytest.raises(TypeError, match="incompatible function arguments"):
        linked_coinjoin_chain.filter_coinjoin_txes(
            0,
            len(linked_coinjoin_chain),
            "wasabi2",
            min_input_count=-1,
        )


@pytest.mark.btc
@pytest.mark.parametrize("method_name", ["filter_coinjoin_txes", "filter_coinjoin_txes_raw"])
def test_coinjoin_filters_reject_min_input_count_for_non_wasabi2(linked_coinjoin_chain, method_name):
    filter_coinjoins = getattr(linked_coinjoin_chain, method_name)

    with pytest.raises(ValueError, match="min_input_count is only supported for coinjoin_type 'wasabi2'"):
        filter_coinjoins(
            0,
            len(linked_coinjoin_chain),
            "joinmarket",
            min_input_count=5,
        )


@pytest.mark.btc
@pytest.mark.parametrize("method_name", ["filter_coinjoin_txes", "filter_coinjoin_txes_raw"])
def test_coinjoin_filters_reject_unknown_type(linked_coinjoin_chain, method_name):
    filter_coinjoins = getattr(linked_coinjoin_chain, method_name)

    with pytest.raises(ValueError, match="unknown coinjoin_type 'wasbai2'"):
        filter_coinjoins(0, len(linked_coinjoin_chain), "wasbai2")
