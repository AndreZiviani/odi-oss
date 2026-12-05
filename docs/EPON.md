# EPON

The stick is a GPON ONU by default. This image can also run it as an EPON
ONU (IEEE 802.3ah 1G EPON), which the stock firmware does when its
`PON_MODE` is 2.

**Read this first.** The EPON support has come up on one line with two
sticks, and on no other yet. That is a KT line, whose OLT speaks TK and KT
OAM: the stick registers, the OLT provisions it and traffic passes. The
fibre of that line has little light to spare, and two sticks that show
the same transmit power are a decibel apart on a meter: one held the link
as it was made, and lost it with a decibel more of loss in the path; the
other holds it only with its laser driver set to send more, which this
image does not do ("A line with little light to spare" below). What a
line with light to spare does, and an OLT that speaks CTC, the OAM the
stock firmware is made for, nobody has seen.

It was written from the behaviour of the stock firmware and of the ONT of
that line, each analysed as a black box, and it is held against that
analysis by host tests (below). The register sequences that bring the
EPON MAC up come from running the stock kernel's switch code in an
emulator ("Where the bring-up comes from"). Expect to debug on any other
line. A report from a real line, working or not, is the most useful thing
you can send: `diag-bundle.sh`, `oamd -s` and `/proc/odi_epon/status` say
most of what is needed.

GPON is untouched: with the default settings no EPON code runs, and a GPON
boot executes the same commands and writes the same registers as before.

## Turning it on

Two settings, both, then a reboot:

    flash set PON_MODE 2
    flash set EPON_MAC_ADDR 02aabbccddee
    reboot

- `PON_MODE` is the stock key (1 GPON, 2 EPON), in the hardware settings.
- `EPON_MAC_ADDR` is an odi-only key (`/etc/config/odi.conf`): **the MAC
  address the link registers with**. Twelve hex digits, run together or
  with `:` or `-` between the bytes; not a group address and not all
  zeros. `flash set` refuses anything else.

Which address: the one the operator expects. An OLT that authorises ONUs
by MAC takes the address of the ONT it installed and no other, so that is
the one to type in (as a rule it is on the label of the ONT); an OLT that takes any
address can be given the stick's own, `flash get ELAN_MAC_ADDR`.

**Why not `ELAN_MAC_ADDR` itself**, which is what the stock firmware
registers with: because that key does not stand alone. The stock firmware
holds `ELAN_MAC_ADDR` against `MAC_KEY` before it lets the ONU register, on
GPON and on EPON, and a stick whose `ELAN_MAC_ADDR` was changed for a
line, without the `MAC_KEY` that belongs to the new address, is one the
stock firmware no longer brings up. This image reads no `MAC_KEY`, so
nothing here would have warned of it, until the day the stock slot is
booted again. With a key of its own for the EPON link, the two stock keys
stay as the stick was made, and the way back stays open. (The stick's
own interfaces go on using `ELAN_MAC_ADDR`, as on a GPON boot.)

`PON_MODE 2` alone boots as GPON, and the boot log says so once
(`PON_MODE is 2 (EPON) in the store but EPON_MAC_ADDR is not set, booting as
GPON`; `... is not a usable MAC address ...` for a value edited into the
file by hand that is none). That a 2 by itself is not enough has a second
reason: it is not always a decision. The stock firmware rewrites
`PON_MODE` to 2 by itself when it sees light and cannot sync
(`docs/kb/rtl9601-pondetect-pon-mode-rewrite.md`). A stick that went
through that has run GPON on this image ever since, with a 2 in its store,
and must keep doing so.

Back to GPON: `flash set EPON_MAC_ADDR ""` (or `flash set PON_MODE 1`) and
reboot. `/etc/scripts/pon-mode.sh` prints which of the two this boot is.

**If the stick cannot be reached after turning it on**, the safe mode is
the way back ([`SETTINGS.md`](SETTINGS.md), "Recovery: the safe mode"). A
safe-mode boot is always a GPON boot, whatever the two keys say: it exists
to be reached, and the GPON path is the one every stick has run. The
keys stay as they are, so clear `EPON_MAC_ADDR` from there before the next
normal boot. Try EPON first on a stick you can power-cycle.

`oamd` refuses to start without that address, and nothing registers
without `oamd`. The laser rules are the GPON ones: it
is lit only for the laser driver this image was validated with
(`ODI_LASER_UNVERIFIED=1` forces it), never in a safe-mode boot, and the
kernel refuses to activate the EPON port with the laser off.

## What runs

| | GPON boot | EPON boot |
|---|---|---|
| PON steps (`rcS.pon`) | `gpon`, `rxsd`, `gpondrv`, `gpondev`, switch init, `gponsn`, `gponpw`, `gponact` | `epon`, `eponsw`, `eponact`, and before it `epondg` and `epondata` where their keys ask for them |
| the OLT's management channel | OMCI, `omcid` | OAM, `oamd` |
| `igmpd` | if `IGMP_SNOOPING=1` | never: multicast is flooded |
| watchdog client | `omcid` | none |

The EPON MAC of the chip does MPCP by itself: discovery, the registration
handshake, grants and reports. Software does three things.

**The kernel** (`odi_epon.c`, `odi_epon_hw.c`, `odi_epon_init.c`):

- `epon`: the PON MAC mode set to EPON and the EPON MAC init, replayed from
  `/lib/firmware/odi/epon_init.bin`.
- `eponsw`: the switch settings that do not depend on the PON (ACL tables
  cleaned, L3 off, the host port's pause, negotiation and force settings,
  port isolation, the L2 table cleaned and the stick's own MACs pinned),
  then the data path of an EPON ONU from the same table: a transparent
  bridge between the host port and the PON port, eight upstream queues by
  priority on logical link 0.
- `eponact`: the EPON interrupt source unmasked and the line watched. When
  the signal goes, every LLID table entry is dropped before anyone is told;
  when the MAC says a registration completed, the upstream data flows of
  that link are turned on (with `EPON_DATA_HOLD=1`, only when the OLT
  enables traffic). A work item looks at the line and the LLID table
  once a second as well, so an interrupt that never arrives is made up for.
- The same work item resets the clock recovery of the receiver when the
  receiver sees light and has not been in sync for 2 s, and every 2 s for
  as long as that lasts. A receiver that locked on nothing while the fibre
  was dark, or while the mode was being set, does not let go by itself. The
  stock firmware does the same from the daemon that also rewrites
  `PON_MODE` (above); this image takes the reset and not the rewrite: it
  resets for ever on a fibre that carries something else, and never changes
  the PON type. `dmesg` has a line for the first reset and then for every
  doubling of their number, `cdr_resets` in `/proc/odi_epon/status` counts
  them all.
- OAM frames from the PON port go to `oamd` over the netlink socket omcid
  uses for OMCI, and its answers go out on the OAM flow of their link.
  A REGISTER frame with the Deregister flag drops the registration, one
  with the Nack flag is passed on.

**`oamd`** (`src/epon`):

- asks the MAC to register while there is light and the OLT has not been
  heard: one second after the light is seen, then every three seconds, and
  not for a minute after the OLT refused the ONU (`EPON_SILENT_MODE`, a
  stock key, 0 keeps asking);
- answers OAM discovery (passive mode, loopback and variable retrieval
  announced, 1518-byte OAMPDUs) and every Information OAMPDU of the OLT,
  and starts over when the OLT falls silent for five seconds;
- answers the organisation extensions below, and sends the two events the
  ONT of a KT line sends without being asked.

What an OLT manages an ONU through, beyond what 802.3 says, are
organisation extensions: OAMPDUs that start with the OUI of who defined
them. Each one this image answers is a file of its own in `src/epon/oui/`:

| OUI | whose | file |
|---|---|---|
| 11:11:11 (the stock `OUI` key changes it) | CTC | `ctc.c` |
| 00:0D:B6 | TK | `tk.c` |
| AA:AA:AA | KT | `kt.c` |
| 00:0C:D5 | PMC (the OUI is registered to Passave, whose EPON chips became PMC-Sierra's) | `pmc.c` |
| 00:D0:CB | Dasan | `dasan.c` |
| 00:0F:E9 | GCOM, as the stock firmware has it (the OUI is registered to GW Technologies) | `gcom.c` |
| 00:A1:02 | Cortina, as the stock firmware has it (the OUI is in no public registry) | `cortina.c` |

`util.c` there is what they share: the record of what an OLT set and the
line that tells it, the request without an answer, the counters of a port.

One thing differs on the switch from a GPON boot besides the data path:
port isolation ([`SWITCH.md`](SWITCH.md), "PON port isolation") is applied
to the CPU port only. The PON port's mask keeps the CPU, because the MPCP
and OAM frames are trapped to the CPU and whether isolation filters a trap
is not measured; the NIC still drops every frame from the PON port that is not an
OAM frame or a REGISTER or GATE the driver reads, so nothing from the fibre
reaches the IP stack.

## What the OLT can do

CTC versions 0x01, 0x13, 0x20, 0x21 and 0x30 are negotiated, under OUI
11:11:11 (the stock `OUI` key changes the OUI the extension answers to).
The table below is that extension, the one the stock firmware answers.
**No OLT that speaks CTC has been met**: it is held against the stock
firmware by tests and by nothing else. An OLT that speaks TK or KT OAM
instead is the section after it, and the one this image has run against;
the smaller extensions the stock firmware and the ONT of a KT line also
answer come after that.

| the OLT asks | this image |
|---|---|
| who the ONU is: ONU SN (vendor `PON_VENDOR_ID`, model `EPON_ONU_MODEL`, the MAC, `HW_HWVER`, the image version, `EPON_EXTONU_MODEL`), firmware version, chipset id, capabilities 1, 2 and 3 | answered: one gigabit port, no POTS, eight queues each way, a single LLID, no battery |
| transceiver diagnostics | the five values of the module, read live |
| LOID authentication | `LOID` and `LOID_PASSWD` (stock keys; with both empty, `user` and `password`, as the stock firmware answers) |
| FEC on or off | applied to the MAC (upstream, as the stock firmware does on this chip) |
| churning: a new key | three random bytes from the kernel's generator, given to the MAC and sent to the OLT |
| laser off for a time, or until told | applied (the TX-disable line); the kernel lights it again when the time is over |
| OAM remote loopback | applied |
| link state of the host port | answered live |
| VLAN mode of the port (tag, translation, trunk, aggregation) | **acknowledged and kept, not programmed**: the port stays transparent and reads back as transparent |
| upstream policing, downstream rate limit, classification and marking rules, service SLA (queue weights), multicast VLANs and control, pause, MAC aging time, loop detection, holdover, alarm admin state and thresholds, DBA thresholds, power saving configuration | **acknowledged and kept, read back as set, not programmed** |
| the host port admin state or its auto-negotiation off | **acknowledged and not done**: the host port is the only way into the stick |
| a management address on the fibre side, SNMP, performance monitoring, sleep mode | refused (no resource), and the capabilities say so where there is a field for it |
| reset the ONU | refused unless `EPON_ACCEPT_REBOOT` says otherwise (below) |
| software download, activate, commit | received, its length checked, discarded; activate and commit acknowledged with nothing done. `OLT_SW_DOWNLOAD=reject` refuses it from the first request |
| a variable this image does not know | a set is acknowledged, a get is passed over, as the stock firmware does |

**The VLAN mode is the one that matters for service.** A stock stick with
its factory settings also turns every VLAN mode the OLT asks for into the
transparent one (its `OMCI_CUSTOM_RDP` is 4), so an OLT profile that works
with a stock stick meets the same port here. But if the OLT expects the ONU
to add a tag, the host has to send that tag itself. `oamd -s` shows what the
OLT asked for (`olt_vlan_mode`, `olt_vlan_default_vid`): tag the host's
frames with that VID.

The settings of this table that are kept and not programmed are told like
the ones of the other extensions (below): a line in the log when one is
new or changes, and an `olt_set` line in `oamd -s` for as long as the OLT
asks for it, gone when the OLT takes it back.

    oamd: OLT set, not applied: CTC VLAN mode of the port (the port stays transparent): value 01 81 00 00 64
    oamd: OLT set, not applied: CTC upstream rate limit of the port (not enforced): value 01 00 03 e8 00 00 10 00 00 10

The lines are for the VLAN mode, the upstream and the downstream rate
limit, the classification rules, the service SLA, and the host port asked
off.

### An OLT that speaks TK or KT OAM

Not every EPON OLT manages its ONUs with CTC OAM. Two more organisations
are answered:

| organisation | OUI |
|---|---|
| TK, the extended OAM of the Teknovus EPON chips | 00:0D:B6 |
| KT, Korea Telecom's own on top of it | AA:AA:AA |

The stock firmware of this stick answers neither: it holds a table of
requests and answers for each (60 for TK, 2 for KT) in a part of its OAM
daemon that it never runs. This image answers both, the way the ONT of a
KT line does (`src/epon/oui/tk.c` and `src/epon/oui/kt.c`).

**A get or a set is answered a descriptor at a time.**
Such a request is a list: an object (a port, the ONU), then attributes or
actions, a set with a value behind each. The list is walked the way the ONT
of a KT line walks it, attribute by attribute, so it does not matter which
attributes an OLT asks for together, in which order, or which values it
sets. That way of walking, the attributes that ONT has and the width of
each value were taken from the firmware of such an ONT, analysed as a black
box as the stock firmware of this stick was; the values are the ones that
ONT answered on its line where a trace shows them, and zero of the right
width where it does not.

- Every attribute, action and leaf that ONT has is answered in the shape
  it answers, the ones no trace shows among them. An attribute it does not have is answered `80` and the walk goes on, as
  it does there; a set of a width it does not take is answered `00`, a KT
  value it refuses `86`.
- **A set is answered and nothing is programmed**, as with CTC: the data
  path stays the transparent bridge of the boot, the clock, the laser and
  the host port are left alone, and an ONU the OLT resets does not reboot.
  What the set asked for is kept the way that ONT keeps it, so that the
  gets that follow read what they would read there (the limit it clamps,
  the VLANs of a port and the policy they make it report, the first shaper
  of a list, the multicast settings, and so on). A link that registers
  anew starts over.
- **What the OLT set is told**, in words: a line in the log the first time
  and whenever a value changes, and all of it, each with its last value,
  in the status:

      grep 'OLT set' /var/log/services.log
      oamd -s | grep '^olt_set'

      oamd: OLT set, not applied: TK 07/00b8 whole ONU downstream rate limit: kbit/s 1000000 burst 16384 traffic type 0x1f queues 0x00 shapers 1
      oamd: OLT set, not applied: KT a7/0002 address learning limit: addresses 8
      oamd: OLT set, not applied: KT a7/001c time: 2026-12-04 18:58:09

  An order (reset the ONU, clear the statistics, laser off, the time, the
  optical power alarm of the OLT) has its line every time it comes. A set
  of something that ONT has no setting behind is told with its bytes.
  `olt_sets_noted` counts the lines.
- **The counters of a port are the switch's own**, read and never written:
  port 0 of a request is the PON port, port 1 the host port, mapped the
  way that ONT maps its counters (frames sent are unicast, multicast and
  broadcast together, and so on); so is KT leaf 1d. The link of the first
  user port is the link of the host port. Clearing the counters is an
  order like the others: told, not done.
- That ONT has four UNI ports and this stick one. The OLT of the line
  provisions four, and four are answered; the three this stick does not
  have count nothing and have no link.
- The KT get of the transceiver values (leaf 1b) is answered with this
  stick's own.
- Where that ONT stops in the middle of a list, or answers bytes that are
  an accident of its own (a set without a value makes it read past the
  frame), the same is sent, because that is what the OLT of the line gets
  from the ONT it knows.

**The other requests of TK** are two. The information message (opcode 00)
is answered with what this ONU is: a firmware number, an OUI and product
numbers, a name, the MAC address of the link, the numbers of links, ports
and queues. And the multicast request (opcode 05 or 06) is answered with
four of its own bytes. Anything else gets no answer, as with that ONT.

**The stock firmware's tables are not in the image.** Its 60 and 2
entries, and 10 and 14 more from the trace of the KT line, are what the
code is held against: `test/epon_tk_test.c` and `test/epon_kt_test.c` ask
every request of them (`test/epon_pairs.c`) and take only the table's
answer, a zero byte at the end apart.

How this stands against the trace: its 80 requests, asked in their order,
get 53 answers that are the ONT's byte for byte and 25 that are the ONT's
as far as the trace goes (it keeps the first 48 bytes of a frame). Two
differ: the transceiver values, which are this stick's, and one set whose
last attribute the trace cut off the request.

**Two sticks have run it on one line**, a KT line, where the OLT
provisioned each to the end and no request was left without an answer
(`oam_unanswered 0` in `oamd -s`). Two builds of the firmware of that ONT
were analysed, the second function by function against the first, and the
trace is of a build between them: where the two differ the later one
agrees with the trace, and this image follows it. It reads back the
idle-reboot window an OLT sets (the two sets of it carry the upstream and
the downstream threshold, then the times, each number high byte first, one
of them with a mode; a window that does not end after it starts is
refused) and answers a KT leaf with its uptime, here the stick's own.
Nothing reboots the stick (what the window does lead to is two paragraphs
down). Another OLT may still ask for something that neither build nor the
trace shows.

One frame that ONT sends without being asked is sent here too: a KT status
event (opcode 0f) when OAM discovery completes, once a discovery, and only
to an OLT that announced the TK OUI in its own discovery TLV, so that no
other OLT sees a frame of an organisation it never named
(`kt_status_events` in `oamd -s`). Its alarm events are not sent.

A later build of that ONT sends a second one, for the idle-reboot window
an OLT sets (KT a7/002a or a7/002b: a start and an end by the clock the
OLT set with a7/001c, and two rate thresholds). From the start of the
window that ONT looks at the traffic of its user ports every five minutes:
quiet for a quarter of an hour and it tells the OLT so and reboots, busy
until a round comes within a minute of the end and it tells the OLT that
the window is over without a reboot (opcode 0f, type 0b, then 1 or 0).
**This image measures nothing and never reboots for it**: every round
counts as a busy one, and a window ends in the event that says 0, once a
day, at the minute that ONT would send it (`kt_window_events` in
`oamd -s`, and a line in the log). It needs both the window and the time
from the OLT on this link; a window set after its start waits for the next
day, and a link that registers anew has neither until the OLT sets them
again. Whether any OLT waits for that event is not known: it is sent
because that ONT sends it.

One thing that ONT does and this image does not do by itself: it
announces other OAM capabilities in discovery than the stock firmware,
whose byte this image sends. `EPON_OAM_CONFIG` changes the byte ("What
this ONU says it is"). Whether the OLT cares is not known.

Every request that got no answer is counted, kept and logged, because on a
line that does not come up those requests are what is missing:

    oamd -s | grep -e tk_ -e kt_ -e unknown
    grep 'not answered\|has no answers' /var/log/services.log

`tk_gets`, `tk_sets`, `kt_gets` and `kt_sets` count the requests answered a
descriptor at a time, `olt_sets_noted` the sets among them that were told in
the log (the `olt_set` lines are what they asked for), `tk_attributes_unknown` the attributes in them that
were answered `80`; `tk_other_answers` the information messages and
multicast requests answered. `tk_unanswered` and `kt_unanswered` count the
requests that got no answer, and `tk_last_unanswered` and
`kt_last_unanswered` are the first 48 bytes of the last of them, after the
OUI; `unknown_organisation_oui` is the last
OUI no extension here answers at all. For the whole exchange, both ways:

    touch /etc/config/oamd.trace
    /etc/init.d/services start oamd

logs every OAMPDU with its flags (`rx code fe flags 0050: ...`,
`tx code fe flags 0050: ...`, the first 64 bytes after the code), except
that a plain Information OAMPDU, the keep-alive of the link, is logged only
when it differs from the last one that went the same way: the handshake of
discovery is there, the keep-alive behind it is not. At most 400 lines a
minute (40 without the file, for the lines about unanswered requests).
Remove the file and start `oamd` again to turn it off. That log,
from a registration to the point where the OLT gives up, is what the
answer to a new request is written from.

### The two small extensions

The stock firmware answers two more organisation OUIs, and so does this
image, with the same bytes (`src/epon/oui/gcom.c`,
`src/epon/oui/cortina.c`):

| OUI | what it answers |
|---|---|
| 00:0F:E9 (GCOM) | every OAMPDU of this OUI, whatever it says, with one 24-byte answer made mostly of the request's own bytes |
| 00:A1:02 (Cortina) | a get and a set, in the same descriptor grammar as CTC, of two variables of the Ethernet port: storm control (C7/0013) and the MAC table (C7/0103, get only) |


Storm control is acknowledged, kept and read back as set, and **not
programmed**: the port it is about is the host port, the only way into the
stick, and a filter on its broadcast is not something an OLT gets to set
here. What was asked is in the log and in `oamd -s` like every other
setting of an OLT that is not applied (`OLT set, not applied: Cortina
c7/0013 storm control of the port: classes 0x07 rate 0x0003e8`, the
`olt_set` lines); `gcom_answered`, `cortina_get`, `cortina_set` and
`cortina_answered` count the requests of the two. The MAC table
reads empty, as it does under the stock firmware on this chip, which walks
the table on another chip only. A variable of this OUI that is neither of
the two is passed over without an answer (no "set OK", unlike CTC).

### The two other extensions of the ONT of a KT line

The ONT of a KT line answers two more organisation OUIs besides TK and KT,
for OLTs of another make than the one of the line this image was run on.
Both are answered here as that ONT answers them
(`src/epon/oui/pmc.c`, `src/epon/oui/dasan.c`), from
the same analysis of its firmware. **No line was there to try them on.**

| OUI | what it is | what this image does |
|---|---|---|
| 00:0C:D5 (PMC) | a fixed exchange by which such an OLT finds out what ONU it has (five answers to its capability request, taken in turn, and three others), then eighteen opcodes: gets and sets of the user port, of classification rules, of address learning, a loopback, a reset. An answer is the request again with a mark in it and what a get reads behind the opcode | every one answered; a set is told and not applied, a reset does not reboot, the loopback is announced as that ONT announces it and not done |
| 00:D0:CB (Dasan) | five gets (the version in words, the firmware of two slots, the settings of the ports, the counters of the ports in three frames, an echo), thirteen sets that ONT takes without an answer, and a firmware image sent in blocks | the gets answered, the first user port with the link and the counters of the host port; the sets told and not applied; the image counted block by block and **dropped: never kept, checked or written**. At its end the OLT is told what that ONT tells it after a good one, so it does not send it for ever; with `OLT_SW_DOWNLOAD=reject` it is refused at the start instead |

What an OLT sets through them is in the log and in `oamd -s` with the TK
and KT settings (`OLT set, not applied: PMC opcode 020a address
learning limit: addresses 8`, the `olt_set` lines). `pmc_answered`,
`dasan_answered`, `dasan_sets` and `dasan_images_dropped` count them;
`pmc_dropped` counts the requests of the first that are met with silence
as that ONT meets them (a restart order, a frame that is not a request by
its marks), and `dasan_image_blocks` the blocks of the images that were
dropped. An OLT that is told a download went well will expect the new
version afterwards and not find it: this image is upgraded its own way
(`docs/FLASHING.md`), never by an OLT.

### What this ONU says it is

An OLT learns what an ONU is in three places, and which of them it reads
depends on its OAM:

| where | what goes there | from |
|---|---|---|
| the Local Information TLV of OAM discovery: an OUI, four bytes of vendor specific information, and the byte of what this end can do | the first three and the last four bytes of the link's MAC address, and `14` (loopback, variable retrieval), as the stock firmware fills them | `EPON_OAM_OUI`, `EPON_OAM_VENDOR_INFO`, `EPON_OAM_CONFIG` |
| the CTC ONU SN (an OLT that speaks CTC) | vendor, model, hardware and software version, extended model | `PON_VENDOR_ID`, `EPON_ONU_MODEL`, `HW_HWVER`, `EPON_EXTONU_MODEL` |
| the answer to a TK information message (an OLT that speaks TK) | a firmware number, an OUI and product numbers, a name of up to 63 characters, the MAC address, the numbers of links, ports and queues | what the stock firmware holds (`6716`, `4GEONU`); `EPON_TK_FW_VER`, `EPON_TK_NAME` |

The OLT of the line this was run on speaks TK and KT OAM and never CTC,
so the CTC keys reach nobody on such a line. The ONT of such a line says
other things in the other two places than the stock firmware does: another OUI, other vendor
information and another configuration byte in discovery, and its own
firmware number and name in the information message (the number is also
what the version gets of the 00:D0:CB extension read). Whether an OLT
cares about any of it is not known. The five keys are there so that a
stick can say what the ONT of its line says; what that is belongs to the
line and is not written down here. `oamd` reads them when it starts
(`/etc/init.d/services start oamd`).

The firmware number deserves a thought. The one way such an ONT takes a
firmware image over OAM is 00:D0:CB ("The two other extensions of the ONT
of a KT line"), and an OLT that offers the image to whatever reports less
than the newest would offer it to a stick too. A stick takes no image (it
counts the blocks and drops them); with the number of the newest firmware
there is nothing to offer it. No stick has been seen offered one, and how
an OLT chooses whom to update is not known.

The start line of `oamd` in `/var/log/services.log` shows the OUI, the
vendor information and the configuration it announces.

The MAC address is `EPON_MAC_ADDR` ("Turning it on"). Whether an operator
binds a line to the address of its ONT differs from one to the next.

## Settings

| key | where | what it does |
|---|---|---|
| `PON_MODE` | stock, hardware settings | 2 with `EPON_MAC_ADDR`: an EPON boot |
| `EPON_MAC_ADDR` | odi-only | the MAC address the link registers with, and with `PON_MODE` 2 what makes the boot an EPON one: twelve hex digits, `:` or `-` between the bytes if wanted. Not `ELAN_MAC_ADDR`, which stays as the stick was made ("Turning it on"). REBOOT |
| `LOID`, `LOID_PASSWD` | stock | the CTC authentication answer (24 and 12 characters at most) |
| `OUI`, `PON_VENDOR_ID`, `EPON_ONU_MODEL`, `EPON_EXTONU_MODEL`, `HW_HWVER` | stock, hardware settings | the CTC OUI and the ONU SN fields: only an OLT that speaks CTC asks for them |
| `EPON_OAM_OUI`, `EPON_OAM_VENDOR_INFO`, `EPON_OAM_CONFIG` | odi-only | the OUI (six hex digits), the vendor specific information (eight) and the configuration byte (two) of the discovery TLV, in place of the bytes of the MAC address and of `14` ("What this ONU says it is" above). The stock key `HW_VENDOR_SPECINFO` is read for the second when the store has it |
| `EPON_TK_FW_VER`, `EPON_TK_NAME` | odi-only | the firmware number (four hex digits) and the name (63 characters at most) in the answer to a TK information message, in place of what the stock firmware holds (`6716`, `4GEONU`); the number is also what the version gets of the 00:D0:CB extension read |
| `EPON_SILENT_MODE` | stock, hardware settings | 0: keep asking for registration after the OLT refused; anything else or absent: wait a minute |
| `EPON_ACCEPT_REBOOT` | odi-only | what a Reset ONU from the OLT does: absent or 0 refuses it, 1 answers and reboots a second later, 2 answers and does not reboot (the same three as `OMCI_ACCEPT_REBOOT` on GPON) |
| `EPON_DYING_GASP` | odi-only | 1: the dying gasp frame `oamd` builds once OAM discovery completes is queued for the MAC to send when the power fails. Experimental and off by default: whether the MAC holds that frame until the power fails or sends it at once could not be settled from the firmware, and an OLT told that an ONU is dying may take it off the line. REBOOT |
| `EPON_DATA_HOLD` | odi-only | 1: the upstream data flows of the link are not opened when it registers; they open when the OLT enables traffic with TK action 00a2, and close again on its "disable traffic" and when the link ends. Experimental, **only for a line whose OLT speaks TK OAM**: any other OLT never sends that action, and no user frame would ever go upstream. Without it the flows open with the registration, as the stock firmware does. The ONT of the KT line passes no user frame before that action. REBOOT |
| `OLT_SW_DOWNLOAD` | odi-only | `reject` refuses a software download instead of receiving and discarding it (the GPON key) |
| `/etc/config/oamd.off` | switch file | `oamd` is not started (`/etc/init.d/services stop oamd`) |
| `/etc/config/oamd.trace` | switch file | `oamd` logs every OAMPDU but the plain Information exchange, both ways ("An OLT that speaks TK or KT OAM" above) |

`oamd` reads the store when it starts: `/etc/init.d/services start oamd`
after a change of a key it reads (the registration drops and comes back).

## Looking at it

    oamd -s                      what the daemon last wrote: state, LLID, CTC version, auth, what the OLT asked for, counters
    cat /proc/odi_epon/status    the kernel side: signal and receiver state, the eight LLID entries, FEC, interrupt and frame counters
    cat /proc/odi_epon/clock     the MPCP clock of the MAC against the kernel's, fifteen windows of 200 ms (takes 3 s; stop oamd first for a clean reading)
    cat /proc/odi_epon/gates     the record of the line: every GATE, REGISTER and OAMPDU of the first second of a link, in order, with the OLT's time
    cat /proc/odi_epon/reg       sixteen registers from the one last named (echo 0x036000 > /proc/odi_epon/reg)
    grep oamd /var/log/services.log
    dmesg | grep odi_epon

`state` in `oamd -s` is one of `inactive` (the boot did not make the port an
EPON port: look at the `pon step` lines of `dmesg`), `no-signal`,
`registering`, `refused`, `discovery` (registered, OAM discovery under way)
and `up` (the OLT manages the ONU).

Where to look when it does not come up:

- `no-signal` with the fibre in: the receiver is not in sync, `signal 0` in
  `/proc/odi_epon/status`. Which kind it is stands next to it, and in the
  `loss of signal` line of `dmesg`:
  - `signal_detect 0`: the receiver sees no light at all. The optics page
    shows the received power; if there is power there and no signal detect
    here, the fault is between the optics and the receiver, and that is
    worth a report.
  - `signal_detect 1` and `rx_sync 0`: light, and nothing the receiver can
    lock to. The clock recovery is reset every 2 s (`cdr_resets` counts).
    If it never syncs, the fibre does not carry 1G EPON (a GPON or a 10G
    EPON line looks like this), or the receiver set-up of the mode set is
    wrong for this stick: send `rx_state` with the report.
  - `rx_state` is the low nine bits of the receiver state word: bit 8 the
    signal detect, bits 7:4 the state the MAC takes its loss of signal
    from (1 is in sync).
- `registering` for ever: the MAC sends its request and no REGISTER comes
  back, or the OLT's OAM never starts. `register_requests` counts the
  requests, `registrations` the completions the MAC reported, `gate_frames`
  and `register_frames` what reached the CPU (`register_last_flags`: 2 is a
  deregistration, 4 a refusal). An OLT that authorises by MAC needs the
  address it knows in `EPON_MAC_ADDR`.
- registered once (`registrations 1`, `oamd: registered with the OLT` in the
  log) and `registering` again a few seconds later, with `oam_rx 0`: the
  OLT's OAM does not reach `oamd`, which gives a link up after five seconds
  of silence, as the stock daemon does. `pon_rx_not_taken` counts the frames
  from the fibre that reached the CPU and were neither OAM nor MPCP, and
  `pon_rx_not_taken_last_type` is the EtherType of the last one.
- registered and deregistered by the OLT a tenth of a second later
  (`deregistered by the OLT N ms after it registered the link` in `dmesg`,
  counted on the OLT's own clock), and no REGISTER for any request after
  that until a reboot: the OLT stopped hearing the stick. That is what the
  first stick on a KT line did, and "A line with little light to spare"
  below is why. The record of the line shows it: the OLT grants what the REPORTs
  ask for during the first tens of milliseconds and then never again,
  although `oamd` goes on queueing frames.
- up for seconds or minutes and then deregistered, again and again: the
  same shortage, a little less of it. The stick registers again by
  itself. An OLT of a KT line also says something about it, a KT set of leaf 1a with the value 1,
  its optical power alarm for this ONU, which the ONT of the line shows on
  an LED: the stick was sent it before such deregistrations, but also in
  links that then held, and the ONT of that line once, so it tells a line
  at the edge and not that the link is about to go. (The TK message 06 02
  that follows it comes before every deregistration, whatever the reason.)
  The fibre and its connectors decide what arrives at the OLT.
- `refused`: the OLT answered the request with a Nack.
- `up` and no traffic: the VLAN the OLT expects (above), then `auth` (an
  OLT that authenticates by LOID passes no traffic until it is `ok`), then
  `EPON_DATA_HOLD` (with 1, no user frame goes upstream until a TK OLT
  enables traffic; `data_hold` in `/proc/odi_epon/status`).

### The record of the line

`/proc/odi_epon/gates` is what the OLT sent and what this ONU did, an entry
a line, for the first 448 things after the activation: the MAC hands the
CPU a copy of every GATE until the record is full, about a second into a
link, and then keeps them to itself again. An entry has its number, the
milliseconds since the first, the kind, the MPCP time of the MAC when the
CPU saw it, and three counts of what the MAC had sent by then: REPORTs,
REGISTER_ACKs, frames from its queues.

| kind | what | what follows |
|---|---|---|
| `D`, `G` | a discovery GATE, a GATE | its timestamp, how far the MAC's time was past it when the CPU got to it (time quanta of 16 ns), the flags byte, and each grant as `+start length`, the start counted from the timestamp, with an `r` where the grant asks for a REPORT |
| `R` | a REGISTER | timestamp, flags (3 registered, 2 deregistered, 4 refused), LLID, sync time, pending grants |
| `O`, `T` | an OAMPDU received, sent | length, flags, code, its first four bytes |
| `P` | the probe (below) | as `T` |
| `N` | what the driver did | a registration request, the queues emptied (and how long it took), the link seen registered, the link dropped, the signal lost or back |

Read on the OLT's clock, the timestamps, it says what no counter does: how
often the OLT polls, how long its grants are, whether a frame `oamd` queued
(`T`) was followed by a longer grant, and how long after its last grant
the OLT gave the link up. On the KT line the OLT polls every millisecond
with a grant of 154 time quanta, room for one REPORT, and answers a REPORT
that announces a frame with a grant that much longer 40 microseconds later.

`echo > /proc/odi_epon/gates` forgets the record and starts a new one.
`echo "probe 8 16" > /proc/odi_epon/gates` does the same and has the driver
send the first OAMPDU of the next link eight times more, 16 ms apart: an
OAMPDU repeated tells the OLT nothing new, and the record shows for each
of them whether a frame queued at that moment was still granted.

`/proc/odi_epon/reg` reads registers: `echo 0x036000 > /proc/odi_epon/reg`
names one, and a read shows sixteen from there on. The EPON MAC is at
0x036000, its counters at 0x032800. `echo 0x036010 0x00000009 >` writes
one word, in the EPON MAC only and not the word that forces the laser on;
it is logged. For bringing the port up on a line nobody has seen it on.

### A line with little light to spare

The laser driver of this stick, a Semtech GN25L95, starts every boot with
the bias and the modulation its EEPROM holds, more than it settles at, and
then runs two loops of its own: one moves the bias to hold the mean power
at a set-point, one moves the modulation to hold the extinction ratio. The
first hundred bursts of a link take both to where the module was
calibrated. On the stick all of this was measured on, the module shows
that as a mean power of about 1.6 mW (+2.1 dBm).

The first EPON line this image saw, a KT line, did not hear that. The
stick registered, on the strength of its first bursts, and the OLT lost it
between the 20th and the 80th of them: no grant for any REPORT from then
on, the link deregistered 50 ms later, and no answer to a registration
request afterwards, 6770 of them in one run of two hours.

A PON power meter on that fibre read -23.0 dBm of the OLT's light at
1490 nm: inside what an EPON PX20 ONU is specified to receive, by one
decibel. A fibre near the edge of its power budget, then, and what the
stick sends has as little to spare on the way back.

**What the module shows, against that meter.** Two sticks were held
against it on that line:

| | the module shows | the meter read |
|---|---|---|
| light received, either stick | -26.4 and -26.0 dBm | -23.0 dBm |
| light sent, the first stick with its laser driver set to send more (below) | +4.0 dBm | +3.5 dBm |
| light sent, the second stick as made | +2.0 dBm | +2.5 dBm |

The received power the module shows is some 3 dB under the meter, on
both: **a line is not to be judged by it** (the ONT of that line showed
-24.9 dBm). The power sent is within half a decibel, the one high and the
other low, so two sticks that both show 1.6 mW as made are a decibel
apart: about +1.6 dBm from the first and +2.5 dBm from the second.

**What that line takes.** The second stick, as it was made, held that
line for the five minutes it was watched, at the +2.5 dBm the meter read
from it. With the meter left in the path, which took 1.2 dB of the light
either way by what the module showed before and after, the OLT dropped it
after 11 seconds, again after 146, and then did not take it back. So that
OLT keeps a stick that reaches it with +2.5 dBm less the fibre and loses
one a decibel under that: the first stick as made is such a one, and the
second holds by less than its own decibel. Nothing here was watched for
longer than an evening. A stick that holds such a line as made may hold
it by very little; `deregistered` in `/proc/odi_epon/status`, counted
over days, says whether it does.

**This image sends what the module was made to send, and no more.** The
first stick holds that line when the power its laser driver regulates to
is raised (one byte of the chip, its power set-point: at half as much
again, 2.44 mW where it was made for 1.6 mW, the link held), with both
loops left running. That was done by hand, and making a boot do it is a
change of its own, not part of this one: as this image is, a stick that
sends too little for its line does not hold it. The fibre comes first in
any case: connectors that are clean and of the polish the line has, and
the operator, when a meter reads as little light as it did here.

The ONT of that line, on the same meter, sent about +2 dBm when it came
up, the 1.6 mW it reports to the OLT itself, and about +4 dBm a little
later. What takes it there was not found. The OLT, for its part, tells an
ONU whose light it finds too weak: a KT set, a7/001a, which the log has
as `optical power alarm of the OLT for this ONU: raised`, and `cleared`
when it is content. The first stick, sending the +3.5 dBm of the table,
got the one in one boot and the other in the next, so that alarm turns
near there; a stick that gets `raised` again and again has less than that
OLT wants, whether the link holds or not. `oamd` tells of the alarm and
does nothing about it, like every other set.

What is not known: what a line with light to spare does (it should need
none of this), and how any of it holds over months. A report from either
is worth sending.

Two more things the first line showed, both in the first milliseconds of a
link:

- The MAC adds a frame to the first upstream queue for every discovery
  GATE it hears while no registration is asked for, and the first grant
  with room carries them all to the OLT in front of everything else: three
  on a stick that registers at once, eighteen on one that waited twenty
  seconds. The driver empties the queues of a link when it asks for a
  registration and again the moment the link registers (`queues emptied`
  in the record, `queue_drains_failed` in the status).
- A line on the serial console holds the CPU for some 50 ms, wherever it is
  written. A REGISTER logged from the receive path kept the OLT's first
  OAMPDU waiting that long. What the driver says while a link comes up or
  goes is in the kernel log only (`dmesg`), not on the console.

## What is not there

- Verification on more than one line, on any line with light to spare,
  and against any OLT that speaks CTC (above).
- Nothing raises the power of the laser for a line with too little light
  to spare ("A line with little light to spare" above).
- One logical link only (LLID table entry 0), as a stock stick runs with
  its factory settings.
- The data-path settings an OLT provisions are not programmed (the table
  above). The port is a transparent bridge with strict-priority queues.
- No multicast control: IGMP snooping and the CTC controllable multicast
  are acknowledged, multicast is flooded to the host port.
- No alarms are raised and no performance counters are collected.
- `oamd` is not a watchdog client: if it stops answering, init restarts it
  when it exits, and nothing resets the stick for it.
- The web UI and the exporter read the GPON state: on an EPON boot the
  status page shows a GPON ONU that never activates. The management side
  (addresses, ssh, firmware slots, the host port settings) is unchanged.
- The stock firmware's PON-type detector is not reimplemented: this image
  never rewrites `PON_MODE`.
- TK and KT OAM are answered as the ONT of a KT line answers them ("An OLT
  that speaks TK or KT OAM" above), and nothing an OLT sets through them
  is applied: it is kept, read back and told in the log.
- Storm control an OLT sets through the 00:A1:02 extension is kept and
  read back, not programmed, and its MAC table reads empty ("The two small
  extensions" above).
- 10G EPON is not in the stock firmware of this stick either.

## Where the bring-up comes from

The other register replay tables of this image were captured on a stick
(`docs/SWITCH.md`). There was no EPON line to capture on when this one was
made, so the EPON table was produced another way, and what that way is
worth is stated here.

The switch code of the stock kernel (image V1.0-220923) was run in a CPU
emulator against a model of the switch's registers and tables, and every
field write, table row and wait it makes was recorded: for the PON MAC mode
set to EPON, for the EPON MAC init, and for the switch calls the stock OAM
daemon makes when it starts. The record is `test/fixtures/epon-stock-emu.txt`
(its header has the format), and `tools/regtrace/mkeponinit.py` turns it
into `tools/regtrace/tables/epon_init.txt`, the source of `epon_init.bin`.
The emulator harness itself is not in the repository: it is tied to
addresses inside that one kernel image.

How far the emulator can be trusted was measured on what a real stick does
too, against the captures in `test/fixtures`:

- the PON MAC init (the `ponmac` step): 298 of 298 records identical, in
  order;
- the whole SDK init: 2794 of the 2916 records identical, in order. The 122
  that differ are accesses whose values depend on what a PHY answered
  (the `switch` and `port` steps), one in `l2` and two in `trap`;
- the GPON mode set (the `gpon` step), which runs the same code as the EPON
  one up to the mode: 350 of 362. The 12 that differ are values computed
  from what the hardware reads back, and the pin the mode set drives.

Those differences are also where the EPON trace cannot be taken as it is,
and `mkeponinit.py` (its header has each one) replaces what the emulator
could not know with what a real stick's capture holds at the same point:
the two PON buffer base addresses, four flow control fields, and the pin.
It leaves out what this image decides for itself: the laser pin (the
`laser` step), the unmask of the EPON interrupt (the driver does it with its
handler in place), and the stock daemon's ACL rules, loop detection and
CPU port limits, which serve the stock firmware's own management.

The run-time sequences (an LLID table entry, the registration request, the
interrupt handler, the clock recovery reset, FEC, a churning key, the OAM
settings of the port) were recorded the same way and are driver code;
`test/odi_epon_hw_test.c` holds each against its record, write for write.

What this does not cover: anything that depends on what the EPON MAC
answers on a live line. The emulator has no OLT. That part has since been
run on the one line of the top of this page, where a stick registers and
holds its link with this table.

## Tests

All host-side, part of `make test-host`:

| test | what it holds |
|---|---|
| `mkeponinit_test.sh` | the committed table is the generator's output from the trace |
| `odi_epon_blob_test.sh` | what the kernel accepts of an EPON table, and the two record kinds only it holds |
| `odi_epon_init_test.sh` | a replay of the shipped table writes what the trace says, record for record, from a register file of zeros and from one of ones |
| `odi_epon_hw_test.sh` | each run-time register sequence against the stock one |
| `odi_switch_epon_platform_test.sh` | the switch settings of an EPON boot, port isolation included |
| `odi_gpon_irq_test.sh`, `odi_init_test.sh` | the shared interrupt line, and that a boot is one PON or the other |
| `epon_oam_test.sh`, `epon_link_test.sh` | the OAM frame format, discovery, and a link through its whole life |
| `epon_ctc_test.sh` | the CTC extended OAM, request by request |
| `epon_tk_test.sh` | TK OAM: every request of the stock firmware's table and of the trace of a KT line against its answer there, then what no table says (other attributes and values, read backs, where a walk ends, the information message, what is kept of a request without an answer) |
| `epon_kt_test.sh` | KT OAM: the same against its table, then every leaf as the ONT of a KT line answers it, the leaves it meets with silence, the status event, and the idle-reboot window through a day and more |
| `epon_gcom_test.sh`, `epon_cortina_test.sh` | the GCOM and Cortina extensions (00:0F:E9, 00:A1:02), request by request |
| `epon_pmc_test.sh`, `epon_dasan_test.sh` | the PMC and Dasan extensions (00:0C:D5, 00:D0:CB): every opcode and flag, the log lines, the firmware image that is dropped, the frames that go out beside an answer |
| `epon_status_test.sh` | the text of `oamd -s`: its keys and their order, what stands behind the counters, the list of what an OLT set through each of the six extensions that keep one |
| `epon_cfg_test.sh` | the config store reader of `oamd` |
| `epon_boot_test.sh` | the two settings, the step list of each boot, which daemon runs |

`make test-epon` builds `oamd` for the stick and starts it under qemu.
`make test-rcs` has an `epon` set beside its GPON ones: the real `rcS`,
`rcS.pon` and `rcS.dev` run on the image's busybox with both keys set, and
what they execute and write under `/proc` is held to a golden
(`test/fixtures/rcs-trace-epon.txt`): the EPON verbs in order, no GPON verb,
no watchdog registration of omcid.
