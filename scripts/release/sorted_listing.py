#!/usr/bin/env python3
"""Run a Python script with every directory listing sorted as NTFS sorts it.

    sorted_listing.py SCRIPT [ARGS...]

EXTRA's character_appender.py (and its smashremix_extra package) append each
character's animations, sounds, movesets and additions in os.listdir order,
and that order numbers the files it adds to the ROM. NTFS lists a folder
sorted, but other file systems do not: a StableBit DrivePool pool lists
folder by folder per member disk, FAT/exFAT in creation order. The same tree
then stages a different ROM (2026-12-17: 329 of 5,850 reloc files moved on
this PC's D: pool). This runs SCRIPT (as __main__, in the current directory)
with os.listdir and os.scandir (and so os.walk and pathlib) returning their
entries in NTFS order -- names compared upper-cased, NTFS's collation for
ASCII names, as scripts/nds_nitrofs_order.py does -- on any file system.
"""
from __future__ import annotations

import os
import runpy
import sys

_listdir = os.listdir
_scandir = os.scandir


def _key(name):
    return name.upper()


def listdir(path="."):
    return sorted(_listdir(path), key=_key)


class _Entries:
    """A sorted, closable stand-in for the iterator os.scandir returns."""

    def __init__(self, entries):
        self._it = iter(entries)

    def __iter__(self):
        return self

    def __next__(self):  # os.walk calls next() on it directly
        return next(self._it)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False

    def close(self):
        pass


def scandir(path="."):
    with _scandir(path) as it:
        entries = sorted(it, key=lambda e: _key(e.name))
    return _Entries(entries)


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    script = sys.argv[1]
    sys.argv = sys.argv[1:]
    os.listdir = listdir
    os.scandir = scandir
    sys.path.insert(0, os.path.dirname(os.path.abspath(script)))
    runpy.run_path(script, run_name="__main__")
    return 0


if __name__ == "__main__":
    sys.exit(main())
