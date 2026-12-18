"""
Project: Haiku ChromeOS EC Port
File: audit_beta6_dependencies.py

Purpose:
    Verify the provenance of every file in a completed compiler dependency list.

Responsibilities:
    - compare consumed release headers with the pinned source archive
    - compare SDK headers and project inputs with their recorded hashes
    - allow only the explicitly selected Clang resource directory otherwise
    - save a per-file provenance report alongside the compiler results

This file intentionally does NOT modify headers, generate ABI declarations,
compile sources, or claim that relocatable objects are linked modules.
"""

import argparse
import hashlib
import json
import re
import tarfile
from pathlib import Path


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def dependency_paths(run):
    paths = set()
    for dependency in run.glob("*.d"):
        text = dependency.read_text(encoding="utf-8-sig")
        text = re.sub(r"\\\r?\n", " ", text)
        _, separator, body = text.partition(": ")
        if not separator:
            raise ValueError(f"Invalid dependency file: {dependency}")
        for token in re.split(r"(?<!\\)\s+", body.strip()):
            paths.add(Path(token.replace(r"\ ", " ").replace("$$", "$")).resolve())
    if not paths:
        raise ValueError("Compiler produced no dependency files")
    return paths


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    run = args.run.resolve()
    repo = Path(__file__).resolve().parent.parent
    release = repo / "build/beta6-source"
    sdk = repo / "build/beta6-sdk"
    summary = json.loads((run / "summary.json").read_text(encoding="utf-8-sig"))
    resources = Path(summary["compiler_resource_headers"]).resolve()
    inputs = {Path(name).resolve(): value.lower()
        for name, value in summary["input_sha256_before"].items()}
    sdk_hashes = json.loads((sdk / "beta6-sdk.json").read_text(encoding="utf-8-sig"))["headers"]
    archive = repo / f"build/haiku-{summary['revision']}.tar.gz"
    if digest(archive) != summary["source_archive_sha256"].lower():
        raise ValueError("Source archive hash changed")

    records = {}
    pending = {}
    for path in sorted(dependency_paths(run)):
        actual = digest(path)
        if path.is_relative_to(release):
            relative = path.relative_to(release).as_posix()
            pending[f"haiku-{summary['revision']}/{relative}"] = (path, actual)
            origin = "pinned Haiku source archive"
        elif path.is_relative_to(sdk):
            relative = path.relative_to(sdk).as_posix()
            if sdk_hashes.get(relative) != actual:
                raise ValueError(f"SDK dependency hash mismatch: {path}")
            origin = "pinned Haiku GCC package"
        elif path.is_relative_to(resources):
            origin = "selected Clang compiler resource headers"
        elif path in inputs:
            if inputs[path] != actual:
                raise ValueError(f"Project input changed since compilation: {path}")
            origin = "fingerprinted project or staged PS/2 source"
        else:
            raise ValueError(f"Dependency outside the selected source and header roots: {path}")
        records[str(path)] = {"sha256": actual, "origin": origin}

    # Read the archive once. No extraction or source-tree mutation is needed
    # to prove that the actual release headers match the downloaded snapshot.
    with tarfile.open(archive, "r|gz") as source:
        for member in source:
            if member.name not in pending:
                continue
            path, actual = pending.pop(member.name)
            if not member.isfile():
                raise ValueError(f"Expected regular release header: {member.name}")
            with source.extractfile(member) as header:
                expected = hashlib.file_digest(header, "sha256").hexdigest()
            if actual != expected:
                raise ValueError(f"Release header differs from pinned archive: {path}")
            if not pending:
                break
    if pending:
        raise ValueError(f"Dependencies absent from source archive: {sorted(pending)}")
    report = run / "dependency-audit.json"
    report.write_text(json.dumps({"success": True, "files": records}, indent=2)
        + "\n", encoding="utf-8")
    print(f"[beta6-check] Audited {len(records)} dependencies against their recorded origins")


if __name__ == "__main__":
    main()

# end of audit_beta6_dependencies.py
