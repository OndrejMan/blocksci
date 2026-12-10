import pytest
import subprocess
import os


CHAIN_MARKERS = {"btc", "bch", "ltc"}


def pytest_addoption(parser):
    parser.addoption("--btc", action="store_true", help="Run tests for Bitcoin")
    parser.addoption("--bch", action="store_true", help="Run tests for Bitcoin Cash")
    parser.addoption("--ltc", action="store_true", help="Run tests for Litecoin")


def pytest_generate_tests(metafunc):
    metafunc.fixturenames.append("chain_name")
    chains = []
    if metafunc.config.option.btc:
        chains += ["btc"]
    if metafunc.config.option.bch:
        chains += ["bch"]
    if metafunc.config.option.ltc:
        chains += ["ltc"]
    if not chains:
        chains = ["btc", "bch", "ltc"]
    metafunc.parametrize("chain_name", chains, scope="session")


def pytest_runtest_call(item):
    chain_markers = {marker.name for marker in item.iter_markers()} & CHAIN_MARKERS
    if chain_markers:
        # chain_name is parametrized for every test, but it only shows up in
        # funcargs for tests that request a chain fixture.
        chain_name = item.callspec.params["chain_name"]
        if chain_name not in chain_markers:
            pytest.skip("Skipping test for chain {}".format(chain_name))


@pytest.fixture(scope="session")
def chain(tmpdir_factory, chain_name):
    temp_dir = tmpdir_factory.mktemp(chain_name)
    chain_dir = str(temp_dir)
    self_dir = os.path.dirname(os.path.realpath(__file__))

    if chain_name == "btc":
        blocksci_chain_name = "bitcoin_regtest"
    elif chain_name == "bch":
        blocksci_chain_name = "bitcoin_cash_regtest"
    elif chain_name == "ltc":
        blocksci_chain_name = "litecoin_regtest"
    else:
        raise ValueError("Invalid chain name {}".format(chain_name))

    create_config_cmd = [
        "blocksci_parser",
        chain_dir + "/config.json",
        "generate-config",
        blocksci_chain_name,
        chain_dir,
        "--disk",
        "{}/../files/{}/regtest/".format(self_dir, chain_name),
        "--max-block",
        "100",
    ]
    parse_cmd = ["blocksci_parser", chain_dir + "/config.json", "update"]

    # Parse the chain up to block 100 only
    subprocess.run(create_config_cmd, check=True)
    subprocess.run(parse_cmd, check=True)

    # Now parse the remainder of the chain
    subprocess.run(create_config_cmd[:-2], check=True)
    subprocess.run(parse_cmd, check=True)

    import blocksci
    chain = blocksci.Blockchain(chain_dir + "/config.json")
    return chain


@pytest.fixture
def json_data(chain_name):
    import json

    with open("../files/{}/output.json".format(chain_name), "r") as f:
        return json.load(f)


@pytest.fixture(scope="session")
def linked_coinjoin_chain(tmpdir_factory):
    """A regtest chain whose CoinJoins are recognised by the JoinMarket detector.

    The main regtest fixture cannot be used for protocol detection: every
    detector except JoinMarket is gated on mainnet block heights, and its
    coinjoin motif has too few equal outputs for JoinMarket to fire.
    """
    chain_dir = str(tmpdir_factory.mktemp("linked_coinjoin"))
    self_dir = os.path.dirname(os.path.realpath(__file__))
    fixture_dir = os.path.join(self_dir, "../files/linked-coinjoin/btc/regtest")
    config_path = os.path.join(chain_dir, "config.json")

    subprocess.run(
        [
            "blocksci_parser",
            config_path,
            "generate-config",
            "bitcoin_regtest",
            chain_dir,
            "--disk",
            fixture_dir,
        ],
        check=True,
    )
    subprocess.run(["blocksci_parser", config_path, "update"], check=True)

    import blocksci
    return blocksci.Blockchain(config_path)


@pytest.fixture
def linked_coinjoin_data():
    import json

    self_dir = os.path.dirname(os.path.realpath(__file__))
    path = os.path.join(self_dir, "../files/linked-coinjoin/btc/output.json")
    with open(path, "r") as f:
        return json.load(f)


@pytest.fixture(scope="session")
def repeated_change_chain(tmpdir_factory):
    """A regtest chain whose JoinMarket-shaped rounds have repeated change.

    The JoinMarket detector rejects these rounds, while subset matching finds them.
    """
    chain_dir = str(tmpdir_factory.mktemp("repeated_change"))
    self_dir = os.path.dirname(os.path.realpath(__file__))
    fixture_dir = os.path.join(self_dir, "../files/repeated-change/btc/regtest")
    config_path = os.path.join(chain_dir, "config.json")

    subprocess.run(
        [
            "blocksci_parser",
            config_path,
            "generate-config",
            "bitcoin_regtest",
            chain_dir,
            "--disk",
            fixture_dir,
        ],
        check=True,
    )
    subprocess.run(["blocksci_parser", config_path, "update"], check=True)

    import blocksci
    return blocksci.Blockchain(config_path)


@pytest.fixture
def repeated_change_data():
    import json

    self_dir = os.path.dirname(os.path.realpath(__file__))
    path = os.path.join(self_dir, "../files/repeated-change/btc/output.json")
    with open(path, "r") as f:
        return json.load(f)


@pytest.fixture(scope="session")
def two_equal_outputs_chain(tmpdir_factory):
    """A regtest chain with one CoinJoin and two spenders the two-equal-output heuristic examines.

    Generated by test/fixture-generators/generate_two_equal_outputs_fixture.py.
    """
    chain_dir = str(tmpdir_factory.mktemp("two_equal_outputs"))
    self_dir = os.path.dirname(os.path.realpath(__file__))
    fixture_dir = os.path.join(self_dir, "../files/two-equal-outputs/btc/regtest")
    config_path = os.path.join(chain_dir, "config.json")

    subprocess.run(
        [
            "blocksci_parser",
            config_path,
            "generate-config",
            "bitcoin_regtest",
            chain_dir,
            "--disk",
            fixture_dir,
        ],
        check=True,
    )
    subprocess.run(["blocksci_parser", config_path, "update"], check=True)

    import blocksci
    return blocksci.Blockchain(config_path)


@pytest.fixture
def two_equal_outputs_data():
    import json

    self_dir = os.path.dirname(os.path.realpath(__file__))
    path = os.path.join(self_dir, "../files/two-equal-outputs/btc/output.json")
    with open(path, "r") as f:
        return json.load(f)


@pytest.fixture(scope="session")
def remix_consolidation_chain(tmpdir_factory):
    """A regtest chain with two linked Whirlpool-shaped rounds and a plain consolidation.

    Generated by test/fixture-generators/generate_remix_consolidation_fixture.py.
    """
    chain_dir = str(tmpdir_factory.mktemp("remix_consolidation"))
    self_dir = os.path.dirname(os.path.realpath(__file__))
    fixture_dir = os.path.join(self_dir, "../files/remix-consolidation/btc/regtest")
    config_path = os.path.join(chain_dir, "config.json")

    subprocess.run(
        [
            "blocksci_parser",
            config_path,
            "generate-config",
            "bitcoin_regtest",
            chain_dir,
            "--disk",
            fixture_dir,
        ],
        check=True,
    )
    subprocess.run(["blocksci_parser", config_path, "update"], check=True)

    import blocksci
    return blocksci.Blockchain(config_path)


@pytest.fixture
def remix_consolidation_data():
    import json

    self_dir = os.path.dirname(os.path.realpath(__file__))
    path = os.path.join(self_dir, "../files/remix-consolidation/btc/output.json")
    with open(path, "r") as f:
        return json.load(f)
