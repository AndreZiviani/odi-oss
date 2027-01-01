# The diagnostics bundle

> **In short.** The diagnostics bundle is one file the stick makes, with
> its logs and the state of the line. This page is for anyone who reports
> a problem: it says how to make the bundle, what is in it and what it
> hides. Make it while the problem is there and before any reboot, and
> look it over before you post it. In plain words:
> [Asking for help](guide/troubleshooting.md#asking-for-help) in the
> troubleshooting guide, which also says what to do when the
> [download is slow](guide/troubleshooting.md#the-page-says-not-live-or-the-diagnostics-download-is-slow).

A short guide for users. The full reference, file by file, is in
[`TOOLS.md`](TOOLS.md), section "`diag-bundle.sh` -- the diagnostics bundle".

## What it is, and why to attach it

The bundle is one `.tar.gz` file made by the stick. It holds the logs, the
state of the GPON link and OMCI, the optics, and the settings.

It shows the maintainer what the OLT asked for and what the stick did.
Most reports cannot be diagnosed without it, so the first reply to a report
without a bundle will ask for it. Attach it to the issue when you open it.

## How to make it

Make it while the problem is there.

**Web UI:** System > Logs & tools > "Download diagnostics".

**ssh**, if the button fails (on v1.21.0 and earlier it can time out,
[#641](https://github.com/AndreZiviani/odi-oss/issues/641)):

    ssh root@192.168.1.1 /etc/scripts/diag-bundle.sh
    scp -O root@192.168.1.1:/tmp/odi-diag.tar.gz .

`192.168.1.1` is the default address. Use yours if you changed it.

Make it **before** you reboot or power-cycle the stick. Most logs live in RAM
and a reboot empties them. After a reboot the bundle still holds the kernel
log of the previous boot. A power-cycle wipes that too
([`KERNEL.md`](KERNEL.md), "The previous boot, from our own image"). The
exception is a crash (a watchdog reset, a panic or an oops): its log is also
saved on flash and stays in the bundle.

## What to say beside it

The bundle cannot know everything. The bug report form asks for the rest,
and the `README.md` inside the bundle lists the same things:

- **What happened**: what you did, what you expected, what you saw, and
  since when.
- **The firmware version**: the output of `cat /etc/version`, or the "Image"
  line of the running partition in the web UI (System > Firmware). The
  bundle has it too (`version.txt`, `odi-build.txt`), so this is only for
  reading the issue without opening the file.
- **Your ISP, the line type (GPON), and the OLT vendor if you know it.** The
  bundle cannot be relied on to show them, and what an OLT asks of the
  stick differs from one vendor to the next. It is fine not to know the
  OLT.
- **Anything else**: the router or media converter behind the stick and how
  it connects (VLAN, PPPoE or DHCP), what you changed, workarounds you
  tried, and whether the stock firmware works on the same line.

## What is inside

| Where | What |
|---|---|
| `README.md`, `SUMMARY.txt`, `MANIFEST.txt` (top) | `README.md`: what the bundle is and which file answers which question. `SUMMARY.txt`: one screen of the main facts. `MANIFEST.txt`: every step, whether it worked, and its size. |
| `log/`, `syslog.txt`, `dmesg.txt` | The end of each log file in `/var/log` (up to 256 KB each, 1 MB in all), the system log, the kernel log. |
| `ramlog_prev.txt` | The kernel log of the previous boot, and why that boot ended. |
| `crash_log.txt` | The log of a crash, kept across reboots and power cycles: the first one of the last series of crashes. Only there if one was saved. |
| `uptime.txt`, `meminfo.txt`, `rss.txt`, `df.txt`, `ps.txt`, `mounts.txt`, `cmdline.txt` | System state: uptime, memory, memory per process, disk, processes, mounts, kernel command line. |
| `odi-build.txt`, `version.txt`, `nv.txt`, `odi_wdt_*.txt` | The image version, the boot slots and the environment variables of both copies, the watchdog state. |
| `host-link.txt` | The link to your router: host port mode, lane state, and in Fiber 1G what the router advertised. |
| `mtd.txt`, `cpuinfo.txt`, `board-regs.txt`, `board-files.txt` | The board: flash partitions, CPU, how the pins are set up, and which stock laser calibration files are on the stick (names only, never their contents). |
| `metrics.txt` | One scrape of the exporter. |
| `config/` | Copies of the config store: `lastgood.xml`, `lastgood_hs.xml`, `odi.conf`. Secrets are removed (see below). |
| `pon/` | The GPON and OMCI state: ONU state, alarms, PLOAM, counters, flows, what omcid holds and programmed (`omcli_*.txt`), the MIB classes, and the last OMCI frames (`omci.pcap`). |
| `module/` | The optics module read over I2C: its identification EEPROM, the DDM readings, the laser driver. |

Per-file detail: [`TOOLS.md`](TOOLS.md), section "`diag-bundle.sh` -- the
diagnostics bundle".

## What is removed or masked

By default (the web UI always does this):

- **Passwords, keys and secrets** in the config copies read `REDACTED`. The
  same values are also scrubbed from every other file, as text and as hex.
- **The web UI password is never collected.** Neither are `confd.auth`, the
  dropbear keys or `/etc/passwd`.
- **The serial number (`GPON_SN`), the board serial (`HW_SERIAL_NO` in
  `lastgood_hs.xml`), the MACs (`ELAN_MAC_ADDR`, `WLAN_MAC_ADDR`, every
  interface), the LOID, the module serial and phone numbers** are replaced by
  `MASKED`, in every file, with no part of the value kept. A board serial that
  is still the factory default (`000000000002`) is not a serial and is left as
  it is. In the files under `module/` the bytes are blanked (`XX`) instead:
  the module serial (A0h bytes 68-83), the module date code (bytes 84-91) and
  the check byte that covers both (95) always, and any of the values above
  wherever they appear in a dump, in `a0.txt`, `a2.txt` or the page files.
- **The `OUI` settings** (`OUI`, `RTK_DEVID_OUI`: a MAC vendor prefix) read
  `MASKED` in the config copies. The value is too short to search for in the
  other files.
- **A MAC setting that holds more than one MAC** (the stock store writes 16
  bytes for an `EPON_LLID_TBL` `macAddr`) is masked as a whole, and so is each
  whole MAC inside it wherever else it appears.
- **SSH key fingerprints**, which the SSH server logs at every key login,
  read `SHA256:MASKED` (`md5 MASKED` and `sha1!! MASKED` for the older forms).
- **The OMCI frame capture** (`pon/omci.pcap`) is left out if a secret or an
  identity value shows in it.
- **The PLOAM bodies** that carry a password, a key or the serial number are
  left out.
- **OMCI classes that carry credentials** (SIP user data, authentication
  methods, the TR-069 server) are not collected at all.

If the stick has phone lines on and cannot list their credentials, the logs
and the OMCI capture are left out, and `MANIFEST.txt` and `README.md` say so.

**What is NOT masked:** everything else. IP addresses, VLAN IDs, names and
text in the logs and in the settings, including values you typed yourself.
Also not masked are the ONU-ID and the Alloc-IDs the ISP gave the line, the
ranging delay (which depends on the fibre length) and the traffic counters.
They are often needed to find a problem, but an ISP could use them to tell
which line a public bundle came from. The A2h dumps under `module/` hold the
module calibration, which likely differs from one module to the next.
**Look the bundle over before you post it in a public issue.**

`diag-bundle.sh --full` keeps the serial number, the board serial, the MACs,
the LOID, the module serial and date code, the `OUI` settings and the SSH key fingerprints. It is only for sending the bundle privately. Passwords are still removed. The web
UI never uses `--full`.

## Reading it yourself

1. Open `SUMMARY.txt` first. It gives the image, the uptime, the ONU state
   and when it last changed, how often it left O5 and why, the alarms, the
   optics, the host link, and every step that failed. `LIGHT BUT NO FRAME
   SYNC` on the `LOS / LOF` line means the stick saw light but could not read
   the signal of the OLT in it. The time adds up every such spell since
   boot. Check the rx power on the `optics` line first, then attach the
   bundle to a report. The `host link` line
   says whether the stick gets a signal from the router and, in Fiber 1G,
   which duplex and pause the router offered. If it says negotiation is not
   complete, check the auto-negotiation setting of the router port. It does
   not say whether traffic passes. `omci frames` says whether management frames of the OLT
   reach the stick (`NONE RECEIVED` when not) and whether the stick loses what it receives
   (`LOST IN THE STICK`). `downstream` says `PACKETS LOST` when the stick
   dropped packets from the fibre, and `upstream` says whether a rate limit is
   set on the upload. `chip fixes` reads `WANTED` when the chip asks for
   corrections this firmware does not apply: say so in the report. A line that
   reads `not read` tells nothing. A fact missing from the bundle reads
   `not in bundle`, and a step that failed reads `unread`. Neither means
   "all clear".
2. Use the table in `README.md` to find the file for your question.
3. `diag-summary.sh` also runs on a PC against an unpacked bundle:

        tar -xzf odi-diag.tar.gz
        sh diag-summary.sh odi-diag

   Get the script from `rootfs/skeleton/etc/scripts/diag-summary.sh` in this
   repository.
