from collections import Counter

import pytest

import blocksci
from util import sorted_tx_list


@pytest.mark.btc
def test_coinjoin_clustering_rejects_min_input_count_for_non_wasabi2(
    linked_coinjoin_chain, tmpdir_factory
):
    with pytest.raises(ValueError, match="min_input_count is only supported for coinjoin_type 'wasabi2'"):
        blocksci.cluster.CoinjoinClusterManager.create_clustering(
            linked_coinjoin_chain,
            0,
            len(linked_coinjoin_chain),
            blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
            str(tmpdir_factory.mktemp("invalid-coinjoin-clustering")),
            coinjoin_type="joinmarket",
            min_input_count=5,
        )


@pytest.mark.btc
def test_coinjoin_clustering_requires_a_type(linked_coinjoin_chain, tmpdir_factory):
    with pytest.raises(TypeError):
        blocksci.cluster.CoinjoinClusterManager.create_clustering(
            linked_coinjoin_chain,
            0,
            len(linked_coinjoin_chain),
            blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
            str(tmpdir_factory.mktemp("untyped-coinjoin-clustering")),
        )


@pytest.mark.btc
def test_coinjoin_clustering_rejects_unknown_type(linked_coinjoin_chain, tmpdir_factory):
    with pytest.raises(ValueError, match="unknown coinjoin_type 'wasbai2'"):
        blocksci.cluster.CoinjoinClusterManager.create_clustering(
            linked_coinjoin_chain,
            0,
            len(linked_coinjoin_chain),
            blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
            str(tmpdir_factory.mktemp("unknown-coinjoin-clustering")),
            coinjoin_type="wasbai2",
        )


def _cluster_from_txes(chain, tmpdir_factory, name, coinjoin_txes, stop=None):
    return blocksci.cluster.CoinjoinClusterManager.create_clustering_from_txes(
        chain,
        0,
        len(chain) if stop is None else stop,
        coinjoin_txes,
        blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
        str(tmpdir_factory.mktemp(name)),
    )


@pytest.mark.btc
def test_coinjoin_clustering_from_txes_clusters_around_the_given_txes(
    linked_coinjoin_chain, linked_coinjoin_data, tmpdir_factory
):
    coinjoin = linked_coinjoin_chain.tx_with_hash(linked_coinjoin_data["linked-joinmarket-first-tx"])
    address = coinjoin.inputs.to_list()[0].address

    clustering = _cluster_from_txes(linked_coinjoin_chain, tmpdir_factory, "from-txes", [coinjoin])
    assert clustering.cluster_with_address(address).address_count() > 0


@pytest.mark.btc
def test_coinjoin_clustering_from_txes_runs_no_detector(
    linked_coinjoin_chain, linked_coinjoin_data, tmpdir_factory
):
    """An empty list is an empty clustering, even where the JoinMarket detector would find CoinJoins."""
    coinjoin = linked_coinjoin_chain.tx_with_hash(linked_coinjoin_data["linked-joinmarket-first-tx"])
    assert coinjoin.is_joinmarket_coinjoin
    address = coinjoin.inputs.to_list()[0].address

    detected = blocksci.cluster.CoinjoinClusterManager.create_clustering(
        linked_coinjoin_chain,
        0,
        len(linked_coinjoin_chain),
        blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
        str(tmpdir_factory.mktemp("from-detector")),
        coinjoin_type="joinmarket",
    )
    assert detected.cluster_with_address(address).address_count() > 0

    empty = _cluster_from_txes(linked_coinjoin_chain, tmpdir_factory, "from-no-txes", [])
    assert empty.cluster_with_address(address).address_count() == 0


@pytest.mark.btc
def test_coinjoin_clustering_from_txes_rejects_txes_outside_the_range(
    linked_coinjoin_chain, linked_coinjoin_data, tmpdir_factory
):
    """A transaction outside [start, stop) would be collected but never clustered."""
    coinjoin = linked_coinjoin_chain.tx_with_hash(linked_coinjoin_data["linked-joinmarket-first-tx"])
    with pytest.raises(ValueError, match="outside the clustered block range"):
        _cluster_from_txes(
            linked_coinjoin_chain, tmpdir_factory, "from-txes-outside", [coinjoin], stop=coinjoin.block_height
        )


@pytest.mark.btc
def test_coinjoin_clustering_from_txes_rejects_other_chain_before_overwrite(
    repeated_change_chain, linked_coinjoin_chain, linked_coinjoin_data, tmp_path
):
    foreign_tx = linked_coinjoin_chain.tx_with_hash(linked_coinjoin_data["linked-joinmarket-first-tx"])
    assert 0 <= foreign_tx.block_height < len(repeated_change_chain)
    output = tmp_path / "clusters"
    output.mkdir()
    sentinel = output / "clusterOffsets.dat"
    sentinel.write_bytes(b"existing clustering")

    with pytest.raises(ValueError, match="different chain instance"):
        blocksci.cluster.CoinjoinClusterManager.create_clustering_from_txes(
            repeated_change_chain, 0, -1, [foreign_tx],
            blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
            str(output), overwrite=True,
        )
    assert list(output.iterdir()) == [sentinel]
    assert sentinel.read_bytes() == b"existing clustering"


@pytest.mark.btc
def test_coinjoin_clustering_from_txes_keeps_repeated_change_coinjoins(
    repeated_change_chain, repeated_change_data, tmpdir_factory
):
    chain = repeated_change_chain
    detected, skipped = chain.scan_coinjoins_by_subset_matching(
        0, len(chain), "definite", 5000, 0.00004, 200000
    )
    seeds = list(detected)
    assert {str(tx.hash) for tx in seeds} == {
        repeated_change_data["repeated-change-first-tx"],
        repeated_change_data["repeated-change-second-tx"],
    }
    assert not skipped
    for tx in seeds:
        counts = Counter(output.value for output in tx.outputs)
        assert max(counts.values()) == 5
        assert any(1 < count < 5 for count in counts.values())
        assert not tx.is_joinmarket_coinjoin
    assert not list(chain.filter_coinjoin_txes_raw(0, len(chain), "joinmarket"))

    old = blocksci.cluster.CoinjoinClusterManager.create_clustering(
        chain, 0, -1, blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
        str(tmpdir_factory.mktemp("repeated-change-old")), coinjoin_type="joinmarket",
    )
    new = _cluster_from_txes(chain, tmpdir_factory, "repeated-change-new", seeds)
    for tx in seeds:
        for io in tx.inputs.to_list() + tx.outputs.to_list():
            assert old.cluster_with_address(io.address).address_count() == 0
            assert new.cluster_with_address(io.address).address_count() > 0


def test_coinjoin_clustering_from_txes_applies_consolidation(chain, json_data, tmpdir_factory):
    consolidation = chain.tx_with_hash(json_data["merge-final-tx"])
    assert len(consolidation.inputs) == 3
    assert len(consolidation.outputs) == 1
    # The supplied seed need not pass a detector: this isolates the shared heuristic path.
    seed = consolidation.inputs.to_list()[0].spent_tx
    clustering = _cluster_from_txes(chain, tmpdir_factory, "seed-consolidation", [seed])
    addresses = [io.address for io in consolidation.inputs.to_list() + consolidation.outputs.to_list()]
    clusters = [clustering.cluster_with_address(address) for address in addresses]
    assert all(cluster.address_count() >= len(addresses) for cluster in clusters)
    assert len({cluster.index for cluster in clusters}) == 1


def test_clustering_default_heuristic(chain, tmpdir_factory):
    """Tests that we can run create_clustering with path and chain only"""
    blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering_default_heuristic")), chain
    )


def test_clustering_no_change(chain, json_data, regtest, tmpdir_factory):
    cm = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering")),
        chain,
        heuristic=blocksci.heuristics.change.none,
    )
    cluster = cm.cluster_with_address(
        chain.address_from_string(json_data["merge-addr-1"])
    )

    assert 3 == len(cluster.addresses.to_list())
    assert 3 == cluster.address_count()

    assert (
        chain.address_from_string(json_data["merge-addr-1"])
        in cluster.addresses.to_list()
    )
    assert (
        chain.address_from_string(json_data["merge-addr-2"])
        in cluster.addresses.to_list()
    )
    assert (
        chain.address_from_string(json_data["merge-addr-3"])
        in cluster.addresses.to_list()
    )

    assert cluster.index >= 0

    print(cluster.addresses.to_list(), file=regtest)
    print(cluster.balance(), file=regtest)
    print(cluster.balance(100), file=regtest)
    print(cluster.count_of_type(blocksci.address_type.pubkeyhash), file=regtest)
    print(cluster.count_of_type(blocksci.address_type.scripthash), file=regtest)
    print(cluster.count_of_type(blocksci.address_type.witness_pubkeyhash), file=regtest)
    print(cluster.count_of_type(blocksci.address_type.witness_scripthash), file=regtest)
    print(sorted_tx_list(cluster.input_txes()), file=regtest)
    print(cluster.input_txes_count(), file=regtest)
    print(cluster.inputs().to_list(), file=regtest)
    print(sorted_tx_list(cluster.txes()), file=regtest)
    print(sorted_tx_list(cluster.output_txes()), file=regtest)
    print(cluster.output_txes_count(), file=regtest)
    print(cluster.outputs().to_list(), file=regtest)
    print(cluster.address_count(), file=regtest)
    print(cluster.txes(), file=regtest)
    print(cluster.type_equiv_size, file=regtest)

    for tx in chain.blocks.txes:
        if tx.input_count > 1 and not blocksci.heuristics.is_coinjoin(tx):
            cluster = cm.cluster_with_address(tx.inputs[0].address)
            addresses = cluster.addresses.to_list()
            for i in range(tx.input_count):
                assert tx.inputs[i].address in addresses

    cluster_regtest(chain, json_data, regtest, cm)


def test_clustering_with_change(chain, json_data, tmpdir_factory, regtest):
    heuristics = [
        blocksci.heuristics.change.peeling_chain.unique_change,
        blocksci.heuristics.change.optimal_change.unique_change,
        blocksci.heuristics.change.address_type.unique_change,
        blocksci.heuristics.change.locktime.unique_change,
        blocksci.heuristics.change.address_reuse.unique_change,
        blocksci.heuristics.change.client_change_address_behavior.unique_change,
        blocksci.heuristics.change.legacy.unique_change,
        blocksci.heuristics.change.none,
    ]

    for f in heuristics:
        cm = blocksci.cluster.ClusterManager.create_clustering(
            str(tmpdir_factory.mktemp("clustering")), chain, heuristic=f
        )
        cluster = cm.cluster_with_address(
            chain.address_from_string(json_data["merge-addr-1"])
        )

        assert 3 <= len(cluster.addresses.to_list())

        assert (
            chain.address_from_string(json_data["merge-addr-1"])
            in cluster.addresses.to_list()
        )
        assert (
            chain.address_from_string(json_data["merge-addr-2"])
            in cluster.addresses.to_list()
        )
        assert (
            chain.address_from_string(json_data["merge-addr-3"])
            in cluster.addresses.to_list()
        )

        assert cluster.index >= 0

        cluster_regtest(chain, json_data, regtest, cm)


def test_clustering_composability(chain, tmpdir_factory):
    nofunc = blocksci.heuristics.change.none
    compfunc = (
        blocksci.heuristics.change.legacy - blocksci.heuristics.change.legacy
    ).unique_change

    cm1 = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering")), chain, heuristic=nofunc
    )
    cm2 = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering")), chain, heuristic=compfunc
    )

    for cl in cm1.clusters():
        if cl.address_count() > 0:
            a = cl.addresses.to_list()[0]
            other_cluster = cm2.cluster_with_address(a)
            assert cl.address_count() == other_cluster.address_count()
            assert set(cl.addresses.to_list()) == set(other_cluster.addresses.to_list())


def test_clustering_ignore_coinjoin_preserves_regular_clusters(
    chain, json_data, tmpdir_factory, regtest
):
    """Clustering with ignore_coinjoin=True must not disturb ordinary clusters.

    The CoinJoin skipping itself is covered by
    test_clustering_ignore_coinjoin_linked: no detector in the tree recognises
    this fixture's `simple-coinjoin-tx`, so there is nothing here to ignore.
    """
    cm = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering")),
        chain,
        heuristic=blocksci.heuristics.change.none,
        ignore_coinjoin=True,
    )

    # Normal clustering should still work as expected
    cluster = cm.cluster_with_address(
        chain.address_from_string(json_data["merge-addr-1"])
    )
    assert 3 <= len(cluster.addresses.to_list())

    assert (
        chain.address_from_string(json_data["merge-addr-1"])
        in cluster.addresses.to_list()
    )
    assert (
        chain.address_from_string(json_data["merge-addr-2"])
        in cluster.addresses.to_list()
    )
    assert (
        chain.address_from_string(json_data["merge-addr-3"])
        in cluster.addresses.to_list()
    )

    cluster_regtest(chain, json_data, regtest, cm)


def test_clustering_cluster_coinjoin(chain, json_data, tmpdir_factory, regtest):
    addresses = (
        chain.tx_with_hash(json_data["simple-coinjoin-tx"])
        .inputs.map(lambda i: i.address)
        .to_list()
    )

    cm = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering")),
        chain,
        heuristic=blocksci.heuristics.change.none,
        ignore_coinjoin=False,
    )
    cluster = cm.cluster_with_address(addresses[0])
    cluster_addresses = cluster.addresses.to_list()
    assert 3 <= len(cluster)

    for addr in addresses:
        assert addr in cluster_addresses

    # Normal clustering should still work as expected
    cluster = cm.cluster_with_address(
        chain.address_from_string(json_data["merge-addr-1"])
    )
    assert 3 <= len(cluster.addresses.to_list())

    assert (
        chain.address_from_string(json_data["merge-addr-1"])
        in cluster.addresses.to_list()
    )
    assert (
        chain.address_from_string(json_data["merge-addr-2"])
        in cluster.addresses.to_list()
    )
    assert (
        chain.address_from_string(json_data["merge-addr-3"])
        in cluster.addresses.to_list()
    )

    cluster_regtest(chain, json_data, regtest, cm)


@pytest.mark.btc
def test_clustering_ignore_coinjoin_linked(
    linked_coinjoin_chain, linked_coinjoin_data, tmpdir_factory
):
    """ignore_coinjoin must skip transactions a detector actually recognises."""
    coinjoin = linked_coinjoin_chain.tx_with_hash(
        linked_coinjoin_data["linked-joinmarket-first-tx"]
    )
    assert coinjoin.is_joinmarket_coinjoin
    assert blocksci.heuristics.is_coinjoin(coinjoin)

    addresses = coinjoin.inputs.map(lambda i: i.address).to_list()
    assert len(addresses) >= 2
    assert len(set(addresses)) == len(addresses)

    ignoring = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering_ignore")),
        linked_coinjoin_chain,
        heuristic=blocksci.heuristics.change.none,
        ignore_coinjoin=True,
    )
    for addr in addresses:
        cluster_addresses = ignoring.cluster_with_address(addr).addresses.to_list()
        assert addr in cluster_addresses
        for other in addresses:
            if other != addr:
                assert other not in cluster_addresses

    # Without the option the same inputs are merged by the multi-input heuristic
    clustering = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("clustering_cluster")),
        linked_coinjoin_chain,
        heuristic=blocksci.heuristics.change.none,
        ignore_coinjoin=False,
    )
    cluster_addresses = clustering.cluster_with_address(addresses[0]).addresses.to_list()
    for addr in addresses:
        assert addr in cluster_addresses


def cluster_regtest(chain, json_data, regtest, cm):
    ids = [
        "address-p2pkh-spend-1",
        "address-p2sh-spend-2",
        "addr-2-in-2-out",
        "addr-peeling-chain",
        "addr-merge-0",
        "addr-merge-2",
        "merge-addr-1",
        "merge-addr-2",
    ]
    addresses = [chain.address_from_string(json_data[x]) for x in ids]
    for addr in addresses:
        cluster = cm.cluster_with_address(addr)
        print(
            sorted(cluster.addresses.to_list(), key=lambda x: x.address_num),
            file=regtest,
        )


def test_tagged_address(chain, tmpdir_factory):
    cm = blocksci.cluster.ClusterManager.create_clustering(
        str(tmpdir_factory.mktemp("tagged-address-test")),
        chain,
        heuristic=blocksci.heuristics.change.none
    )
    address = chain[-1].txes[0].outputs[0].address
    cluster = cm.cluster_with_address(address)
    tags = {address: "test-tag"}
    assert cluster.tagged_addresses(tags).size == 1
    assert cluster.tagged_addresses(tags).to_list()[0].address == address
    assert cluster.tagged_addresses(tags).to_list()[0].tag == "test-tag"


@pytest.mark.btc
@pytest.mark.parametrize(
    "max_distance, collects_coinjoin, collects_funding",
    [(0, False, False), (1, True, False), (2, True, True)],
)
def test_coinjoin_clustering_max_distance_counts_transaction_rings(
    linked_coinjoin_chain, linked_coinjoin_data, tmpdir_factory, max_distance, collects_coinjoin, collects_funding
):
    """max_distance 1 is the CoinJoin's own addresses and 2 adds the transactions next to it; 0 is empty."""
    coinjoin = linked_coinjoin_chain.tx_with_hash(linked_coinjoin_data["linked-joinmarket-first-tx"])
    coinjoin_input = coinjoin.inputs.to_list()[0]
    funding_address = coinjoin_input.spent_tx.inputs.to_list()[0].address

    clustering = blocksci.cluster.CoinjoinClusterManager.create_clustering_from_txes(
        linked_coinjoin_chain,
        0,
        len(linked_coinjoin_chain),
        [coinjoin],
        blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
        str(tmpdir_factory.mktemp("max-distance-{}".format(max_distance))),
        max_distance=max_distance,
    )

    assert (clustering.cluster_with_address(coinjoin_input.address).address_count() > 0) is collects_coinjoin
    assert (clustering.cluster_with_address(funding_address).address_count() > 0) is collects_funding


@pytest.mark.btc
def test_coinjoin_clustering_rejects_negative_max_distance(
    linked_coinjoin_chain, linked_coinjoin_data, tmpdir_factory
):
    coinjoin = linked_coinjoin_chain.tx_with_hash(linked_coinjoin_data["linked-joinmarket-first-tx"])
    output = tmpdir_factory.mktemp("negative-max-distance")

    with pytest.raises(ValueError, match="max_distance must not be negative"):
        blocksci.cluster.CoinjoinClusterManager.create_clustering_from_txes(
            linked_coinjoin_chain,
            0,
            len(linked_coinjoin_chain),
            [coinjoin],
            blocksci.heuristics.coinjoin.one_output_consolidation_2hops,
            str(output),
            max_distance=-1,
        )
    assert list(output.listdir()) == []


@pytest.mark.btc
def test_two_equal_output_consolidation_skips_candidates_without_two_collected_outputs(
    two_equal_outputs_chain, two_equal_outputs_data, tmpdir_factory
):
    """A spender of a CoinJoin output whose outputs are not collected links nothing.

    With max_distance=1 only the CoinJoin's own addresses are collected. The paired spender pays two
    equal outputs back to CoinJoin input addresses; the unpaired spender pays only to fresh addresses.
    Reading the two largest collected outputs of the unpaired spender used to index past the end of an
    empty vector and fail with IndexError: _Map_base::at, as mainnet clustering did.
    """
    chain = two_equal_outputs_chain
    coinjoin = chain.tx_with_hash(two_equal_outputs_data["two-equal-outputs-coinjoin-tx"])
    paired = chain.tx_with_hash(two_equal_outputs_data["two-equal-outputs-paired-tx"])
    unpaired = chain.tx_with_hash(two_equal_outputs_data["two-equal-outputs-unpaired-tx"])

    clustering = blocksci.cluster.CoinjoinClusterManager.create_clustering_from_txes(
        chain,
        0,
        len(chain),
        [coinjoin],
        blocksci.heuristics.coinjoin.two_equal_output_consolidation,
        str(tmpdir_factory.mktemp("two-equal-outputs")),
        max_distance=1,
    )

    def cluster_index(address):
        cluster = clustering.cluster_with_address(address)
        assert cluster.address_count() > 0
        return cluster.index

    paired_spent = paired.inputs.to_list()[0].address
    unpaired_spent = unpaired.inputs.to_list()[0].address
    paired_outputs = [output.address for output in paired.outputs.to_list()]
    assert [output.address for output in coinjoin.outputs.to_list()[:2]] == [paired_spent, unpaired_spent]

    # The paired spender is a real candidate: both equal outputs join the CoinJoin output it spends.
    assert cluster_index(paired_outputs[0]) == cluster_index(paired_outputs[1]) == cluster_index(paired_spent)
    # The unpaired spender has no collected output, so its CoinJoin output stays alone.
    assert cluster_index(unpaired_spent) != cluster_index(paired_spent)
