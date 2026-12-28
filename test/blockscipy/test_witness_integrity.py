"""Verify the checksum of each witness table on a private regtest index."""
from pathlib import Path
import subprocess

import pytest


FIXTURE = Path(__file__).resolve().parents[1] / "files/taproot/btc/regtest"


@pytest.mark.btc
def test_incompatible_index_preserves_existing_report(tmp_path):
    config = tmp_path / "old.json"
    config.write_text('{"version": 5}')
    report = tmp_path / "checksums.txt"
    report.write_text("existing report")
    failed = subprocess.run(["blocksci_check_integrity", str(config), "--file", str(report)],
                            text=True, capture_output=True)
    assert failed.returncode == 1
    assert "fresh data directory" in failed.stderr
    assert report.read_text() == "existing report"


def witness_checksums(config):
    output = subprocess.check_output(["blocksci_check_integrity", str(config)], text=True)
    return {name: checksum for checksum, name in
            (line.split() for line in output.splitlines() if "(WITNESS_" in line)}


@pytest.mark.btc
def test_witness_checksums_cover_script_headers(tmp_path):
    config = tmp_path / "config.json"
    parser = ["blocksci_parser", str(config)]
    subprocess.run(parser + ["generate-config", "bitcoin_regtest", str(tmp_path),
                             "--disk", str(FIXTURE)], check=True, capture_output=True)
    subprocess.run(parser + ["update"], check=True, capture_output=True)
    baseline = witness_checksums(config)
    assert set(baseline) == {"(WITNESS_TAPROOT)", "(WITNESS_UNKNOWN)"}
    for kind in ("witness_taproot", "witness_unknown"):
        path = tmp_path / "scripts" / (kind + "_data.dat")
        original = path.read_bytes()
        # The first record starts with three uint32_t fields in ScriptDataBase.
        for offset in (0, 4, 8):
            changed = bytearray(original)
            changed[offset] ^= 1
            path.write_bytes(changed)
            checksums = witness_checksums(config)
            assert {key for key in baseline if checksums[key] != baseline[key]} == {
                "(" + kind.upper() + ")"
            }
        path.write_bytes(original)
    assert witness_checksums(config) == baseline
