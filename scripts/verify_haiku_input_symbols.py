#!/usr/bin/env python3
"""
Project: Haiku Terra Input
File: verify_haiku_input_symbols.py
Purpose: Check linked add-on imports against the installed system's exports.
Responsibilities: Compare required dynamic symbols, including ELF versions.
This file does not load modules, validate C++ layouts, or access input hardware.
"""

import argparse
import subprocess
from pathlib import Path


def dynamic_symbols(file):
    """Read symbol names without loading the ELF image or running its code."""
    result = subprocess.run(
        ["readelf", "--dyn-syms", "--wide", str(file)],
        check=True, capture_output=True, text=True,
    )
    imports = set()
    exports = set()
    for line in result.stdout.splitlines():
        fields = line.split()
        if len(fields) < 8 or not fields[0].rstrip(":").isdigit():
            continue
        binding, section, name = fields[4], fields[6], fields[7]
        if section == "UND":
            # Undefined weak symbols are optional under the ELF loader contract.
            if binding == "GLOBAL":
                imports.add(name)
        elif binding in ("GLOBAL", "WEAK"):
            exports.add(name.replace("@@", "@"))
            if "@@" in name or "@" not in name:
                exports.add(name.split("@", 1)[0])
    return imports, exports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    parser.add_argument("--exports", type=Path, action="append", required=True)
    args = parser.parse_args()
    for file in [args.module, *args.exports]:
        if not file.is_file():
            parser.error(f"Missing ELF file: {file}")
    required, _ = dynamic_symbols(args.module)
    available = set()
    for file in args.exports:
        _, provided = dynamic_symbols(file)
        available.update(provided)
    missing = sorted(required - available)
    if missing:
        print(f"Unresolved installed-system imports for {args.module}:")
        print("\n".join(missing))
        return 1
    print(f"INSTALLED_EXPORTS_OK {args.module.name}: {len(required)} required symbols")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

# end of verify_haiku_input_symbols.py
