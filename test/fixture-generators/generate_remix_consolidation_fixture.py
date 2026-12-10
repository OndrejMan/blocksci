"""Generate the regtest fixture for remixes and consolidations in the anonymity degradation.

Run from test/testchain-generator (the runner copies bitcoin.conf from the working directory)
with a Bitcoin Core daemon that still creates a default wallet, e.g. 0.20.1:

    cd test/testchain-generator
    python3 ../fixture-generators/generate_remix_consolidation_fixture.py --exec <path/to/bitcoind>
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", "testchain-generator"))

from testchain.motifs.general import FinalizeChain, SetupChain  # noqa: E402
from testchain.runner import Generator, Runner  # noqa: E402

# The 1m Whirlpool pool; a premix input may exceed it by less than 110 000 satoshi.
POOL = 0.01
PREMIX = 0.0101


class RemixAndConsolidation(Generator):
    """Two linked Whirlpool-shaped rounds and one plain transaction that merges two mixed outputs.

    The first round has five pool-sized outputs. The second round, mined a block later, spends two
    of them among the inputs of other participants (a remix). The plain transaction spends two
    more together, which only their one owner can do (a consolidation). The fifth stays unspent.
    """

    def fund(self, values):
        sources = [self.next_address("p2wpkh") for _ in values]
        for source, value in zip(sources, values):
            self.fund_address(source, value)
        return sources

    def spend(self, sources, recipients, values):
        for recipient, value in zip(recipients, values):
            recipient.value = value
        return self.create_transaction(sources, recipients, values)

    def run(self):
        # Every funding transaction spends its own mature coinbase output.
        self.generate_block(10)
        # The Whirlpool detector wants at least one pool-sized input in every round.
        first_inputs = self.fund([POOL] + [PREMIX] * 4)
        second_premix = self.fund([PREMIX] * 3)
        self.generate_block(1)

        first_outputs = [self.next_address("p2wpkh") for _ in range(5)]
        first_txid = self.spend(first_inputs, first_outputs, [POOL] * 5)
        self.generate_block(1)

        second_outputs = [self.next_address("p2wpkh") for _ in range(5)]
        second_txid = self.spend(first_outputs[:2] + second_premix, second_outputs, [POOL] * 5)
        consolidation_txid = self.spend(first_outputs[2:4], [self.next_address("p2wpkh")], [2 * POOL - self.fee])
        self.generate_block(1)

        self.log_value("remix-consolidation-first-round-tx", first_txid)
        self.log_value("remix-consolidation-second-round-tx", second_txid)
        self.log_value("remix-consolidation-plain-tx", consolidation_txid)


parser = argparse.ArgumentParser(description="Generate the remix and consolidation test fixture.")
parser.add_argument("--output-dir", default="../files/remix-consolidation/", help="Fixture output directory")
parser.add_argument("--exec", default="bitcoind", help="Path to the Bitcoin Core daemon")
args = parser.parse_args()

generator = Runner(args.output_dir, "btc", args.exec)
generator.add_generator(SetupChain)
generator.add_generator(RemixAndConsolidation)
generator.add_generator(FinalizeChain)
generator.run()
