#!/bin/bash

set -e

cd /mnt/blocksci
uv lock --project /blocksci --check
# Keep the separately built binding and install the optional tools only for tests.
uv sync --project /blocksci --locked --inexact --all-groups
uv pip check
deptry blockscipy/blocksci
python3 test/check_dependencies.py

cd test/blockscipy
pytest
