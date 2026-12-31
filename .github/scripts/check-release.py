#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Check that a bundle is complete, for the right watch and of the right version."""

import json
import struct
import sys
import zipfile
import zlib

BOARD = "obelix_pvt"


def check_slot(bundle, slot, version):
    manifest = json.loads(bundle.read(f"slot{slot}/manifest.json"))
    firmware = manifest["firmware"]
    expected = {"type": "normal", "hwrev": BOARD, "slot": slot, "versionTag": version}
    for key, value in expected.items():
        if firmware[key] != value:
            sys.exit(f"slot{slot}: {key} is {firmware[key]!r}, not {value!r}")

    image = bundle.read(f"slot{slot}/{firmware['name']}")
    resources = bundle.read(f"slot{slot}/{manifest['resources']['name']}")
    if (
        len(image) != firmware["size"]
        or len(resources) != manifest["resources"]["size"]
    ):
        sys.exit(f"slot{slot}: a file doesn't have the size of the manifest")

    # Header of the image: magic, header size, a 64-bit field, offset, length, checksum
    _, _, _, offset, _, crc = struct.unpack("<LLQLLL", image[:28])
    if zlib.crc32(image[offset:]) != crc:
        sys.exit(f"slot{slot}: wrong checksum")
    return image, resources


def main():
    path, version = sys.argv[1:]
    with zipfile.ZipFile(path) as bundle:
        if bundle.testzip():
            sys.exit("The file is damaged")
        first = check_slot(bundle, 0, version)
        second = check_slot(bundle, 1, version)
    if first[0] == second[0]:
        sys.exit("Both slots have the same firmware")
    if first[1] != second[1]:
        sys.exit("The slots have different resources")
    print(f"{path} is fine")


if __name__ == "__main__":
    main()
