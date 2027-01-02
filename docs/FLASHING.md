# Flashing and trial boot

> **In short.** This page is a procedure you follow step by step: back up
> the stick, install an image, boot it once on trial, make it permanent,
> and go back if it does not work. It is for anyone who installs or
> updates the firmware. Do the steps in order and do not skip the backup.
> Read first [Safety model](../README.md#safety-model) and the short
> install path in the
> [README](../README.md#install-from-the-stock-firmware). The
> [getting started guide](guide/getting-started.md#3-flash-odi-oss-safely)
> tells the same in plain words, and the
> [troubleshooting guide](guide/troubleshooting.md#after-an-update-the-stick-runs-the-previous-image-again)
> says what to do when a trial went back to the previous image.

The full procedure for putting an image built here onto a stick, and for
getting back out if it does not come up. Read "Safety model" in the top-level
README first if you have not already.

## Verifying a release

Every GitHub release (`.github/workflows/release.yml`) ships beside the image
tarball (`<version>.tar`, `v1.21.0.tar` for v1.21.0; a local build writes
its own under `out/image/`): `<version>-sources.tar`, `SHA256SUMS` (the tarball, the sources and
the SBOM), a CycloneDX SBOM (`sbom.cdx.json`, built by
`tools/generate-sbom.sh`), and two kinds of GitHub attestation: build
provenance (this came from this repository's `release.yml`, from this commit)
for the tarball, the sources, the SBOM and `SHA256SUMS`, and an SBOM
attestation (this SBOM describes this tarball). Checking them needs only `gh`,
already authenticated:

    gh attestation verify <version>.tar -R AndreZiviani/odi-oss
    gh attestation verify sbom.cdx.json -R AndreZiviani/odi-oss
    sha256sum -c SHA256SUMS

`gh attestation verify` checks the attestations against the file on disk and
reports which workflow run produced them; a mismatch (wrong file, tampered
tarball, or a build from a fork) fails loudly rather than silently serving a
false positive.

The SBOM is human-readable JSON (`jq . sbom.cdx.json`) and lists the runtime
components of the image apart from the build tools: every runtime component
has a version, a purl, a license and a place in the dependency graph, each
file the image carries (the binaries, the `confd` web assets, the register
replay tables) has its SHA-256 and the path it has in the rootfs, and gcc and
binutils are marked `excluded` (build only). To check the SBOM itself, with
python3 and nothing else:

    tools/verify-sbom.sh sbom.cdx.json --sums SHA256SUMS

That checks the structure, the licenses, the hashes, that no build tool is a
runtime dependency and that the SBOM is the one `SHA256SUMS` lists. Add
`--rootfs <dir>` with the rootfs of the image unpacked (`tar -xf
<version>.tar`, then `unsquashfs -d <dir> rootfs`) to re-hash every file the
SBOM lists against the real image. CI runs the same check against a generated
SBOM and against deliberately broken ones (`test/sbom_test.sh`, part of
`make test-host`).

## Backing up the whole flash

Do this once before the first flash of a stick, and again before anything that
rewrites the environment or the config store. It takes about ten seconds and
the result is the only way back from a mistake the two firmware slots cannot
absorb: they protect against a bad image, not against a lost config store, a
damaged bootloader environment or a wrong `flash_eraseall`.

**What is on the flash.** 8 MiB of SPI NOR, which the kernel exposes as one MTD
partition per region, in this order and with no gaps (read the names and sizes
from your own stick: `cat /proc/mtd`, and never trust the numbers, only the
names):

| partition | offset | size | what it holds |
|---|---|---|---|
| `boot` (mtd0) | 0 | 256 KiB | the bootloader |
| `env` (mtd1) | 256 KiB | 8 KiB | bootloader environment, first copy |
| `env2` (mtd2) | 264 KiB | 8 KiB | bootloader environment, second copy |
| `config` (mtd3) | 272 KiB | 240 KiB | the jffs2 config store: identity and every setting |
| `k0` (mtd4) / `r0` (mtd5) | 512 KiB / 1840 KiB | 1328 KiB / 2512 KiB | slot 0 kernel and root filesystem |
| `k1` (mtd6) / `r1` (mtd7) | 4352 KiB / 5680 KiB | 1328 KiB / 2512 KiB | slot 1 kernel and root filesystem |

The other MTD nodes (`Partition_008`... and `linux`/`rootfs`) are 4 KiB
placeholders and aliases of the slot that is running: not separate flash, and
not part of a backup.

**The config partition is the one that cannot be rebuilt.** It holds
`GPON_SN`, the PLOAM password, `ELAN_MAC_ADDR` and `MAC_KEY` (`docs/SETTINGS.md`),
the identity the OLT authenticates the line on, plus the host keys and the web
UI credentials. A new image does not recreate them, `flash_eraseall` on
`config` removes them for good, and a copy of it is as sensitive as the
stick: it is in clear text. Keep the dump out of any repository, mode 600,
in a directory only you can read.

### An erased config partition

An erase does not leave the stick unreachable. The stock firmware writes a
default store into an empty partition at its next boot; this image does the
same with `/etc/scripts/config-reseed.sh`, which rcS runs right after the
partition is mounted and before anything reads the store. `lastgood.xml` or
`lastgood_hs.xml`, when missing or empty, is installed from
`/etc/config-template/` on the read-only rootfs. A file that is there is
never touched, whatever it holds.

What the stick then has:

- the management address 192.168.1.1/24, so the boot is confirmed and the
  web UI answers there (with admin/admin, as with no `confd.auth`, and the
  page says so);
- an empty `GPON_SN` and PLOAM password: the gponsn and gponact steps are
  skipped, so the PON stays down instead of ranging with the driver's own
  serial. Type the serial (and password, LOID) in the web UI and apply, or
  restore a backup of the partition;
- `ELAN_MAC_ADDR` of the Realtek prefix `00e04c` and three random bytes, so
  two recreated sticks on one LAN do not share a MAC;
- every other stock key at the stock default, so `flash set` and the web UI
  can save any of them, and the stock slot, which shares the partition,
  finds a store it knows.

What is lost for good: the identity, the host keys and ssh authorized keys,
the web UI password and every setting of `odi.conf` (each falls back to its
default when the file is missing). A web UI backup taken before (from
v1.26.0, System > Backup & reset) brings back the settings, and the files you
tick of it: the SSH host key, the sign-in keys, the identity snapshot and the
calibration. It does not write the web password; set a new one. On some boards the stock firmware loads
laser calibration from a file on this partition (`rtl-3320-backup.bin`, for
one kind of laser driver), which this image does not read. The lab sticks
have no such file. Run `ls /var/config` on the stock firmware to see if yours
does, and keep a backup if so: from v1.26.0 the web UI backup carries it.

The recreation is logged once in the kernel log (`config-reseed:
event=config_reseeded`) and recorded in `/etc/config/config-reseeded` until
`config-reseed.sh ack`; the diagnostics summary names it while the record is
there.

The template is the store the stock firmware (`V1.0-220923`) writes into an
empty partition, taken off-device: its `configd`, which holds the defaults,
and `xmlconfig -def_mib`, `-def_mib -hs`, `-nodef -if /etc/config_default*.xml`
and `-of [-hs]`, run under qemu-user in a chroot of the stock rootfs, in the
order its `config_xmlconfig.sh -b` uses for an empty store. qemu-user needs
one change for it: the vendor library writes to unaligned addresses, which
the stick's kernel completes in software and qemu-user faults on, so qemu was
built with unaligned accesses allowed (`default_tcg_memop_mask = MO_UNALN` in
`target/mips/tcg/translate.c`). From that output, `GPON_SN`,
`GPON_PLOAM_PASSWD` and `ELAN_MAC_ADDR` are emptied (the stock defaults are a
fixed serial, password and MAC shared by every stock stick), and the four
login keys a stick in service does not carry (`USER_NAME`, `USER_PASSWORD`,
`E8BDUSER_NAME`, `E8BDUSER_PASSWORD`) are left out; nothing in this image
reads them.

**From the web UI.** The web UI of v1.26.0 can download the whole flash as one
file: System, Backup & reset, "Download whole flash". It finds the eight partitions by name
in `/proc/mtd` and reads them from the `...ro` nodes, so the file is what the
`ssh` command below writes. It is refused until a password of your own is set.
Keep it as private as the dump below, and check it against the stick over `ssh`
("Check it"): the page compares only the size. There is no restore from the
page.

**Read it.** Read the partitions in order and stream them to the host; do not
stage them on the stick, whose `/tmp` is RAM (a tmpfs capped at 8 MB) and cannot hold 8 MiB
(`docs/ACCESS.md`, "Copying files: scp"). Reading the `...ro` nodes cannot
change the flash:

    umask 077
    ssh root@<stick> 'for n in 0 1 2 3 4 5 6 7; do
        dd if=/dev/mtd${n}ro bs=4096 2>/dev/null; done' > flash-<stick>-$(date +%Y%m%d).bin
    ls -l flash-<stick>-*.bin        # must be 8388608 bytes

On our 6.18 kernel `dd` without a `count` stops at the end of the partition by
itself; it was checked with a bounded read (`timeout`), and the whole read
above takes about ten seconds. (The node numbers above are the order of
`/proc/mtd` on the images this tree builds. If yours differs, list the names
and read the eight regions in the order of the table.)

**Check it.** Compare each partition on the stick against the same bytes of
the file, so a short or corrupt transfer is found now rather than during a
restore:

    ssh root@<stick> 'for n in 0 1 2 3 4 5 6 7; do
        printf "mtd$n "; dd if=/dev/mtd${n}ro bs=4096 2>/dev/null | md5sum; done'
    # on the host, one partition of the file (offset and size in KiB from the table):
    dd if=flash-<stick>-<date>.bin bs=1024 skip=272 count=240 2>/dev/null | md5sum   # config

The config partition is mounted and live: if a setting is saved between the
two reads the sums differ for that partition alone. Read it again.

A stick that is reachable only over telnet (the stock image) cannot do the
`ssh` form: have it listen and pull, `nc -l -p 12346 < /dev/mtd3ro` on the
stick and `nc -d -w 5 <stick> 12346 > config.bin` on the host. The `-d` is
mandatory, because without it the transfer is silently cut short. Check the size
and the md5 on both ends. That pair of commands copies one partition: run
it once for each of the eight in the table, into one file each, with the
numbers `cat /proc/mtd` shows on the stock firmware.

**Restore.** The write path is the one `fwu.sh` uses: erase the partition, write
the bytes to its `/dev/mtdN` node, read it back and compare. Nothing here has
been exercised as a whole-flash restore, only the read, so do it one partition
at a time and verify each before the next:

- **A firmware slot (`k0`+`r0` or `k1`+`r1`)**: never restore the slot you are
  running from (the kernel marks it read-only, and `fwu.sh` refuses it).
  Boot the other slot, then either flash a release tarball with `fwu.sh` (the
  normal way) or write the saved partitions back:

      ssh root@<stick> 'flash_eraseall /dev/mtd5 && cat > /dev/mtd5' < r0.bin
      ssh root@<stick> 'cmp - /dev/mtd5' < r0.bin    # "EOF on -" is the match

  with `r0.bin` cut out of the dump by offset and size, as above. The
  write above takes the slot's rootfs only; do the kernel (`k0`/`k1`) the
  same way, and write it **last**, as `fwu.sh` does, so that an interrupted
  restore leaves a kernel U-Boot refuses rather than a valid one over a
  half-written rootfs.

  **Before you point the next boot at a slot you wrote or restored by
  hand**, check it from the running slot. Running this image,
  `nv slotcheck <slot>` checks the uImage magic, header CRC and data CRC
  and the squashfs superblock ("Checking the other slot", below). Running
  the stock firmware, nothing below is a CRC check: it has no CRC32 tool
  (`cksum` is the POSIX CRC, not the uImage one), so the header and data CRC
  that U-Boot verifies cannot be recomputed there. What can be checked on
  either, with the applets `fwu.sh` itself relies on:

  1. Which slot is running and what the environment says, so you do not
     touch the running slot or the committed one:

         cat /proc/cmdline; nv getenv sw_active; nv getenv sw_commit; nv fallback sw_commit

     The slot you are about to restore must be neither the running one nor
     the one `sw_commit` names, in both copies.
  2. The kernel partition holds a uImage, not erased flash: the first four
     bytes are the magic `27 05 19 56` (an erased partition reads `ff`):

         dd if=/dev/mtd6ro bs=4 count=1 2>/dev/null | md5sum
         printf '\047\005\031\126' | md5sum      # the two sums must be equal

     (`mtd6` is `k1`, `mtd4` is `k0`; take the number from `cat /proc/mtd`.)
  3. Both partitions of the slot are byte-for-byte what you meant to write,
     by md5 against the dump or the release you took them from. For a
     release tarball, compare the member against the partition, which is
     larger than the member: `tar -xf <version>.tar uImage -O | cmp - /dev/mtd6ro`
     says `EOF on -` when every byte of the member matches (as in the write
     check above). A dump taken with "Backing up the whole flash" compares
     whole partitions by md5.
  4. What is **not** checked: the uImage header CRC and data CRC (unless
     `nv slotcheck` ran), and that the kernel matches the rootfs next to it. Both are left to U-Boot at
     boot, which refuses a bad kernel and boots the committed slot
     instead, so the check that settles it is the trial below.

  Then take the safe path, never `sw_active`: `nv setenv sw_tryactive <slot>`
  and `reboot` boots that slot once under the watchdog and returns to the
  committed one on any failure ("Trial-booting it"); only after you have
  logged in and checked it, `nv commit <slot>` from that slot
  ("Committing"). Do not write `sw_active`, and do not write `sw_commit`
  before the trial.
- **The bootloader environment (`env`, `env2`)**: prefer `nv setenv`
  (`docs/TOOLS.md`), which rewrites one copy at a time. A raw restore is for a
  damaged environment: write `env2` first, check it, then `env`, so one copy is
  valid at every moment of the restore.
- **The bootloader (`boot`)**: do not restore it unless it is damaged. A
  power cut or a bad write during the erase leaves a stick that does not
  boot at all, and this tree has no way to bring one back (see "If it does not
  come up": recovery needs the UART on the board, which means opening the
  stick).
- **The config partition (`config`)**: it is mounted, and a raw write under a
  mounted jffs2 is not safe. Restore settings with the web UI's Restore (or
  the copy `tools/config-backup.sh` keeps, `docs/SETTINGS.md`), which carries
  every key. Keep the raw `config` copy as the last-resort record of the
  identity: with it, `GPON_SN`, `ELAN_MAC_ADDR` and `MAC_KEY` can be read back
  out and typed in again if the partition is ever lost.

An erase under the stock firmware, before this image is installed, leaves a
different trap. The stock firmware recreates the store with its own default
serial, so the first boot of this image finds a store that carries a
`GPON_SN` and takes the identity snapshot from it (`docs/SETTINGS.md`, "The
identity snapshot"): the snapshot then holds the stock defaults, not the
identity of the line. Once the serial, password and LOID are set and the
line registers, make the snapshot hold them, with "Keep the current values
as the snapshot" on the Config, ONU identity page or over ssh:

    identity.sh replace --yes

Until then, "Restore first captured identity" would write the stock
defaults back. Once the line has worked for 10 minutes, restore takes the
values it worked with (`identity.good`) instead. An erase under this image leaves `GPON_SN` empty, and no
snapshot is taken before the first boot after a serial is set.

## A board that is not listed

For a board that is not in the README,
"[Supported hardware](../README.md#supported-hardware)". The image sets pins
as it boots, before it knows the board. A board that differs could stop
answering, and could need a serial (UART) connection or a flash programmer
to recover.

1. Post what
   [Before you flash a board that is not listed](QUALIFICATION.md#before-you-flash-a-board-that-is-not-listed)
   asks for, and wait for an answer.
2. **Unplug the fibre.** Leave it unplugged until the last step. This is the
   real guard against a laser that shines when it should not.
3. On the stock firmware, tell this image to leave the laser off (the stock
   firmware itself ignores the file and keeps its laser as it was):

       touch /var/config/optics.off

   This image then never drives the laser's transmit-disable line, and
   refuses GPON activation. Whether that leaves the laser dark depends on
   how the board is wired.
4. Do all the steps of [Before anything](#before-anything): find the slot to
   flash, record the environment (keep that output to yourself) and copy the
   tarball to the stick. Check the way back: `nv getenv sw_commit` must name
   the running slot, and `nv getenv sw_tryactive` must print a value (`2`
   means no trial is waiting). If either prints nothing, stop and say so in
   your issue. `fwu.sh` only warns when the stock `nv` cannot read
   `sw_commit`.
5. Flash with `fwu.sh` from the stock shell ([Flashing](#flashing)), **never**
   from the stock web page
   ([From the stock web page](#from-the-stock-web-page): it does not show what
   `fwu.sh` printed). If
   `fwu.sh` says that the flash partitions or the RAM are not those of the
   reference board, nothing has been written: post its message and wait. Do
   not set `FWU_FORCE_BOARD=1` unless you are told to and can recover the
   board (UART or a flash programmer). When it has written the slot,
   [trial it](#trial-booting-it). Do not commit.
6. Log in within five minutes ([The trial guard](#the-trial-guard)) and
   download the [diagnostics bundle](DIAGNOSTICS.md). No service and
   `laser on 0` are expected here. Post the bundle and wait for an answer.
   If you cannot reach the stick, wait ten minutes: the watchdog or the trial
   guard should bring the stock firmware back. If it does not, unplug the
   stick and plug it in again, which boots the committed slot. Either way, do
   not arm the trial again; say in your issue what happened.
7. Only then: `reboot` (back to the stock firmware),
   `rm /var/config/optics.off`, arm the trial again, and connect the fibre.
   [Check the laser](#trial-booting-it) before you commit. If it stays off,
   do not set `ODI_LASER_UNVERIFIED`: unplug the fibre again and post what
   you see.

## Before anything

1. **Find out which slot is running**, and flash the *other* one:

       cat /proc/cmdline

   `root=31:5` is slot 0, `root=31:7` is slot 1.

2. **Plan to reach the trial within five minutes.** A trial of this image
   that nothing reaches over the management path in its first 300 s
   reverts by itself ("The trial guard", below): log in over ssh (or open
   the web UI) in that time, or let the metrics scraper do it. Separately,
   rcS confirms userland to the watchdog once its own steps have run,
   without looking at the network; with no confirmation within 120 s of
   uptime the kernel resets the board. For development, `echo <address> > /etc/config/confirm-arp` makes rcS
   confirm only after an ARP reply from that IPv4 address (an empty or
   invalid file is no target: the boot confirms as usual; see
   `docs/SETTINGS.md`), so an unreachable trial reverts by itself and keeps
   its ramlog. Only set it when the host really answers at that address: on
   a trial, no reply means a fall-back to the committed slot; on a
   committed slot of this image, a reboot loop.

3. **Record the bootloader environment**, so there is something to compare
   against afterwards, and so you know what to restore if something goes
   wrong with the environment itself rather than the image:

       nv getenv

   Keep `sw_tryactive`, `sw_commit`, `sw_active`, and the version strings.
   **`sw_commit` must already equal the running slot.** That is what the
   revert path (`boot_by_commit`) reads on the next boot; `fwu.sh` itself
   refuses to write the slot named by `sw_commit` (in either environment
   copy), but confirm it yourself — the failure this protects against is a
   trial reverting *into* the unproven image instead of away from it.

4. **Copy the tarball to the stick.** `/tmp` is a RAM tmpfs (capped at 8 MB)
   on a device with a few MB of free RAM, so do not unpack the whole tarball — `fwu.sh` streams
   each member out of it with `tar -O` and needs only itself and the
   checksum file on disk beside it:

       scp -O <version>.tar root@<stick>:/tmp/    # from this image, see docs/ACCESS.md
       cd /tmp && tar xf <version>.tar fwu.sh md5.txt
       md5sum <version>.tar     # compare against the value the build printed

   The stock image has telnet and no `scp`. There, have the stick listen
   and push the tarball from the host:

       nc -l -p 12345 > /tmp/<version>.tar      # on the stick, over telnet
       nc -w 5 <stick> 12345 < <version>.tar    # on the host

   The stick's `nc` does not exit when the transfer ends: stop it with
   Ctrl+C once the host side has returned, then run the `tar` and `md5sum`
   lines above.
   Some stock images accept only the first telnet connection after a boot,
   so keep that session open until the flash is done.

## Flashing

    ./fwu.sh <slot> <version>.tar

In a safe-mode boot, acknowledge it first (`/etc/scripts/safe-mode.sh ack`,
or the banner button): a safe-mode boot nobody acknowledged reboots by
itself at 1800 s of uptime (`docs/SETTINGS.md`, "The timed exit"). That
exit waits for a write started from the Firmware page (`fwu_starter.sh`,
through its writer lock), but `fwu.sh` run by hand takes no lock and is not
seen, and a slot armed with
`sw_tryactive` would be tried by that reboot with nobody watching.

`fwu.sh` is ours, and it:

- refuses a board that does not look like the reference board (below);
- refuses to write the slot it is currently running from, cross-checked
  against `/proc/cmdline` and `sw_active`, and refuses outright rather than
  guessing if it cannot tell;
- refuses to write a slot armed with `sw_tryactive`, since the next boot would
  try it even half written (cancel with `nv setenv sw_tryactive 2`);
- names up front any tool it needs that the running image lacks (`tar`,
  `sed`, `cksum`, `md5sum`, `cmp`; it uses no `cut`, which some stock
  firmwares do not have), before it touches anything;
- verifies both members (kernel and rootfs) and checks they fit their
  partitions **before** erasing anything, so a bad tarball never leaves you
  with an erased partition and nothing to put in it;
- writes in an order that makes an interrupted flash unbootable instead of
  half-valid: it erases the kernel and rootfs partitions first, writes the
  rootfs, and writes the kernel **last**. U-Boot refuses a kernel that is
  erased or short (bad magic or data CRC), so a power cut at any point leaves
  a slot the bootloader will not start, never a valid new kernel over a
  missing or old rootfs;
- reports by name which partition is left unbootable if a write does fail
  partway, because that is exactly the information that decides whether the
  stick still boots at all;
- never touches the config partition, so host keys, the web UI credential
  and feature flags on the stick you are flashing survive.

**The board check.** The image has one flash map and one 32 MB RAM layout
built in, so before anything is erased `fwu.sh` checks both. `/proc/mtd` must
hold `boot`, `env`, `env2`, `config`, `k0`, `r0`, `k1` and `r1`, with the
sizes of the reference stick and in that order, and `MemTotal` in
`/proc/meminfo` must be from 20000 to 32768 kB. If `MemTotal` cannot be read,
it says so and goes on. A match does not prove the board is supported
(`docs/QUALIFICATION.md`): the pins are not checked. A refusal names what it
expected and what it found. `FWU_FORCE_BOARD=1 ./fwu.sh ...` goes on anyway.
Use it only if you know why your board differs and can recover it (UART or a
flash programmer). `FWU_FORCE=1` does not skip this check, and
`FWU_FORCE_BOARD=1` skips no other one.

The web UI Firmware page and the stock web page have no way to set it. A
write started from the web UI is refused with nothing erased, and the log on
the page says why. To override, flash from a shell, as above.

Clean up afterward:

    rm /tmp/<version>.tar /tmp/fwu.sh /tmp/md5.txt

### From the stock web page

> The documented first install is the shell one, above: it lets you back up the
> flash first. This one was run on a stick through the page of `V1.0-220923`: a
> good image came up as a trial, a restart without a commit went back to the
> stock firmware, a damaged file was refused with nothing erased, and an image
> that could not boot was given up by itself in about two minutes. For
> `V1.1.4-250620` and `V1.1.6-240202` only the shell, `fwu_starter.sh` and the
> upload names were checked, under emulation and by reading.

The upgrade page of the stock web UI takes the same tarball and runs the same
`fwu.sh`. When `fwu.sh` exits 0, the stock firmware sets `sw_commit` to the
slot it has just written and reboots, so the new image boots committed: no
trial, and nothing brings the stock slot back. With v1.25.0 and earlier,
that is what the page does.

From v1.26.0, `fwu.sh` sees that the stock web page runs it: the `nv` is the
stock one and the image is at `/tmp/rtktmp` or `/tmp/img` plus six letters or
digits, the names that the three stock versions above have for an upload (on a
stick it was the first). It then:

- refuses, before anything is erased, unless `nv getenv`, the `env` partition
  and the `env2` partition all say that `sw_commit` is the running slot (the
  stock `nv` shows one copy, so the partitions are read as well; the first
  `sw_commit` of each counts, and their CRC is not checked);
- writes and reads back the other slot as usual;
- arms one trial of it (`nv setenv sw_tryactive`), cancelling it if the value
  does not read back (the log says if the cancel did not read back either);
- **exits 1 on purpose**, so that the stock firmware leaves `sw_commit` alone
  and reboots. The stock page shows its usual countdown either way: it reports
  neither a success nor a failure.

After the reboot:

1. Open the web UI of the new image **within five minutes** (the same address
   as before). On a stick that never ran this image, sign in with `admin` /
   `admin` and set a password; a password saved by an earlier install of this
   image is still the one to use.
2. The bar at the top must say **Trial boot**. Check the line, then press
   **Commit to this image**.
3. **Do not just close the browser.** Once something has reached the trial,
   the trial guard no longer ends it, and it stays up until the next reboot or
   power cycle, which goes back to the stock firmware.

**If the web page does not open, wait five minutes, then power-cycle the
stick.** It starts the stock firmware again. Waiting alone may not be enough: a
router or computer that only answers the stick (ARP, a ping) counts for the
guard as having reached it, and the trial then stays up without a usable page.

If nothing reaches it in 300 s, it goes back by itself ("The trial guard",
below). If there is **no** bar, the image was committed: the stock firmware is
not one that `fwu.sh` could tell apart.

What this way does not do:

- **Only `V1.0-220923`, `V1.1.4-250620` and `V1.1.6-240202` were read.**
  Another version may name the upload differently, and then the slot is
  committed as before.
- **A tarball of v1.25.0 or earlier commits.** The `fwu.sh` inside the tarball
  is the one that runs.
- **A 2.5 Gb/s host port, or one forced to 1 Gb/s, cannot be prepared here**
  (`HOST_SERDES`, `HOST_AUTONEG`), and the hint that `fwu.sh` prints is not
  shown on the page. Such a stick gets no link and goes back after five
  minutes. Use the shell.
- **A refusal is silent**: nothing is written and the stick reboots into the
  committed slot, normally the stock firmware you uploaded from. If a trial of
  the other slot had been armed from a shell and not yet booted, that reboot
  runs the trial once, with what the slot already holds. To see why it was
  refused, run the install from the shell.
- It takes no backup. Back up the flash first ("Backing up the whole flash").

## Putting one partition back from a whole-flash file

From v1.26.0, the web UI (System > Firmware, *Put a partition back from a
whole-flash file*) writes one firmware partition of a file made by *Download
whole flash* back to the stick: the way to get the stock firmware, or an older
image, again. **Not run on a stick yet**; host and qemu tested
(`test/fwu_slot_image_test.sh`, `test/fwu_slot_stock_test.sh`, the latter with
the stock `V1.0-220923` and `V1.1.4-250620` kernel and root filesystem).

You choose which partition of the file to take; it always goes to the
partition the stick is **not** running, whose content is lost. Only that kernel
and root filesystem are sent: the bootloader, both environment copies and the
config partition of the file are never written. The page cuts the pair out and
sends it as a tar of `uImage` and `rootfs`; `fwu_starter.sh --slot-image` then
runs the `fwu.sh` of the running image, so it is an ordinary write: the running
partition, the committed one (in either environment copy) and one with a trial
pending are refused, the board is checked, the root filesystem is written first
and the kernel last, and both are read back. Such a file has no release
checksums, so `nv imgcheck` also checks the uImage header and data CRC and the
squashfs superblock and length before anything is erased. The files inside the
root filesystem have no checksum of their own: a file damaged there is not
detected, and the trial is what shows it.

Nothing is armed or committed. Use **Try** afterwards. A trial of the **stock**
firmware does not come back at the next reboot: a stock firmware that boots
well writes `sw_commit` for its own partition. To start odi-oss again, from
the stock shell, `nv setenv sw_tryactive <the odi-oss partition>` and reboot,
while that partition has not been written since. If the partition you are
about to replace holds the only stock firmware on the stick, writing it leaves
the whole-flash file or a release tarball as the way back to stock.

## Trial-booting it

    nv setenv sw_tryactive <slot>
    reboot

This boots the slot **exactly once**, with the hardware watchdog armed.
U-Boot rewrites `sw_tryactive` back to "don't retry" and saves *before*
handing over, so the trial cannot loop.

**Check the laser on the trial.** The image switches the laser on only when
the laser driver chip reads back as the Semtech GN25L95 (id 0x6a) it is
tested with. On a stick with another laser driver it stays off and GPON
activation is refused, so the ONU never leaves O1 and the trial looks like a
dead line: `dmesg | grep 'odi_board: laser'` says which, and
`grep '^laser' /proc/odi_gpon/status` shows `laser on 0 ldd_id <id> unverified 0`.
`flash set ODI_LASER_UNVERIFIED 1` and a reboot override it (`docs/SETTINGS.md`);
do that only on a stick you know. Check this before you commit.

**What this catches, and what it does not.** A kernel that panics, hangs,
or never mounts a root filesystem stops kicking the watchdog, and the board
resets. A kernel that is alive keeps kicking it, but it also holds a
**userland deadline** (`docs/KERNEL.md`): unless rcS has confirmed within
120 s of uptime, the kernel forces the reset itself. So a boot whose
scripts hang reverts too. rcS confirms without looking at the network, so
a boot whose management path never comes up stays up; power-cycle it. For
development, `/etc/config/confirm-arp` (the IPv4 address to ARP) makes rcS confirm only
after an ARP reply from it, so an unreachable trial reverts by itself; never
leave it on a stick whose host may stop answering there (`nv commit`
refuses while it exists, `--force` overrides). Because U-Boot cleared `sw_tryactive` before
handing over, every one of those resets lands on the committed slot, with
nothing lost and nothing to do by hand. An image that confirms and then
cannot be reached is the trial guard's (below). What neither catches is an
image that is reachable and then misbehaves (answers ssh but not the
fibre, say): that stays up until you reboot or power-cycle it, which also
brings the committed image back -- as long as the trial has not been
committed ("Committing", below).

### The trial guard

A trial that boots, confirms and then cannot be reached satisfies every
watchdog rule, so on its own it would stay up until someone pulls the
power: a NIC that receives but no longer transmits does exactly that, and
the host only sees ARP go unanswered. `trial-guard.sh` (an `/etc/inittab`
`once` entry) closes the gap on a trial only:

- it arms when `/var/run/odi-slot` says the running slot is not committed
  and the next boot goes to another slot, so a reset returns to the
  committed one. It also arms when the running slot is known but `nv`
  could not read the environment (`uncommitted=` empty): that may be a
  trial, and a committed slot only boots again. Not on the boot after one
  it ended (`reason=wdt_client:trial`), so a stick whose environment stays
  unreadable resets once and then stays up. Never on a slot known to be
  committed, never with no running slot, never with
  `/etc/config/trial-guard.off`;
- it registers the `odi_wdt` client `trial` with a 300 s deadline and
  never pings it (`docs/SETTINGS.md`, "Watchdog rules"): unless it is
  released, the kernel resets the board 300 s later and the next boot is
  the committed slot, its ramlog saying `reason=wdt_client:trial`;
- it releases the client as soon as the management path is seen working
  in both directions: a TCP connection from a peer other than the stick
  itself that got past the handshake (an ssh login, the web UI, a metrics
  scrape), or a neighbour in `REACHABLE`, which only an answer to
  something the stick sent puts there. It also releases once the slot is
  committed (`nv commit` and `slot-state.sh` from the serial console): once
  the state says `uncommitted=0`, not when it stops being readable.

A frame arriving from the host does not count: it proves only that the
stick receives, and a stick that cannot transmit still receives every ARP
request. A host that never talks to the stick looks the same as a dead
path from inside, so such a trial reverts: nobody can have checked it, and
every way to commit it is a TCP session that disarms the guard first. 300 s
is about a minute of boot plus five metrics-scrape intervals, and leaves a
stranded trial back on the committed slot about six minutes after
power-on. `logread | grep trial-guard` or `dmesg | grep trial-guard`
shows what it decided.

**Never write `sw_commit` before this.** Making the trial slot permanent
before it has booted throws away the only free safety net there is.

A trial image can itself be re-tried as often as you like: from the
committed image, `nv setenv sw_tryactive <slot>` and `reboot` again. The
slot is not rewritten, so each boot tests the same image.

**Rebooting this image.** `reboot` shuts down and then resets the board
through the watchdog a third of a second later (`docs/KERNEL.md`). The
link drops about 4 s after the command, and on ISP1 the committed stock
image answered on port 80 again about 75 s after it, nearly all of that
U-Boot and the stock boot. `halt` and `poweroff` do not stop the stick
for good: it has no power switch, so both leave the watchdog armed and
hang, and the board resets about 42 s later. From a trial slot, every one of these lands on the
committed slot.

## Committing

**The update procedure ends with you committing the trial by hand**, from
the running trial image, once you have checked it yourself: logged in,
the ONU in O5 (`omcli state`), traffic flowing, whatever the change was
meant to do doing it.

    nv commit <slot>          # the running slot; nv refuses any other
    nv getenv sw_commit; nv fallback sw_commit     # both name the new slot
    slot-state.sh             # clears the login notice and gpon_uncommitted

`nv commit` (`docs/TOOLS.md`) writes `sw_commit` into the primary
environment copy, reads it back, then into the fallback copy, reads it
back, then reads both once more. It refuses a slot that is not the running
one or not `sw_active`, a trial queued since this boot (`sw_tryactive` other
than 2 in the primary copy; let it run, or `nv setenv sw_tryactive 2`), and
an environment with no valid copy; it never
writes `sw_active`, and it is safe to interrupt at every step. If one copy
is invalid (a write cut by a power loss) it writes that copy first, from
the new environment, and the valid one only after the first read back. A copy
that could not be read completely is not taken for an invalid one: nothing is
written. After a transient failure, run it again; while a copy stays
unreadable, `nv commit` (`--force` included) and every `nv setenv` stay refused
and `nv` has no way around it (the raw restore under "Restore" is for a
damaged environment, and may not help if the flash cannot be read). `nv setenv
sw_commit <slot>` is refused; with `--force` it writes only one copy and
skips the slot and trial checks of `nv commit`. When the fallback copy still names another slot,
`nv commit <running slot>` makes it agree: it writes only the copy that
differs.

The same two writes set `mupgrade_en=0`. The stock bootloader ships it as 1
and, after the boot countdown, listens on the host link for a firmware image
sent by multicast and writes it to flash without any authentication, so
anyone on the LAN side during a reboot could replace the firmware. Every
install of this image ends in `nv commit`, so every stick gets it turned off.
They also set `sw_tryactive=2`: the copy U-Boot did not save as it started
the trial still holds the value that armed it, which would start another
trial if U-Boot ever fell back to that copy.

**Know what committing costs.** Once committed, every reset boots this
image. An image that later crashes, hangs or fails to confirm -- next
boot, or next month -- resets into itself again, forever: nothing on the
stick sends it back to the other slot. The only way out is a boot that
gets far enough for you to log in and point `sw_commit` back, or the UART.
So commit only an image you have watched work.

After a successful commit, `nv commit` warns when the last check of the
slot it left behind (`nv slotcheck`, below, which `slot-state.sh` runs at
boot) failed:

    nv: commit 1: ...
    nv: WARNING: slot 0, the other slot, failed a partial check (/var/run/odi-slot): kernel: uImage data CRC does not match (incomplete or changed)
    nv: it would not boot as it is, so there is now no working slot to go back to.
    nv: Flash it again (fwu.sh) to have one. Check again with: nv slotcheck 0

It reads that result from the state file instead of the flash, and prints
it after its result line: the web UI gives `nv commit` 10 s and reads that
line first. The warning before you commit is the login banner (below).

### Checking the other slot

    nv slotcheck <slot>       # exit 0 passes, 1 fails, 2 could not check

reads that slot's kernel partition (`k0`/`k1`) and the first 96 bytes of
its rootfs partition (`r0`/`r1`) and checks what can be checked without
booting it:

- the kernel passes the uImage checks `bootm` makes on the magic, the
  header CRC and the CRC of the data, and its data size fits the partition
  (the whole kernel is read, up to 1.3 MB). The other header fields `bootm`
  looks at (OS, architecture, image type, compression) are not checked;
- the rootfs starts with a version 4.0 squashfs superblock whose block size
  matches its `block_log` (at most 1 MiB) and whose `bytes_used` fits the
  partition. The compressor is not checked: the stock firmware's LZMA
  rootfs passes as well as this image's xz one.

**This is a partial check, not proof that the slot boots.** It does not
decompress the kernel or read the root filesystem past its superblock, and
says nothing about what the image does once it runs. What it does catch is
a slot that cannot boot at all: a kernel erased or half-written by an
interrupted flash, kernel bytes that have changed, a rootfs partition with
no filesystem on it. A slot that fails it would not boot as it is.

### The reminders

Nothing commits a trial for you. So that an uncommitted image is never
mistaken for a committed one, `/etc/scripts/slot-state.sh` (an
`/etc/inittab` `once` entry) reads the environment at every boot and, while
`sw_commit` in either copy names another slot than the running one, says
so in three places:

- **the ssh login banner** (`/etc/motd`, printed by dropbear at every
  interactive login):

      *** TRIAL BOOT: running slot 1, which is not committed (sw_commit=0 in
      both copies). The next reboot returns to slot 0. Commit with: nv commit
      1 && slot-state.sh

  or `HALF COMMITTED` when only the fallback copy still names the other
  slot (a plain `nv setenv sw_commit` did that), naming which copy says
  what;
- **the exporter**: `gpon_uncommitted 1`, with `gpon_boot_slot` and
  `gpon_committed_slot{copy=...}` beside it (odi-sfp-exporter's
  `docs/METRICS.md`), from the state file `/var/run/odi-slot`
  (`docs/TOOLS.md`, "Slot state");
- **an alert**: `OdiUncommittedImage`, a warning once `gpon_uncommitted`
  has been 1 for 30 minutes (odi-sfp-exporter's `prometheus/alerts.yml`).

The same script runs `nv slotcheck` on the other slot, on a committed slot
too, after it has written the state file (`trial-guard.sh` waits only 60 s
for that file, and the check reads up to 1.3 MB of flash). The result goes
into the state file (`other_slot_check`), and a slot that fails gets a line
of its own in the banner and in syslog:

    *** OTHER SLOT BROKEN: slot 0 fails a partial check (kernel: uImage data
    CRC does not match (incomplete or changed)), so it would not boot as it
    is, and there is no working slot to go back to. Flash it again (fwu.sh)
    to have one. Check again with: nv slotcheck 0 && slot-state.sh

On a trial whose committed slot fails, the line says instead that the next
reboot boots it. A slot that could not be read at all gets `OTHER SLOT
UNCHECKED`; one that passes gets no line, since passing proves nothing more
than the check above. The result is from the last run: after flashing the
other slot, run `slot-state.sh` again.

The banner also names the development files that are present, on a
committed slot too: `/etc/config/confirm-arp` (with its address, or "no
address: has no effect" for an empty or invalid file) and
`/etc/config/breadcrumbs.on`.

The file is written at boot: after `nv commit`, run `slot-state.sh` (it is
on the ssh `PATH`) to clear the banner and the metric without a reboot.

## If it does not come up

> **In short.** A trial that fails is not damage. The stick is back on the
> image it ran before (the stock firmware, on a first install), and the
> image you wrote is still in its slot. Check the two usual causes first.
> One: nobody reached the trial within five minutes, because the computer
> was not in the stick's network
> (["Cannot reach the web UI"](guide/troubleshooting.md#cannot-reach-the-web-ui)).
> Two: the host port mode does not fit the router, so the router could not
> talk to the stick
> ([step 3 of the install](../README.md#install-from-the-stock-firmware)).
> Then start the trial again, as under "Trial-booting it": if `fwu.sh`
> ended without an error, the image does not have to be written again.
> The rest of this section is for finding out what a boot did when nobody
> could see it.

There is no serial console without opening the stick (the UART is on the
board, with no connector), so a trial that never answers on the network is
otherwise indistinguishable from one that never booted at all.

- **Turn on breadcrumbs before the trial, from the currently running
  stick**: `: > /etc/config/breadcrumbs.on`. `rcS` and `rcS.pon` then
  append one timestamped line per boot stage to `/etc/config/breadcrumbs` —
  config partition mounted, each SDK init step, network address assigned,
  `rcS` done, the watchdog registration, each PON step, PON steps done. That file lives on the config partition, which
  `fwu.sh` never writes, so it **survives the revert**: after a failed
  trial, read `/etc/config/breadcrumbs` from the old (now running again)
  image to see exactly how far the new one got. Leave it off for a first
  trial of a brand-new image if you would rather not add any write to the
  config partition until you have seen the image boot at all; turn it on
  for the next one.
- **Read the failed boot's console from DRAM.** The ramlog pages survive
  the watchdog reset (not a power cycle) and hold the first 4 KB and the
  last 4 KB of the failed boot's console, the last early-boot crumb it
  reached (`docs/KERNEL.md`, "Early crumbs"), and, with
  `print-fatal-signals=1`, the registers of any process that died of a
  signal.
  - **From the stock image**, which knows nothing of these pages: push
    `tools/memprobe` and read them back
    (`tools/memprobe/README.md`, `tools/memprobe/ramlog-read.sh`).
  - **From this image** (a committed slot of ours, or a later trial of
    ours): the kernel copied both pages before its own ramlog wrote
    anything, so

        cat /proc/odi_ramlog_prev          # decoded
        cat /proc/odi_ramlog_prev_raw > p  # 8192 raw bytes, page A then B

    The first line is this boot (`boot=N slot=S`), the second the previous
    one (`boot=N-1 slot=... build=... crumb=... reason=...`): check that
    slot and build id are the trial's before reading on. `reason=` is why
    it reset, as the kernel recorded it: `wdt_client:<name>`, `wdt_mem`,
    `wdt_cpu_rx`, `wdt_userland`, `reboot`, `halt`, `poweroff`, `panic`, `oops`, `power`
    (DRAM lost: a power cycle) or `unknown` (the pages survived, nothing
    recorded one: a hang the hardware watchdog caught). `docs/HACKING.md`,
    "Reading a boot you could not see", has the full table. It reaches one boot back
    only, and a boot of the stock image in between writes nothing, so the
    boot counter says which boot of ours it was.
- **Power-cycle the stick** if nothing else answers after a few minutes —
  see "What this catches" above for why that alone can be enough.
- If both slots end up unbootable, recovery needs the UART on the board
  (the stick opened, wires on the board: there is no connector); there is
  no other way in. This is the reason for every rule above, and the
  reason to never commit an image you have not actually watched come up.

## What answers what, once you are in

    omcli state              serial, device identity, ONU state, MIB sync
    omcli conn                the bridge connections omcid built
    omcli get sn                the same command shapes the stock CLI answers
    diag                       the switch/optics CLI, batched on stdin
    cat /var/log/omcid.log     every OMCI frame and driver call this boot
    cat /proc/odi_ramlog_prev  the previous boot of this image, from DRAM

`docs/ACCESS.md` covers getting in over ssh or the web UI, and moving
files on and off the stick.
