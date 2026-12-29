"""Disk parser cursor regressions; run against a rebuilt blocksci_parser."""
import json
from pathlib import Path
import shutil
import subprocess

import pytest


REGTEST_BLOCKS = Path(__file__).resolve().parents[1] / "files/btc/regtest/blocks/blk00000.dat"


@pytest.fixture
def disk_parser(tmp_path):
    parser = shutil.which("blocksci_parser")
    if parser is None:
        pytest.skip("requires the rebuilt parser")
    source = tmp_path / "source"
    blocks = source / "blocks"
    blocks.mkdir(parents=True)
    index = tmp_path / "index"
    index.mkdir()
    config = index / "config.json"
    subprocess.run([parser, str(config), "generate-config", "bitcoin_regtest", str(index / "parsed"),
                    "--disk", str(source)], check=True, capture_output=True)
    return [parser, str(config), "update"], blocks, index / "parsed/parser"


@pytest.mark.btc
def test_generate_config_preserves_incompatible_index(disk_parser):
    update, blocks, index = disk_parser
    config = Path(update[1])
    original = json.loads(config.read_text())
    original["version"] -= 1
    config.write_text(json.dumps(original))
    chain = index.parent / "chain"
    chain.mkdir(parents=True, exist_ok=True)
    (chain / "block.dat").touch()
    generate = update[:2] + [
        "generate-config", "bitcoin_regtest", str(index.parent), "--disk", str(blocks.parent)
    ]
    failed = subprocess.run(generate, capture_output=True, text=True)
    assert failed.returncode == 1
    assert "fresh data directory" in failed.stderr
    assert json.loads(config.read_text()) == original


@pytest.mark.btc
def test_resume_cursor_survives_an_empty_preallocated_tail(disk_parser):
    update, blocks, index = disk_parser
    shutil.copyfile(REGTEST_BLOCKS, blocks / "blk00000.dat")
    (blocks / "blk00001.dat").write_bytes(bytes(4096))
    subprocess.run(update, check=True, capture_output=True)
    cursor_path = index / "blockList.dat.resume.json"
    cursor = json.loads(cursor_path.read_text())
    assert cursor["file_number"] == 0
    assert cursor["data_offset"] + cursor["block_size"] <= REGTEST_BLOCKS.stat().st_size
    # No new data: preserve the same cursor despite the empty next file.
    subprocess.run(update, check=True, capture_output=True)
    assert json.loads(cursor_path.read_text()) == cursor
    # Missing the real resume file is an error, never a successful no-op update.
    (blocks / "blk00000.dat").unlink()
    failed = subprocess.run(update, capture_output=True, text=True)
    assert failed.returncode != 0
    assert "resume block file is missing" in failed.stdout + failed.stderr
    assert not (index.parent / "blocksci_parser.pid").exists()


@pytest.mark.btc
def test_failed_block_file_read_preserves_index_and_cursor(disk_parser):
    update, blocks, index = disk_parser
    data = REGTEST_BLOCKS.read_bytes()
    magic = data[:4]
    last = data.rindex(magic)
    penultimate = data.rindex(magic, 0, last)
    (blocks / "blk00000.dat").write_bytes(data[:penultimate])
    subprocess.run(update, check=True, capture_output=True)
    block_list = index / "blockList.dat"
    cursor = index / "blockList.dat.resume.json"
    previous_index = block_list.read_bytes()
    previous_cursor = cursor.read_bytes()

    # The middle file lacks the length field. A later worker can still read a valid block.
    broken = blocks / "blk00001.dat"
    broken.write_bytes(magic)
    (blocks / "blk00002.dat").write_bytes(data[last:])
    failed = subprocess.run(update, capture_output=True, text=True, timeout=30)
    assert failed.returncode == 1
    assert broken.name in failed.stderr
    assert block_list.read_bytes() == previous_index
    assert cursor.read_bytes() == previous_cursor

    # Repairing the file must be enough to retry without removing a stale parser lock.
    broken.write_bytes(data[penultimate:last])
    retry = subprocess.run(update, check=True, capture_output=True, text=True, timeout=30)
    assert "Adding 2 blocks" in retry.stdout
    assert json.loads(cursor.read_text())["file_number"] == 2


@pytest.mark.btc
def test_v5_config_requires_reparse(tmp_path):
    import blocksci
    config = tmp_path / "config.json"
    config.write_text(json.dumps({"version": 5}))
    with pytest.raises(RuntimeError, match="fresh data directory"):
        blocksci.Blockchain(str(config))


@pytest.mark.btc
def test_index_version_is_checked_independently_of_config_name(disk_parser):
    import blocksci

    update, blocks, index = disk_parser
    shutil.copyfile(REGTEST_BLOCKS, blocks / "blk00000.dat")
    subprocess.run(update, check=True, capture_output=True)
    marker = index.parent / "index.version"
    assert json.loads(Path(update[1]).read_text())["version"] == 6
    assert marker.read_text().strip() == "6"
    renamed = Path(update[1]).with_name("other.json")
    generate = [update[0], str(renamed), "generate-config", "bitcoin_regtest",
                str(index.parent), "--disk", str(blocks.parent)]
    for version in (None, "5", "6 junk"):
        if version is None:
            marker.unlink()
        else:
            marker.write_text(version)
        for command in (generate, update):
            failed = subprocess.run(command, capture_output=True, text=True)
            assert failed.returncode == 1
            assert "fresh data directory" in failed.stderr
        assert not renamed.exists()
        assert not (index.parent / "blocksci_parser.pid").exists()
        with pytest.raises(RuntimeError, match="fresh data directory"):
            blocksci.Blockchain(update[1])

    marker.write_text("6\n")
    subprocess.run(generate, check=True, capture_output=True)
    subprocess.run([update[0], str(renamed), "update"], check=True, capture_output=True)
