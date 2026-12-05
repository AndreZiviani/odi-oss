#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

"""What a replay of the EPON init table must do to the register mock,
worked out from the emulated trace and not from the table.

    epon_init_expect.py <trace.txt> <fill>

Prints the write log test/odi_epon_init_test.c dumps when it replays the
four phases of the shipped epon_init.bin over a register file that holds
<fill> in every word: a mark a phase, then

    W <off> <value>      a field record, the register as it stands after
    w <addr> <value>     a SoC write
    T/D/R                a table row, in the shape test/odi_switch_mock.h
                         logs one (a run of equal rows is one T, its words,
                         and an R with the run length)
    d <usecs> 0          a wait

The records come from tools/regtrace/mkeponinit.py before its output is
compacted into call records, so this also holds the compaction and the
kernel's fill routines against the trace, row for row.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools", "regtrace"))
import mkeponinit  # noqa: E402


class Log:
    def __init__(self):
        self.lines = []
        self.run = None         # [table, first, words, length]

    def flush(self):
        if self.run and self.run[3] > 1:
            self.lines.append("R 0x%08x 0x%08x" % ((self.run[0] << 16) | self.run[1], self.run[3]))
        self.run = None

    def table(self, table, row, words):
        r = self.run
        if r and r[0] == table and r[2] == words and row == r[1] + r[3]:
            r[3] += 1
            return
        self.flush()
        self.lines.append("T 0x%08x 0x%08x" % ((table << 16) | row, 0))
        for i, w in enumerate(words):
            self.lines.append("D 0x%08x 0x%08x" % ((i << 24) | table, w))
        self.run = [table, row, words, 1]

    def mark(self, tag):
        self.flush()
        self.lines.append("M 0x%08x 0x%08x" % (tag, 0))

    def add(self, kind, addr, val):
        self.lines.append("%s 0x%08x 0x%08x" % (kind, addr, val))


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__)
    trace = mkeponinit.read_trace(argv[1])
    fill = int(argv[2], 0)
    regs = {}
    log = Log()
    phases = (("modeset", mkeponinit.modeset(trace)), ("pins", mkeponinit.PINS),
              ("mac", mkeponinit.mac(trace)), ("dp", trace["dp"]))
    for n, (_, recs) in enumerate(phases):
        log.mark(n)
        for r in recs:
            if r[0] == "F":
                v = (regs.get(r[1], fill) & ~r[2] & 0xffffffff) | r[3]
                regs[r[1]] = v
                log.add("W", r[1], v)
            elif r[0] == "T":
                log.table(r[1], r[2], r[3])
            elif r[0] == "S":
                log.add("w", r[1], r[2])
            else:
                log.add("d", r[1], 0)
    log.flush()
    sys.stdout.write("\n".join(log.lines) + "\n")


if __name__ == "__main__":
    main(sys.argv)
