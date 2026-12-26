"""Verify the native package and the separate documentation and benchmark requirements."""

from importlib import import_module
from importlib.metadata import version
from pathlib import Path
from pkgutil import walk_packages

from packaging.requirements import Requirement

import blocksci


for module in walk_packages(blocksci.__path__, "blocksci."):
    import_module(module.name)

for path in (Path("docs/requirements.txt"), Path("test/requirements.txt")):
    for line in path.read_text().splitlines():
        spec = line.partition("#")[0].strip()
        if not spec:
            continue
        requirement = Requirement(spec)
        if requirement.marker is None or requirement.marker.evaluate():
            installed = version(requirement.name)
            if installed not in requirement.specifier:
                raise SystemExit(f"{path} requires {spec}, found {installed}")
