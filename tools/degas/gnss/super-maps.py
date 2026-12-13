#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Generate read-only dm-linear tables from a Xiaomi 14T super metadata dump."""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess

PARTITIONS = ("system", "vendor", "system_ext", "product", "odm")


def table(layout, partition, device_size):
    section = re.search(
        rf"(?m)^  Name: {partition}$\n(.*?)(?=^-{{5,}}$)", layout, re.S | re.M
    )
    if section is None:
        raise ValueError(f"{partition}: missing from logical partition table")
    attributes, separator, extents = section[1].partition("  Extents:\n")
    if not separator or "Attributes: readonly" not in attributes:
        raise ValueError(f"{partition}: expected a read-only logical partition")

    next_begin = 0
    rows = []
    for line in extents.splitlines():
        extent = re.fullmatch(r"    (\d+) \.\. (\d+) linear super (\d+)", line)
        if extent is None:
            raise ValueError(f"{partition}: unsupported extent {line!r}")
        start, end, offset = map(int, extent.groups())
        length = end - start + 1
        if start != next_begin or length <= 0 or offset <= 0 or (offset + length) * 512 > device_size:
            raise ValueError(f"{partition}: invalid extent {line!r}")
        rows.append(f"{start} {length} linear /dev/disk/by-partlabel/super {offset}\n")
        next_begin = end + 1
    if not rows:
        raise ValueError(f"{partition}: empty extent table")
    return "".join(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("metadata", type=Path, help="first 1 MiB of the phone's super partition")
    parser.add_argument("output", type=Path, help="directory for generated tables")
    args = parser.parse_args()
    metadata = args.metadata.read_bytes()
    if len(metadata) != 1024 * 1024:
        parser.error("metadata must be exactly 1 MiB")
    layout = subprocess.check_output(["lpdump", "--slot=0", str(args.metadata)], text=True)
    devices = layout.split("Block device table:", 1)[1].split("Group table:", 1)[0]
    names = re.findall(r"(?m)^  Partition name: (.+)$", devices)
    size = re.search(r"(?m)^  Size: (\d+) bytes$", devices)
    if names != ["super"] or size is None:
        parser.error("expected a single super device")
    tables = {name: table(layout, f"{name}_a", int(size[1])) for name in PARTITIONS}
    args.output.mkdir(parents=True, exist_ok=True)
    for name, contents in tables.items():
        (args.output / f"{name}-readonly.table").write_text(contents)
    (args.output / "super-metadata.sha256").write_text(hashlib.sha256(metadata).hexdigest() + "\n")


if __name__ == "__main__":
    main()
