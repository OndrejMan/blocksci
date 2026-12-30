"""compute_anonymity_degradation on two linked Whirlpool-shaped rounds.

The first round has five equal outputs, one anonymity set of five. A block later the second round
spends two of them (a remix) and a plain transaction spends two more together (a consolidation);
the fifth stays unspent.

Only the plain transaction lowers the anonymity of the first round. Whoever signs it owns both
outputs, so an observer can take them out of the set. The inputs of a CoinJoin belong to many
owners, so the remix shows nothing about who owns which output, whatever ignoreRemixes says:
that option only decides whether remixed outputs are counted in the set at all.
"""
from math import lgamma, log

import pytest


def log2_factorial(count):
    return lgamma(count + 1) / log(2)


def degradation(chain, days, **options):
    """Scores of the two rounds, first round first."""
    scores = chain.compute_anonymity_degradation(0, len(chain), days, "whirlpool", **options)
    return {str(tx.hash): values for tx, values in scores.items()}


@pytest.fixture
def rounds(remix_consolidation_chain, remix_consolidation_data):
    first = remix_consolidation_data["remix-consolidation-first-round-tx"]
    second = remix_consolidation_data["remix-consolidation-second-round-tx"]
    return remix_consolidation_chain, first, second


@pytest.mark.btc
def test_fixture_has_a_remix_and_a_consolidation(remix_consolidation_chain, remix_consolidation_data):
    chain = remix_consolidation_chain
    first = chain.tx_with_hash(remix_consolidation_data["remix-consolidation-first-round-tx"])
    second = chain.tx_with_hash(remix_consolidation_data["remix-consolidation-second-round-tx"])
    plain = chain.tx_with_hash(remix_consolidation_data["remix-consolidation-plain-tx"])

    detected = {str(tx.hash) for tx in chain.filter_coinjoin_txes(0, len(chain), "whirlpool")}
    assert detected == {str(first.hash), str(second.hash)}

    spenders = [None if output.spending_tx is None else str(output.spending_tx.hash) for output in first.outputs]
    assert spenders == [str(second.hash)] * 2 + [str(plain.hash)] * 2 + [None]
    assert first.block_height < second.block_height == plain.block_height


@pytest.mark.btc
@pytest.mark.parametrize("subtype", [None, "1m"])
def test_anonymity_keeps_first_remaining_candidate_after_exclusions(rounds, subtype):
    chain, first, second = rounds
    assert set(degradation(chain, 0, coinjoinSubType=subtype, falseCoinjoins={first})) == {second}
    remaining = degradation(chain, 0, coinjoinSubType=subtype, falseCoinjoins={second})
    assert set(remaining) == {first}
    assert remaining[first]["not_remixed_outputs"] == 5
    assert not degradation(chain, 0, coinjoinSubType=subtype, falseCoinjoins={first, second})


@pytest.mark.btc
def test_start_counts_every_output_when_remixes_are_kept(rounds):
    chain, first, second = rounds

    scores = degradation(chain, 0, ignoreRemixes=False)

    assert set(scores) == {first, second}
    for txid in (first, second):
        assert scores[txid]["total_count"] == 5
        assert scores[txid]["all_outputs"] == 5
        assert scores[txid]["anonymity_sets_log2"] == pytest.approx(log2_factorial(5))


@pytest.mark.btc
def test_a_remix_is_not_a_consolidation_when_remixes_are_kept(rounds):
    """The two remixed outputs stay in the set; only the two outputs of the plain transaction leave it."""
    chain, first, second = rounds

    scores = degradation(chain, 1, ignoreRemixes=False)

    assert scores[first]["total_count"] == 3
    assert scores[first]["anonymity_sets_log2"] == pytest.approx(log2_factorial(3))
    assert scores[second]["total_count"] == 5


@pytest.mark.btc
def test_remixed_outputs_are_left_out_by_default(rounds):
    """By default the remixed outputs are never counted, and the remix lowers nothing more."""
    chain, first, second = rounds

    start = degradation(chain, 0)
    assert start[first]["total_count"] == 3
    assert start[first]["not_remixed_outputs"] == 3
    assert start[first]["anonymity_sets_log2"] == pytest.approx(log2_factorial(3))
    assert start[second]["total_count"] == 5

    after_a_day = degradation(chain, 1)
    assert after_a_day[first]["total_count"] == 1
    assert after_a_day[first]["anonymity_sets_log2"] == 0
    assert after_a_day[second]["total_count"] == 5
