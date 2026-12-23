"""The sum that says whether a file came from the card as it was built. The
generators and nds_file_sums.py write it into the files; the game adds the words
up again as it reads them (src/nds/nds_word_sum.c).

Two sums over the 32-bit words, modulo 2^32: a, the words, and b, a after every
word, so that a word that changed, moved or fell out shows. The value mixes them.
"""
from __future__ import annotations

import sys
from array import array
from itertools import accumulate

MASK = 0xFFFFFFFF


def words(data: bytes, big: bool = False) -> array:
    """`data` as 32-bit words, zeros behind it up to a whole one."""
    out = array("I", bytes(data) + bytes(-len(data) % 4))
    if out.itemsize != 4:
        raise SystemExit("nds_word_sum: this Python has no 32-bit array('I')")
    if big != (sys.byteorder == "big"):
        out.byteswap()
    return out


def word_sum(*pieces: array) -> int:
    """The sum of the pieces' words, one after another."""
    a = b = 0
    for piece in pieces:
        after = list(accumulate(piece, initial=a))
        a = after[-1] & MASK
        b += sum(after) - after[0]
    b &= MASK
    return a ^ ((b << 7 | b >> 25) & MASK)
