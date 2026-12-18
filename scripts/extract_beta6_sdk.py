"""
Project: Haiku ChromeOS EC Port
File: extract_beta6_sdk.py

Purpose:
    Extract C/C++ headers from the exact GCC package selected by Beta6.

Responsibilities:
    - verify the pinned archive before parsing HPKG version 2
    - decode the compressed heap and its attribute tree
    - extract regular header files into a new directory, with a hash manifest

This file intentionally does NOT install packages, extract libraries or links,
generate ABI declarations, or implement a general purpose HPKG reader.
"""

import argparse
import hashlib
import json
import struct
import zlib
from pathlib import Path

from compression import zstd

PACKAGE_SHA256 = "3db3465b7e390eb7f559690a83fa9244683582ba91322bc186d9b6f4d518ed2d"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unpack_heap(data):
    # HPKG v2 uses a big-endian header. The compressed heap is followed by
    # (chunk count - 1) uint16 sizes, each stored one less than the byte count.
    # The TOC and package attributes occupy the end of the uncompressed heap.
    fields = struct.unpack_from(">IHHQHHIQQIIIIQQQ", data)
    (magic, header_size, version, total, minor, compression, chunk_size,
        compressed_size, heap_size, attributes_size, _, _, _,
        toc_size, strings_size, strings_count) = fields
    require(magic == 0x68706B67 and version == 2, "Expected HPKG v2")
    require(total == len(data) and header_size >= 80, "Invalid package length")
    # The pinned package leaves reserved1 nonzero; it carries no format data.
    require(minor == 1, "Unsupported package format")
    require(0 < heap_size < 100_000_000, "Unexpected heap size")
    require(0 < chunk_size <= 65536, "Unexpected heap chunk size")
    require(header_size + compressed_size == total, "Invalid compressed heap")
    require(compression in (1, 2), "Unsupported heap compression")
    count = (heap_size + chunk_size - 1) // chunk_size
    table_size = (count - 1) * 2
    table_start = total - table_size
    sizes = [value + 1 for value in struct.unpack_from(
        ">" + "H" * (count - 1), data, table_start)]
    sizes.append(compressed_size - table_size - sum(sizes))
    heap = bytearray()
    position = header_size
    for size in sizes:
        require(0 < size <= table_start - position, "Invalid chunk extent")
        raw = data[position:position + size]
        position += size
        expected = min(chunk_size, heap_size - len(heap))
        if size == expected:
            block = raw
        elif compression == 2:
            block = zstd.decompress(raw)
        else:
            block = zlib.decompress(raw)
        require(len(block) == expected, "Invalid decompressed chunk size")
        heap.extend(block)
    require(position == table_start and len(heap) == heap_size,
        "Invalid heap boundaries")
    toc_start = heap_size - attributes_size - toc_size
    require(0 <= toc_start and strings_size <= toc_size, "Invalid TOC extent")
    strings = bytes(heap[toc_start:toc_start + strings_size]).split(b"\0")
    require(strings_count <= len(strings), "Invalid TOC string count")
    stream = bytes(heap[toc_start + strings_size:heap_size - attributes_size])
    return bytes(heap[:toc_start]), strings[:strings_count], stream


class AttributeReader:
    def __init__(self, heap, strings, stream):
        self.heap = heap
        self.strings = strings
        self.stream = stream
        self.position = 0

    def read(self, size):
        require(0 <= size <= len(self.stream) - self.position, "Truncated TOC")
        start = self.position
        self.position += size
        return self.stream[start:self.position]

    def integer(self):
        value = 0
        for shift in range(0, 64, 7):
            byte = self.read(1)[0]
            value |= (byte & 127) << shift
            if byte < 128:
                return value
        raise ValueError("Oversized TOC integer")

    def tree(self, depth=0):
        require(depth < 64, "Excessive TOC nesting")
        nodes = []
        while True:
            tag = self.integer()
            if tag == 0:
                return nodes
            # Nonzero tags encode attribute ID, value type, child flag and
            # value encoding, then add one to reserve zero as the terminator.
            tag -= 1
            attribute = tag & 127
            kind = (tag >> 7) & 7
            encoding = (tag >> 11) & 3
            if kind in (1, 2):
                value = int.from_bytes(self.read(1 << encoding), "big",
                    signed=kind == 1)
            elif kind == 3:
                require(encoding in (0, 1), "Invalid string encoding")
                if encoding == 1:
                    index = self.integer()
                    require(index < len(self.strings), "Invalid string index")
                    value = self.strings[index]
                else:
                    end = self.stream.index(b"\0", self.position)
                    value = self.read(end - self.position)
                    self.read(1)
            elif kind == 4:
                require(encoding in (0, 1), "Invalid raw encoding")
                size = self.integer()
                if encoding == 0:
                    value = self.read(size)
                else:
                    offset = self.integer()
                    require(offset + size <= len(self.heap), "Invalid data extent")
                    value = self.heap[offset:offset + size]
            else:
                raise ValueError(f"Unsupported attribute type: {kind}")
            children = self.tree(depth + 1) if tag & (1 << 10) else []
            nodes.append((attribute, value, children))


def extract_headers(nodes, output, parent, manifest):
    for attribute, value, children in nodes:
        if attribute != 0:  # B_HPKG_ATTRIBUTE_ID_DIRECTORY_ENTRY
            continue
        name = value.decode("utf-8")
        require(name not in ("", ".", "..") and
            not any(character in name for character in '/\\:'), "Unsafe entry name")
        path = parent / name
        require(path.resolve().is_relative_to(output), "Entry outside destination")
        attributes = {key: item for key, item, _ in children if key != 0}
        kind = attributes.get(1, 0)  # FILE_TYPE: regular 0, directory 1, link 2
        if kind == 1:
            extract_headers(children, output, path, manifest)
        elif kind == 0 and path.is_relative_to(output / "develop/headers"):
            content = attributes.get(13, b"")  # DATA
            path.parent.mkdir(parents=True, exist_ok=True)
            # Exclusive creation also catches case-folding collisions on Windows.
            with path.open("xb") as header:
                header.write(content)
            manifest[path.relative_to(output).as_posix()] = hashlib.sha256(content).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = args.package.read_bytes()
    require(hashlib.sha256(data).hexdigest() == PACKAGE_SHA256,
        "Package SHA256 differs from the pinned Beta6 GCC package")
    reader = AttributeReader(*unpack_heap(data))
    nodes = reader.tree()
    require(reader.position == len(reader.stream), "Trailing TOC data")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    manifest = {}
    extract_headers(nodes, output, output, manifest)
    require("develop/headers/c++/new" in manifest, "Missing C++ new header")
    require("develop/headers/c++/x86_64-unknown-haiku/bits/c++config.h" in manifest,
        "Missing Haiku C++ configuration")
    (output / "beta6-sdk.json").write_text(json.dumps({
        "package_sha256": PACKAGE_SHA256, "headers": manifest}, indent=2) + "\n",
        encoding="utf-8")
    print(f"[beta6-sdk] Extracted {len(manifest)} official package headers to {output}")


if __name__ == "__main__":
    main()

# end of extract_beta6_sdk.py
