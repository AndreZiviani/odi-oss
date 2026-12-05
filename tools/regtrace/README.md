# Register trace

**Status: the tracer is not in the kernel this repository builds.** The
ring described below (`/proc/rtk_regtrace`, every register write recorded,
32768 entries) was a patch on the earlier kernel that still linked the
vendor switch SDK, and it was dropped with that SDK: `grep -r rtk_regtrace
kernel/extra` finds only comments. What remains is the captures' offline
tooling -- `decode.py`, `compare.py`, the replay-table
generators and `replayblob.py` -- which is how the register-replay tables
our drivers load (`/lib/firmware/odi/`, "Replay tables in the image" at the
end) were produced, and still how they are checked and regenerated. The
hooks on the stick, the rcS dumps and the omcid marks, are gone with it.
The rest of this file describes the tracer as it worked, since that is what
the captures record.

With `/etc/config/regtrace.on` on the stick, rcS dumped the ring at every
boot phase into `/tmp/regtrace.txt`:

    scp -O root@<stick>:/tmp/regtrace.txt boot.txt
    python3 tools/regtrace/decode.py <regmap.txt> boot.txt --summary
    python3 tools/regtrace/decode.py <regmap.txt> boot.txt > boot.decoded.txt

The register listing (1,530 registers and their fields) is what
`src/diag/tools/regmap-extract.py <librtk.so> rtl9602c -t <regmap.txt>`
writes: the table read out of the stock firmware binary, named from
`src/diag/tools/regnames.txt` or by address. It is generated, not kept in
this repository; the decoder takes its path.
`echo on rw > /proc/rtk_regtrace` adds reads to the ring, `echo off` stops it.

## Attributing writes to an OMCI command

`echo mark <hex32> > /proc/rtk_regtrace` pushes one kind-M ring entry
carrying a caller-defined tag; omcid wrote one before and one after every
driver command it issued (then a
`getsockopt()`, now the `ODI_OMCI_OP_CMD` netlink call),
tagging bit 31 with the phase (0 before, 1 after) and bits 0..30 with the
OMCI driver command number, whenever `/var/config/regtrace-mark` exists
on the stick. `decode.py` groups the writes between a before/after pair
into that command's block and keeps an explicit unattributed bucket for
writes outside any pair (autonomous alarm/AVC events, netdevice notifier
activity).

`--summary` prints the trace's own header line first (`total=`, `dropped=`,
`armonly=`, `skipped=`, `tables=`, `runs=`, straight from `/proc/rtk_regtrace`'s first line), then the usual
per-phase and per-command breakdowns, then a "blocks in order" section: one
line per command bracket, in the order it appeared in the trace, including a
bracket with zero writes inside it (`cmd 13: 0 writes`) -- a polling command
that only reads would otherwise never show up, because the per-command
breakdown above only creates an entry for a command once a write lands in
it. `--collapse` merges a run of consecutive brackets that share both the
command number and the exact write sequence (same registers, in the same
order, values ignored) into one line with a repeat count
(`cmd 13: 1 writes (repeated 2x)`) -- the shape a polling loop takes.

The first mark written by a process also clears the ring once, before the
mark itself: the OLT re-provisions every ME right after O5 on every boot,
and by then odi_init has already filled some 12k of the 16k ring with boot
writes already captured separately (phase 0), so the first command capture
starts from a clean ring instead of competing with them for space.

The same clear also turns on `armonly` (`echo armonly 1 > /proc/rtk_regtrace`),
because clearing the ring is not enough on its own: a background register
writer with no command bracket around it -- the indirect-table handshake on
0x1d00c is the one observed in practice -- runs at around 1600 writes/second
and refills the whole ring in seconds, before OMCI provisioning even starts,
so an unarmed capture attributes nothing. With `armonly` on, a write (and a
read too, if `on rw` is also set) is recorded only while armed, and only the
M entries themselves -- always recorded, never gated by `armonly` -- control
arming: a mark with the phase bit clear (before a command) arms, one with it
set (after) disarms. `echo armonly 0` turns it back off.

`armonly` is not always enough by itself: a single long command can be noisy
enough on its own to wrap the whole ring before its own after-mark lands.
On ISP1, cmd 51 (MIB reset) alone pushed over 16k writes with `armonly`
already on, more than 16k of them at 0x012000-0x01202c -- what the v3
comment here called "CPU-port NIC interrupt registers" (0x12000/0x12008)
turned out, once the register map identified them, to be
`RTL9602C_TBL_ACCESS_CTRL`/`_STS`/`_WR_DATA`/`_RD_DATA`, the switch's own
indirect table-access handshake under sustained polling, not a NIC IRQ. That
volume of polling wrapped a (then) 16384-entry ring within that single
command and evicted its own before-mark before the after-mark was ever
written; the surviving trace held only the after-mark of cmd 51, followed by
dozens of zero-write cmd 13 polls, and no before-mark of cmd 51 anywhere
(`isp1-260922-boot2.txt`). `echo skip <lo_hex> <hi_hex> > /proc/rtk_regtrace`
adds an inclusive address range (up to 4) that is dropped before it ever
reaches the ring, regardless of `on`/`rw`/`armonly` -- an M entry is never
skipped, only W/R. `echo skip clear` empties the list.
`regtrace_clear_once()` in apply.c seeds two ranges right after
`armonly 1`: the `TBL_ACCESS_*` range above, and the switch's own
`CHIP_IRQ_ENABLE` pair on 0x1d00c/0x1d010 seen the same way in the v1 boot tail.
The header line printed by `cat /proc/rtk_regtrace` carries `armonly=`, the
current `armed=` state, and `skipped=` (entries dropped by the skip list,
separate from `dropped=`, which counts entries evicted by ring
wraparound).

## Table trace (kind T/t/D/R)

Skipping 0x012000-0x01202c to silence the polling above has a cost:
that range is also the *only* path every switch-core table commit takes --
classify (CF) rule/action, ACL data/mask/action, VLAN, and L2 unicast/
multicast LUT all funnel through one table read/write layer, which
dispatches into that same `TBL_ACCESS_*` handshake.
Skipping the register range for noise also silences the one place a table
commit's actual payload (the CF rule pattern, the VLAN entry, the ACL
action) would show up. A second, independent hook one level
above the register pair closes that gap: a table write is recorded before it descends
into the handshake (using the caller's own payload, so there is nothing to
wait for), and a table read is recorded after -- its result is
meaningless before the call fills it in, and is only recorded when the call
returns success.

Each table op pushes one kind-`T` (write) or kind-`t` (read) entry with
`addr = table<<16 | index` (table id, row index), immediately followed by
one kind-`D` entry per data word with `addr = word-index<<24 | table` and
`val` = the word. Same `on`/`armonly` gate as a plain W/R; a read (`t` and
its `D`'s) is additionally gated on `rw`, exactly like a plain register
read -- the default `rw=0` capture is writes only. **No skip check either
way** -- these `addr` values are packed table/index tags, not MMIO
addresses, so running them past the MMIO skip ranges would be meaningless.
The header line's `tables=N` counts T/t ops (not D words).

**Run-length coding.** `isp1-260922-boot4.txt` showed a single cmd 51
bracket alone push over 24k T/t/D entries and wrap even the 32768-entry ring
by itself -- one bridge connection rewrites whole tables row by row (a
table-clearing loop, most likely every CF rule row). `regtrace_table_row()`
keeps the last pushed row (kind, table, index, data words)
in a small static buffer; a new row of the same kind and table, at index+1,
with byte-identical data words, is not pushed at all -- only a run counter
advances. The run closes with one kind-`R` entry, `addr = table<<16 |
first_index`, `val` = the run length, when a non-matching row arrives, or
when the ring is read out (every open of `/proc/rtk_regtrace` -- a `cat` or
a control write alike -- flushes any run in progress, so a live read never
finds a dangling one). `clear` resets the run state directly, without
closing it first: whatever it would push is wiped by the same clear a
moment later anyway. A table-clearing loop of 512 identical rows this way
costs one T/D group plus one R entry instead of 512. The header line's
`runs=N` counts R entries pushed.

**Kind `R` is dual-purpose** and this is a known, accepted ambiguity: it is
both a table run's closing entry (this section) and, unrelated, a plain
register read, the original kind the tracer supported first. The two
cannot be told apart by the kind byte alone. In practice
they rarely coexist: a run's `R` only exists at all when writes with
run-length-eligible rows occurred, while a plain register-read `R` only
exists in an `on rw` capture, and `on rw` is documented above as a
throwaway diagnostic capture, not the default. `decode.py` and `compare.py`
disambiguate the only way they safely can -- an `R` immediately following an
in-progress `T`/`t` (i.e. its `D`'s already seen) is a run close; any other
`R` decodes as an ordinary register read.

`decode.py` folds a T/t entry, its D's, and a trailing R if present into
one line:

    table <name or id> idx <N>: <word0> <word1> ...                     (no run)
    table <name or id> idx <A>..<B> (run <N>): <word0> <word1> ...       (run of N rows)

e.g. `table CLS_RULE_A idx 3: 0xdeadbeef 0xcafef00d`, or
`table CLS_RULE_A idx 3..7 (run 5): 0xdeadbeef 0xcafef00d`. Table names
are ours, by table id (`tools/regtrace/decode.py`'s `TABLE_NAMES`, the
same list as `odi_switch_hw.h`'s `enum odi_sw_table`); an id past the end of
that list prints as `TABLE_<id>` instead of crashing. `--summary` counts
table ops and runs per command, both in the per-command breakdown (`N table
ops, M runs`, plus a `table <name>` line per distinct table touched) and in
the "blocks in order" section (`cmd 51: 0 writes, 1 table ops, 1 runs`).
`compare.py` treats T/t/D/R as part of the bracket sequence exactly like W,
comparing a run in its run form (never expanded into per-row entries), so a
changed table row -- or a run that closed at a different length -- fails a
comparison the same way a changed register value would.

Capture recipe (one ME per capture window, so its markers and writes do not
mix with the next ME's):

    # on the stick: /etc/config/regtrace.on and /etc/config/regtrace-mark
    # both present, omcid running in apply mode (-a)
    echo clear > /proc/rtk_regtrace
    # issue ONE ME create/set from the OLT side, or via the test harness
    scp -O root@<stick>:/tmp/regtrace.txt <me-name>.txt
    python3 tools/regtrace/decode.py <regmap.txt> <me-name>.txt --summary

Repeat clear/apply/pull per ME. The recommended order matches the handler
dispatch apply.c already expects: OntData/Ontg/Ont2g/SWImage first (no
hardware writes -- a negative control that no marker ever brackets an empty
write set), then GemPortNetworkCtp/TCont, then the MacBridgeServiceProfile
family, then VlanTaggingFilterData/dscp remap, then multicast/flood config.
`echo on rw` is not required for attribution itself (writes alone carry the
signal); use it once, on a throwaway capture, to check for a
read-modify-write pattern inside a single command that a writes-only trace
would under-report.

## What the table writes of the captures showed

Two facts about the table engine came out of turning captured table fills
back into writes, and both hold for `odi_switch_table_write()`:

- the recorded `TABLE_CMD` write never carries the busy bit, and the read
  after it is one-shot, not a poll loop;
- `TABLE_WRITE_WORD` keeps its value across `TABLE_CMD` writes: a common
  stock pattern (the `vlan` clear) writes the data words once, then issues
  many command-only writes with just the index changing.

## Replay tables in the image

Three captured write sequences (and a fourth, recorded another way: "The
EPON table" below) are replayed by the kernel drivers themselves: the per-verb `odi_init` writes (`mksdkinit.py`), the
module-load writes (`mkmodload.py`) and the GPON boot init
(`mkgponinit.py`). They are not compiled into the kernel: the driver
loads each as a firmware blob (`/lib/firmware/odi/sdkinit.bin`,
`modload.bin`, `gpon_init.bin`) with `request_firmware()` when the trigger
fires, validates it whole (header, size, CRC-32, every record) and releases
it once applied.

The source of each blob is its text in `tables/` (`sdkinit.txt`,
`modload.txt`, `gpon_init.txt`): one line per record, in the format
`replayblob.py dump` prints, with comments. A register record that
`src/diag/tools/regnames.txt` names carries that name as a trailing
comment, and anything a reader works out about a value can go next to it.
`replayblob.py build-tables` writes the three blobs into
`out/firmware/odi/`; `image/build.sh` builds them the same way into the
rootfs, and the host tests and the SBOM read that output. No blob is
committed. `test/replay_tables_test.sh` builds each table, dumps the blob
and builds the dump back byte for byte, and checks that the committed
text is exactly what `dump` prints for it, comments aside.

A change to a table is a change to its text. `build` refuses a record the
kernel loader would refuse and checks the `records=` and `crc32=` of the
header line against the records, and says what they should be, so a change
to the records also changes the header in the diff:

    $EDITOR tools/regtrace/tables/sdkinit.txt
    python3 tools/regtrace/replayblob.py build-tables

A new capture goes through the generators and the transforms below, and
the result becomes the text:

    python3 tools/regtrace/mksdkinit.py boot.txt sdkinit.full.bin
    python3 tools/regtrace/replayblob.py compact sdkinit.full.bin sdkinit.bin
    python3 tools/regtrace/replayblob.py dump --names src/diag/tools/regnames.txt sdkinit.bin > tools/regtrace/tables/sdkinit.txt

That replaces the comments of the old text, so carry over the ones that
still hold.

The generators write every captured row. `replayblob.py compact` then
replaces each uniform table sweep of the sdkinit and module-load tables
by one call record, which the driver writes out in code
(`docs/SWITCH.md`, "Register replays"); `replayblob.py expand` writes the
rows back. The tables of sdkinit and module load are compacted, and
`test/replayblob_fill_test.sh` pins their expansion to the generator
output, so a regenerated table updates the hash there. For `modload.bin`
the order is generate, `filter` with `PRODUCTION_MODLOAD_MASK`, then
`compact` (the two commute, the test checks that too).

`mkmodload.py` takes the register listing as a second argument
(`mkmodload.py <capture.txt> <regmap.txt> [out.bin]`); that listing is
generated from the stock firmware and not kept here, and neither are the
raw captures. That is why the text in `tables/` is the source, not the
generators: building the blobs needs nothing but this tree.

### The EPON table

A fourth table, `tables/epon_init.txt` (`/lib/firmware/odi/epon_init.bin`),
is not a capture: no stick of this project is on an EPON line. It is made
by `mkeponinit.py` from `test/fixtures/epon-stock-emu.txt`, the writes the
switch code of the stock kernel makes for an EPON bring-up, recorded under
an emulator (`docs/EPON.md`, "Where the bring-up comes from", has how far
that record can be trusted; the header of `mkeponinit.py` has the few
records it replaces or leaves out, and why). Its source is in the tree, so
unlike the other three it can be regenerated here:

    python3 tools/regtrace/mkeponinit.py test/fixtures/epon-stock-emu.txt epon.full.bin
    python3 tools/regtrace/replayblob.py compact epon.full.bin epon.bin
    python3 tools/regtrace/replayblob.py dump --names src/diag/tools/regnames.txt epon.bin > tools/regtrace/tables/epon_init.txt

`test/mkeponinit_test.sh` holds the committed text to exactly that.

The emulated code writes register fields, not whole registers, so this
table has two record kinds the others may not hold: `FIELD` (an offset, a
mask and a value: the bits of the mask take the value, the rest of the
register stays) and `DELAY` (a wait in microseconds, a second at most). Its
records carry a phase (`modeset`, `pins`, `mac`, `dp`) where an sdkinit
record carries its verb, and the kernel replays one phase at a time
(`odi_epon_init.c`). It also has a fill of its own, `vlan_rows` (one word
into a run of VLAN rows).

## The other files

- `compare.py <dump-a> <dump-b>` -- two raw dumps compared by command
  bracket, or as final values per address (`--stream`).
- `gpon_replay_compare.py <expected> <actual>` -- two write streams
  compared position by position, in order; used by the GPON replay host
  test.
