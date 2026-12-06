"""Generate the regtest fixture for the two-equal-output clustering heuristic.

Run from test/testchain-generator (the runner copies bitcoin.conf from the working directory)
with a Bitcoin Core daemon that still creates a default wallet, e.g. 0.20.1:

    cd test/testchain-generator
    python3 ../fixture-generators/generate_two_equal_outputs_fixture.py --exec <path/to/bitcoind>
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", "testchain-generator"))

from testchain.motifs.general import FinalizeChain, SetupChain  # noqa: E402
from testchain.runner import Generator, Runner  # noqa: E402


class TwoEqualOutputCandidates(Generator):
    """One CoinJoin whose first two outputs are spent by two candidates of the heuristic.

    Clustered with max_distance=1, only the CoinJoin's own inputs and outputs are collected.
    The paired spender pays two equal outputs back to CoinJoin input addresses, so both are
    collected; the unpaired spender pays only to fresh addresses, so none of its outputs is.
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
        coinjoin_inputs = self.fund([0.20, 0.21, 0.22, 0.23, 0.24])
        paired_extra = self.fund([0.30] * 4)
        unpaired_extra = self.fund([0.05] * 4)
        self.generate_block(1)

        mix_outputs = [self.next_address("p2wpkh") for _ in range(5)]
        change_outputs = [self.next_address("p2wpkh") for _ in range(5)]
        coinjoin_txid = self.spend(
            coinjoin_inputs, mix_outputs + change_outputs, [0.10] * 5 + [0.0999, 0.11, 0.12, 0.13, 0.1399])
        self.generate_block(1)

        # Output 0 of the CoinJoin is examined first, so this candidate's vector is freed just before
        # the unpaired candidate reserves one of the same size.
        paired_txid = self.spend(
            [mix_outputs[0]] + paired_extra, [coinjoin_inputs[0], coinjoin_inputs[1]], [0.65, 0.6499])
        unpaired_txid = self.spend(
            [mix_outputs[1]] + unpaired_extra, [self.next_address("p2wpkh"), self.next_address("p2wpkh")],
            [0.15, 0.1499])
        self.generate_block(1)

        self.log_value("two-equal-outputs-coinjoin-tx", coinjoin_txid)
        self.log_value("two-equal-outputs-paired-tx", paired_txid)
        self.log_value("two-equal-outputs-unpaired-tx", unpaired_txid)


parser = argparse.ArgumentParser(description="Generate the two-equal-output clustering test fixture.")
parser.add_argument("--output-dir", default="../files/two-equal-outputs/", help="Fixture output directory")
parser.add_argument("--exec", default="bitcoind", help="Path to the Bitcoin Core daemon")
args = parser.parse_args()

generator = Runner(args.output_dir, "btc", args.exec)
generator.add_generator(SetupChain)
generator.add_generator(TwoEqualOutputCandidates)
generator.add_generator(FinalizeChain)
generator.run()
