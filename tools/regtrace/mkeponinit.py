#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

"""Build the EPON init replay table from the trace of the stock firmware's
EPON bring-up.

    mkeponinit.py <trace.txt> [out.bin]

The trace is test/fixtures/epon-stock-emu.txt: the register field writes,
table rows, SoC writes and waits the switch code of the stock kernel makes
for an EPON line, phase by phase, recorded under an emulator (docs/EPON.md,
"Where the bring-up comes from"; the file header has the line format). This
turns it into
the epon_init blob (replayblob.py has the format; tools/regtrace/tables/
epon_init.txt is the dump of this output with its table sweeps compacted
into call records), which the kernel replays one phase at a time
(odi_epon_init.c).

The phases of the table, in replay order (EPON_PHASES of replayblob.py):

    modeset  the PON MAC mode set to EPON: the PON buffer block, the PON
             SerDes, the frame length of the PON port, the upstream flow
             to queue map
    pins     the pin the mode set drives at its end
    mac      the EPON MAC init: MPCP timing, the LLID queue layout, the
             interrupt mask
    dp       the data path the stock OAM daemon sets up when it starts:
             VLAN and S-VLAN, priority to queue, the upstream queues of
             LLID 0, the classification rules

A record is written as the trace has it, with these exceptions, each a
decision of this image and not something the trace leaves open:

modeset
  - The two PON buffer base addresses (0xf020e8, 0xf0a0b8) are the DRAM
    windows this kernel reserves (RTL8686_PBO_* of rtl8686regs.h). The
    stock kernel takes them from its own boot allocator, which the
    emulator does not run, so the trace holds 0.
  - The swap of the two frame length profiles is left out. The stock code
    compares the two profile registers and, when the second holds less
    than the first, swaps their contents and flips every port's choice:
    no port's limit changes, and which way it goes depends on what
    0x023034 holds at reset, which the emulator cannot know. The PON port
    keeps profile 1 (MAX_FRAME_LEN_1), as on the GPON side of this driver.
  - The four flow control writes (0x02311c, 0x023120) take the values a
    real stick ends with at the same point of its GPON mode set
    (tools/regtrace/tables/sdkinit.txt, the gpon verb): the stock code
    adds 0x30 to two fields it reads from 0x0230e4 and 0x0230e8, the
    emulator reads 0 there, and both modes run the same code.
  - The pin writes at its end go to the pins phase, below.
pins
  - The stock mode set ends by driving one GPIO, the number of which
    comes from board data the emulator does not have (it drives pin 0).
    The three records here are the ones a real stick makes at that point
    of its GPON mode set (sdkinit.txt, the last three of the gpon verb).
mac
  - The TX-disable pin (GPIO 13: two SoC writes and its pin select) is
    left out. The laser is the business of the `laser` verb, which lights
    it only for a laser driver this image knows (odi_board.h).
  - The unmask of the EPON source in CHIP_IRQ_ENABLE is left out: the
    driver unmasks it once its handler is in place (odi_epon.c).
dp
  - The ACL set-up of the stock daemon (its `acl` phase) is left out: its
    rules trap ARP, DHCP and frames for the stick's MAC from the fibre to
    the CPU for the stock management, which this image does not offer
    from the fibre; the platform step of this driver already cleans the
    ACL tables and enables ACL on the same two ports.
  - Its `misc` phase is left out: loop detection on, and a rate limit and
    another priority table on the CPU port, none of which the data path
    needs and the last two of which would throttle this image's
    management.
  - `oamup`, the one write the daemon makes when OAM discovery completes,
    is driver code (odi_epon_hw_oam_up()).

Everything else is the trace, record for record, in order.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import replayblob as rb  # noqa: E402

PHASE = {"modeset": 0, "pins": 1, "mac": 2, "dp": 3}
assert tuple(sorted(PHASE, key=PHASE.get)) == rb.EPON_PHASES

# RTL8686_PBO_UL (top of the 32 MB) and RTL8686_PBO_DL_OFFSET.
PBO_US_BASE = (0xf020e8, 0x01eff000)
PBO_DS_BASE = (0xf0a0b8, 0x016ff000)

# Fields the mode set computes from what it reads, with the values a real
# stick ends with (see the docstring).
FLOW_CONTROL = {
    (0x02311c, 0x03ff0000): 0x02300000,
    (0x02311c, 0x000003ff): 0x00000224,
    (0x023120, 0x03ff0000): 0x02160000,
    (0x023120, 0x000003ff): 0x00000207,
}

# The pin the mode set drives, as a real stick's GPON mode set drives it.
PINS = (
    ("S", 0xb8003324, 0x00000a00),
    ("F", 0x00004c, 0xffffffff, 0x00000a00),
    ("S", 0xb8003328, 0x000035ed),
)

FRAME_LEN_1 = 0x011018
FRAME_LEN_2 = 0x023034
FRAME_SEL = (0x011008, 0x01100c, 0x011010, 0x011014)
PIN_SELECT_0 = 0x000048
GPIO_DIR = 0xb8003308
GPIO_DATA = 0xb800330c
CHIP_IRQ_ENABLE = 0x01d00c


def read_trace(path):
    """{phase: [record, ...]}, a record being ('F', off, mask, val),
    ('T', table, row, (words...)), ('S', addr, val) or ('D', usecs), with a
    run of rows expanded.
    """
    phases = {}
    cur = None
    with open(path) as f:
        for n, line in enumerate(f, 1):
            t = line.split("#", 1)[0].split()
            if not t:
                continue
            try:
                if t[0] == "P" and len(t) == 2:
                    cur = phases.setdefault(t[1], [])
                elif cur is None:
                    raise ValueError("a record before the first phase")
                elif t[0] == "F" and len(t) == 4:
                    off, mask, val = (int(x, 16) for x in t[1:])
                    if val & ~mask:
                        raise ValueError("value outside its mask")
                    cur.append(("F", off, mask, val))
                elif t[0] == "T" and len(t) >= 4:
                    run = 1
                    if t[-1].startswith("x"):
                        run = int(t[-1][1:])
                        t = t[:-1]
                    words = tuple(int(x, 16) for x in t[3:])
                    for i in range(run):
                        cur.append(("T", int(t[1]), int(t[2]) + i, words))
                elif t[0] == "S" and len(t) == 3:
                    cur.append(("S", int(t[1], 16), int(t[2], 16)))
                elif t[0] == "D" and len(t) == 2:
                    cur.append(("D", int(t[1])))
                else:
                    raise ValueError("not a record")
            except ValueError as e:
                raise ValueError("%s:%d: %s" % (path, n, e)) from None
    return phases


def modeset(trace):
    """The modeset phase with its exceptions applied (see the docstring)."""
    out = []
    recs = trace["modeset"]
    # The frame length swap: from the first write of profile 2 to the last
    # write of profile 1, which closes it.
    first = next(i for i, r in enumerate(recs) if r[0] == "F" and r[1] == FRAME_LEN_2)
    last = max(i for i, r in enumerate(recs) if r[0] == "F" and r[1] == FRAME_LEN_1)
    for r in recs[first:last + 1]:
        if not (r[0] == "F" and r[1] in (FRAME_LEN_1, FRAME_LEN_2) + FRAME_SEL):
            raise ValueError("the frame length swap holds an unexpected record %r" % (r,))
    fc = dict(FLOW_CONTROL)
    for i, r in enumerate(recs):
        if first <= i <= last:
            continue
        if r[0] == "S" or (r[0] == "F" and r[1] == PIN_SELECT_0):
            continue                        # the pin: the pins phase
        if r[0] == "F" and r[1:3] == (PBO_US_BASE[0], 0xffffffff):
            r = ("F", r[1], r[2], PBO_US_BASE[1])
        elif r[0] == "F" and r[1:3] == (PBO_DS_BASE[0], 0xffffffff):
            r = ("F", r[1], r[2], PBO_DS_BASE[1])
        elif r[0] == "F" and (r[1], r[2]) in fc:
            r = ("F", r[1], r[2], fc.pop((r[1], r[2])))
        out.append(r)
    if fc:
        raise ValueError("the mode set never wrote %s" % sorted(fc))
    if sum(1 for r in recs if r[0] == "S") != 2:
        raise ValueError("the mode set drives its pin with two SoC writes")
    return out


def mac(trace):
    """The macinit phase without the laser pin and the interrupt unmask."""
    out = []
    dropped = 0
    for r in trace["macinit"]:
        if r[0] == "S" and r[1] in (GPIO_DIR, GPIO_DATA):
            dropped += 1
            continue
        if r[0] == "F" and r[1] == PIN_SELECT_0:
            dropped += 1
            continue
        if r[0] == "F" and r[1] == CHIP_IRQ_ENABLE:
            dropped += 1
            continue
        out.append(r)
    if dropped != 4:
        raise ValueError("expected the laser pin (3 records) and the interrupt "
                         "unmask (1), dropped %d" % dropped)
    return out


def records(trace):
    out = []
    for phase, recs in (("modeset", modeset(trace)), ("pins", PINS),
                        ("mac", mac(trace)), ("dp", trace["dp"])):
        v = PHASE[phase]
        for r in recs:
            if r[0] == "F":
                out.append(rb.epon_field(r[1], r[2], r[3], v))
            elif r[0] == "T":
                out.append(rb.switch_table(r[1], r[2], r[3], verb=v))
            elif r[0] == "S":
                out.append(rb.switch_soc(r[1], r[2], verb=v))
            else:
                out.append(rb.epon_delay(r[1], v))
    return out


def main(argv):
    if len(argv) not in (2, 3):
        sys.exit(__doc__)
    try:
        recs = records(read_trace(argv[1]))
        for prev, rec in zip([None] + recs, recs):
            rb.check_record(rb.TABLE_EPON_INIT, rec, prev[3] if prev else 0)
    except (ValueError, KeyError, StopIteration) as e:
        sys.exit("mkeponinit.py: %s" % e)
    blob = rb.pack(rb.TABLE_EPON_INIT, recs)
    if len(argv) == 3:
        with open(argv[2], "wb") as f:
            f.write(blob)
    else:
        sys.stdout.write(rb.dump(blob))


if __name__ == "__main__":
    main(sys.argv)
