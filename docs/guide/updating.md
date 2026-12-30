# Updating, going back, and keeping your settings

This page is for a home user whose stick already runs odi-oss. It tells
you how to learn about a new release, how to install it without losing the
way back, what happens to your settings, and how to return to the release
you had or to the stock firmware. The first install is a different page:
[Getting started](getting-started.md).

Some words used on this page (the
[glossary](glossary.md#firmware-and-updates) has more):

- **Slot**: the stick holds two complete firmware images, in slot 0 and
  slot 1. The web UI calls a slot a "partition".
- **Trial boot**: starting an image once, as a test.
- **Commit**: making the image that runs now the one the stick starts
  every time. The web UI marks that slot "Committed".
- **Stock firmware**: the software the stick came with.

> [!WARNING]
> **Safety, in short.**
>
> - An update is always written to the slot that is **not** running, and
>   it starts as a **trial**. Until you commit, any reboot or power cycle
>   brings the old image back.
> - Commit only after you have seen the line work. Nothing on the stick
>   sends a committed image back by itself.
> - Never write both slots without testing in between.
> - After the first install, the slot that is not running holds the
>   **stock firmware**. A plain update writes over it. Read
>   ["Decide first"](#decide-first-keep-the-stock-firmware-or-not) before
>   your first update.
> - An update does not touch your settings, but take a
>   [backup](#back-up-first-and-restore) first anyway.

## Learn that a new release exists

- **The bar in the web UI.** When a newer release exists, a bar at the top
  of every page says "odi-oss vX.Y.Z is available. This stick runs ...".
  **What changed** opens the release notes, with a link to the release
  page. **Dismiss** hides the bar in that browser until a still newer release
  appears.
- **Who does the check.** Your browser does, not the stick. The browser
  asks GitHub for the list of releases, at most once a day, so it needs
  internet access when you open the page. The stick itself contacts
  nothing, and nothing is downloaded or installed for you.
- **To turn it off:** System > Firmware, under "New releases", press
  **Turn off**. The choice is kept on the stick, so it holds for every
  browser.
- **Without the bar:** the
  [releases page](https://github.com/AndreZiviani/odi-oss/releases) lists
  every release. System > Firmware shows what your stick runs, in the
  "Image" line of the partition marked "Running".

Only the latest release is supported ([`SECURITY.md`](../../SECURITY.md)).

## Before you update

1. **Read what changed.** Read the sections of
   [`CHANGELOG.md`](../../CHANGELOG.md) between your release and the new
   one. Some releases change what you see on the line.
2. **Take a settings backup** and keep it off the stick
   ([below](#back-up-first-and-restore)).
3. **Check that nothing is half done.** Open System > Firmware. One
   partition must show both "Running" and "Committed". If a bar at the top
   says **Trial boot**, finish that first: commit the image, or reboot to
   leave it.
4. **Pick a quiet moment.** The internet drops for about two minutes at
   each reboot, and you need to be at the web UI within five minutes of
   the trial.
5. **Download the image.** From the release page, take the file named
   after the version with `.tar` at the end (`v1.21.0.tar` for v1.21.0)
   and `SHA256SUMS`, and check the download
   ([FLASHING.md](../FLASHING.md#verifying-a-release)).
6. If the stick is in the [safe mode](troubleshooting.md#the-safe-mode),
   acknowledge it first ([FLASHING.md](../FLASHING.md#flashing)).

## What an update does to the two slots

The picture shows the two slots at each step. "Default" is what the web UI
calls "Committed": the slot the stick starts when nothing else is asked.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    s1["1. Before<br>Slot A: your release, running, default<br>Slot B: the other image"]
    s2["2. Written<br>Slot A: your release, running, default<br>Slot B: the new release, not started yet"]
    s3["3. Trial<br>Slot A: your release, still the default<br>Slot B: the new release, running once"]
    s4["4. Committed<br>Slot A: your old release, kept as the spare<br>Slot B: the new release, running, default"]
    s1 -- "write the new image to slot B" --> s2
    s2 -- "try slot B, then reboot" --> s3
    s3 -- "you commit" --> s4
    s3 -. "reboot, power cut, or nobody reaches it in five minutes" .-> s2
```

- Step 2 changes nothing you can notice: the stick keeps running your
  release.
- In step 3 the stick is on the new release, but one reboot away from the
  old one.
- Only the commit in step 4 makes the new release permanent. Your old
  release stays in slot A until the next update writes over it.

The idea is the same as for the first install; see
["Flash odi-oss safely"](getting-started.md#3-flash-odi-oss-safely) in the
getting started guide.

## Decide first: keep the stock firmware or not

Look at System > Firmware. The partition that is not running has a line
"Holds". After the first install it says "Stock firmware".

An update goes to the partition that is not running. So the **first**
update has two ways:

| | the plain way | the way that keeps the stock firmware |
|---|---|---|
| what is written over | the stock firmware | your current odi-oss release |
| what you can fall back to afterwards | your previous odi-oss release | the stock firmware |
| where you work | the web UI, or ssh | the command line of the stock firmware, as in the first install |
| described in | ["Update from the web UI"](#update-from-the-web-ui), ["Update by ssh"](#update-by-ssh) | ["Update and keep the stock firmware"](#update-and-keep-the-stock-firmware) |

What the stock firmware is good for later: to see whether a problem is in
odi-oss or on the line (a bug report asks "does the stock firmware work on
the same line"), and to hand the stick back as it came.

Once the stock firmware is written over, the stick cannot bring it back.
The only copy is then the backup of the whole flash you made before the
first install ([FLASHING.md](../FLASHING.md#backing-up-the-whole-flash)).
Check that you still have that file before you choose the plain way. **If
you are not sure, keep the stock firmware:** you can still choose the plain
way at any later update, but not the other way round.

When "Holds" says "odi-oss", the stock firmware is already gone and there
is nothing to decide: use the plain way.

## Update from the web UI

This is the plain way. The web UI warns you twice before it writes over a
stock firmware.

> [!NOTE]
> The page writes with the same tool as the command line, and its checks
> are tested by the project. A write started from this page on a real
> stick is not yet in the project's list of checked paths
> ([QUALIFICATION.md](../QUALIFICATION.md)), which names
> ["Update by ssh"](#update-by-ssh) as the proven way. Both are trial
> boots, so both keep the way back.

1. Open **System > Firmware**.
2. Under "Load a new image", choose the `.tar` file and press **Upload**.
   Wait until the page says the file was received. Uploading only puts the
   file in the stick's memory; nothing is written yet.
3. On the partition that is **not** running, press **Write the uploaded
   image here**, then **Write partition N** in the question that follows.
   If that partition holds the stock firmware, a second question asks
   whether to overwrite it: this is the choice from
   ["Decide first"](#decide-first-keep-the-stock-firmware-or-not).
4. Wait. Writing takes about eighty seconds. **Do not pull the power.**
   The page shows the progress and ends with "Partition N written and read
   back".
5. Press **Try partition N** and confirm. The partition is now armed for
   one start. Nothing has changed yet, and **Cancel the trial** takes it
   back.
6. Press **Reboot** (under "This image") and confirm. Keep the page open:
   it follows the reboot and opens the sign-in page when the stick
   answers.
7. **Sign in within five minutes.** The bar at the top says **Trial
   boot**. Go on with
   ["Updated, now what"](#updated-now-what-commit-or-go-back).

If the page refuses to write, it says why next to the button. The usual
reason is a trial that is not committed yet: the page never writes the
partition a failed trial would go back to.

## Update by ssh

The same steps from a command line. You need an SSH key on the stick
(System > Access; [ACCESS.md](../ACCESS.md#ssh-keys-the-way-to-do-it)).
The commands, with what each guards against, are in FLASHING.md:
["Before anything"](../FLASHING.md#before-anything),
["Flashing"](../FLASHING.md#flashing) and
["Trial-booting it"](../FLASHING.md#trial-booting-it). In short, with
`<version>` for the release and `<stick>` for the stick's address:

    scp -O <version>.tar root@<stick>:/tmp/     # on your computer
    ssh root@<stick>                            # then, on the stick:
    cat /proc/cmdline                           # root=31:5 is slot 0, root=31:7 is slot 1
    nv getenv sw_commit                         # must name that same slot
    cd /tmp && tar xf <version>.tar fwu.sh md5.txt
    ./fwu.sh <the other slot> <version>.tar
    rm /tmp/<version>.tar /tmp/fwu.sh /tmp/md5.txt
    nv setenv sw_tryactive <the other slot>
    reboot

- `fwu.sh` refuses to write the slot that is running and the slot the
  stick starts by default. It also refuses a stick whose flash partitions
  or memory size differ from the board this image is built for, and it
  checks the image before it erases anything. If it refuses, read its
  message; do not force it.
- `nv setenv sw_tryactive` is the trial: that slot starts once. Do not set
  anything else by hand.
- Log in again within five minutes, by ssh or in the web UI. The login
  text says "TRIAL BOOT" while the image is not committed.

The web UI also shows ready-made commands with your stick's address filled
in: System > Firmware, "Doing it from a shell instead".

## Update and keep the stock firmware

This way writes the new release over your current odi-oss, from the stock
firmware, so the stock firmware stays in its slot. It is the first install
done again.

1. **Start the stock firmware.** In System > Firmware, on the partition
   that holds the stock firmware, press **Try partition N**, confirm, then
   press **Reboot**. The stock firmware answers at the same address, with
   its own web page and its own login.
2. **Install as the first time.** Follow
   ["Install from the stock firmware"](../../README.md#install-from-the-stock-firmware)
   from its step 2: get the image, write it to the slot that is **not**
   running (the one that holds your old odi-oss), start it on trial.
3. **Sign in within five minutes**, check the line, and commit:
   ["Updated, now what"](#updated-now-what-commit-or-go-back).

What to know:

- `fwu.sh` never writes the slot that is running, nor the slot the stick
  starts by default. The stock firmware has been seen to make itself the
  default after it started this way
  ([README](../../README.md#going-back-and-updating)), which is what lets
  the write go ahead. If it did not, `fwu.sh` refuses and prints what to
  do; if it cannot read the default at all, it warns and goes on, so read
  the default yourself first, as step 4 of the README says. If its message
  is not clear to you, stop there: a reboot brings your odi-oss back, and
  you can ask in an [issue](https://github.com/AndreZiviani/odi-oss/issues).
- The stock firmware reads the same settings, so it uses the same serial
  number and the same addresses while it runs.
- There is no previous odi-oss release to go back to afterwards. The
  fallback is the stock firmware.

## Updated, now what: commit or go back

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    trial["The new release starts as a trial"] --> reach{"Can you open the web UI within five minutes?"}
    reach -- no --> auto["Do nothing. The stick restarts by itself into the image it ran before"]
    reach -- yes --> line{"Status tab: O5, the link check passes, and your router is online?"}
    line -- yes --> commit["Press Commit to this image"]
    commit --> done["The new release starts every time"]
    line -- "no, or not sure yet" --> bundle["Download diagnostics first, if you want help"]
    bundle --> reboot["Reboot or power cycle: the image you ran before starts again"]
    auto --> again["Find out why, then try again: the new image is still in its slot"]
    reboot --> again
```

**Check it.** Open the Status tab. The state should be O5 (Operation), the
headline should say "The line is up", the link check should pass all five
stages, and your router should be online. Also check whatever you updated
for. ["Check that it works"](getting-started.md#7-check-that-it-works) in
the getting started guide explains the Status page.

**It works: commit.** Press **Commit to this image** in the Trial boot
bar (the same is **Commit to partition N** under System > Firmware). By
ssh it is `nv commit <slot>` and then `slot-state.sh`
([FLASHING.md](../FLASHING.md#committing)). The bar goes away. From now on
every start is the new release.

**You are not sure yet.** You can stay on the trial as long as you like.
Remember that any reboot or power cut during that time brings the old
image back.

**It does not work: go back.** If you want help, first download the
diagnostics bundle (System > Logs & tools > **Download diagnostics**),
because a reboot empties the logs. Then reboot or power-cycle the stick.
It starts the image it ran before. Nothing is lost: the new release is
still in its slot, and you can try it again later.

**The stick went back by itself.** That is the safety net. Why it
happens, how to see the reason and how to try again is in
["After an update, the stick runs the previous image again"](troubleshooting.md#after-an-update-the-stick-runs-the-previous-image-again)
in the troubleshooting guide.

## What happens to your settings

- **An update keeps them.** The settings are stored apart from the two
  slots, and writing an image does not touch them. After the update the
  stick has the same serial number, line passwords, VLAN, addresses, web
  UI password and SSH keys.
- **Both slots read the same settings.** This is true for the stock
  firmware too.
- **Going back does not undo a setting.** A setting you change during a
  trial stays changed when the stick returns to the old image. The same
  holds when you go back to an older release on purpose.

The settings guide has the picture:
["Settings and firmware updates"](settings.md#settings-and-firmware-updates).

## Back up first, and restore

There are two different backups. Keep both, and keep them private: they
hold your line identity.

| backup | what it holds | made with | brings back |
|---|---|---|---|
| settings backup | every setting, the serial number and the line passwords | System > Backup & reset > **Download encrypted backup** | settings, on the same page under "Restore" |
| backup of the whole flash | both firmware slots and the settings, as they were | the command line, before the first install ([FLASHING.md](../FLASHING.md#backing-up-the-whole-flash)) | the only copy of the stock firmware once it is written over |

Before an update, take a fresh settings backup. It asks for a password;
write it down, because it is stored nowhere and the file cannot be read
without it. To restore, choose the file under "Restore", look at what
differs, and press **Write the differences**. What a backup leaves out,
and what a restore does not apply by itself, is in
["Backup, restore and reset"](settings.md#backup-restore-and-reset) in the
settings guide.

## Go back to the previous odi-oss release

After a plain update, the release you left is still in the other slot,
until the next update writes over it.

1. Open System > Firmware. The other partition says "Holds: odi-oss".
2. Press **Try partition N**, confirm, then press **Reboot**.
3. Sign in within five minutes and check the line.
4. To stay on it, press **Commit to this image**. Without a commit, the
   next reboot returns to the newer release.

Your settings stay as they are now; going back does not roll them back.
Only the latest release is supported, so say in an
[issue](https://github.com/AndreZiviani/odi-oss/issues) what made you go
back.

## Go back to the stock firmware

Which way you have depends on where the stock firmware is:

| where you are | how to go back |
|---|---|
| on the trial of your first install, not committed | reboot or power-cycle the stick |
| committed, and System > Firmware shows "Stock firmware" on the other partition | press **Try partition N** on it, confirm, then **Reboot** |
| the stock firmware was written over by an update | only from your backup of the whole flash, by hand |

- **You may stay on the stock firmware.** The stock firmware has been
  seen to make itself the default after it started this way, though not
  on every start of every stick. If it did, the next reboot stays on the
  stock firmware; if not, it returns to odi-oss. Either way odi-oss is
  still in its slot. To return to it from the stock firmware, start it on
  trial from the stock command line and commit it again, as in steps 5
  to 7 of
  ["Install from the stock firmware"](../../README.md#install-from-the-stock-firmware).
- **The settings are shared.** The stock firmware uses the same serial
  number and the same address.
- **From the backup of the whole flash.** Writing a saved slot back is a
  manual procedure on the command line, and the project has not run it as
  a whole. Read
  ["Backing up the whole flash"](../FLASHING.md#backing-up-the-whole-flash)
  in FLASHING.md, under "Restore", before you rely on it, and never write
  the slot you are running from.

The reference is
["Going back, and updating"](../../README.md#going-back-and-updating) in
the README.

## Pre-release (beta) builds

A **pre-release** is a build published for testing before a final
release. Its name has an ending after the version, such as
`v1.22.0-beta.1`, and the release page marks it "Pre-release". A final
release has only the three numbers, such as `v1.21.0`.

- **When to use one:** when you are asked in an issue to test a fix on
  your line, or when you want to help test what comes next.
- **When not to:** when the latest final release works for you. Stay on
  it: only the latest release is supported.
- **How to install one:** exactly as any update: the slot that is not
  running, a trial, and a commit only after you saw it work.
- **What the bar offers:** a stick on a final release is told about final
  releases only. A stick on a pre-release is also told about newer
  pre-releases, and about the final release when it is out.
- **Report what you see**, working or not, in the issue that asked for
  the test. Attach the
  [diagnostics bundle](troubleshooting.md#asking-for-help) when something
  is wrong.

## Where to go next

The other guides:

- [Getting started](getting-started.md): the first install and the first
  check of the line.
- [Settings, explained](settings.md): what each group of settings is for,
  with backup, restore and reset.
- [When something does not work](troubleshooting.md): by what you see,
  including a trial that went back.
- [Glossary](glossary.md): the words, each in one or two sentences.

The reference:

- [FLASHING.md](../FLASHING.md): verifying a release, every flashing
  step, the trial boot, committing, and recovery.
- ["Going back, and updating"](../../README.md#going-back-and-updating) in
  the README: the ways back, in one table.
- [SETTINGS.md](../SETTINGS.md#web-ui-controls): what each button of the
  web UI does on the stick.
- [BOOT.md](../BOOT.md): what the stick does while it starts.
- [ACCESS.md](../ACCESS.md): ssh keys and copying files.
