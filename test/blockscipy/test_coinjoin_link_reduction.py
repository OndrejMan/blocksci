import json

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
            assert len(failures) == (0 if result["is_coinjoin"] else 1)
            decisions.add(result["is_coinjoin"])
            json.dumps(result)
    assert decisions == {False, True}


@pytest.mark.btc
def test_joinmarket_repeated_change_reason(repeated_change_chain, repeated_change_data):
    for txid in repeated_change_data.values():
        tx = repeated_change_chain.tx_with_hash(txid)
        result = blocksci.heuristics.explain_joinmarket(tx)
        assert not result["is_coinjoin"]
        assert result["failed_rules"] == ["repeated_change"]
        last = result["rules"][-1]
        assert last["name"] == "repeated_change"
        assert last["observed"] > 1
        assert last["expected"] == "<= 1"


@pytest.mark.btc
def test_linked_coinjoin_filter_returns_both_endpoints(linked_coinjoin_chain, linked_coinjoin_data):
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
def test_raw_coinjoin_filter_keeps_match_without_in_range_link(linked_coinjoin_chain):
    linked = linked_coinjoin_chain.filter_coinjoin_txes(0, len(linked_coinjoin_chain), "joinmarket")
    first_coinjoin_height = min(tx.block.height for tx in linked)

    # The first fixture CoinJoin is linked only by the second one, in the next
    # block. A single-block range therefore has a heuristic match but no
    # in-range CoinJoin-to-CoinJoin link to reduce to.
    raw = linked_coinjoin_chain.filter_coinjoin_txes_raw(
        first_coinjoin_height, first_coinjoin_height + 1, "joinmarket"
    )
    reduced = linked_coinjoin_chain.filter_coinjoin_txes(
        first_coinjoin_height, first_coinjoin_height + 1, "joinmarket"
    )

    assert len(raw) == 1
    assert not reduced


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
