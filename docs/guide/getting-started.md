# Getting started: from a stick to working internet

This page is for a home user who has a supported GPON stick and wants to use
it with odi-oss in place of the ISP's modem. It explains the ideas in plain
words and tells you what to do, in order. The exact commands are in the
reference pages, and each step links to the right one.

The picture shows the whole way, with the step of this page that covers
each part:

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    need["1. Collect what you need"] --> reach["2. Reach the stick"]
    reach --> flash["3. Back up, write odi-oss to the spare slot, trial boot"]
    flash --> login["4. Sign in, set a password, setup wizard"]
    login --> ident["5. Line identity"]
    ident --> vlan["6. VLAN choice"]
    vlan --> check{"7. Does the Status page show O5 and a working line?"}
    check -- yes --> commit["Commit, then download a settings backup"]
    check -- no --> help["Table in step 7, then step 8: diagnostics bundle and an issue"]
```

Some words used on this page (the [glossary](glossary.md) has more):

- **GPON**: a kind of fibre line to the home, and the kind this firmware
  speaks.
- **Stick**: the small GPON module that plugs into an SFP port and takes the
  fibre. An SFP port is the slot for such modules on a router, a switch or
  a media converter.
- **Host port**: the stick's electrical side, the one that faces that slot.
- **ONT** (or ONU): the device at your end of the fibre. The ISP's modem is
  one. With odi-oss, the stick is one.
- **OLT**: the ISP's equipment at the other end of the fibre. It decides
  whether your stick may join the line.
- **Stock firmware**: the software the stick came with.
- **Web UI**: the pages the stick serves to your browser.
- **O5**: the state in which the stick is registered with the OLT. The web
  UI shows the state, and [step 7](#7-check-that-it-works) explains it.
- **OMCI**: the channel the OLT uses to configure the stick. It is how the
  OLT sets up your services.
- **PPPoE** and **DHCP**: the two usual ways a router logs in to an ISP.
  PPPoE uses a user name and password; DHCP needs none.

> [!WARNING]
> **Safety, in short.**
>
> - **What protects you.** The stick holds two firmware images, in two
>   **slots**. You only ever write the slot that is not running, so the
>   working firmware stays where it is. A new image starts as a **trial**:
>   if it does not start, or you cannot reach it within about five minutes,
>   the stick goes back to the old firmware by itself. Until you **commit**
>   the new image, any reboot or power cycle also goes back.
> - **What can still go wrong.** If both slots end up without a firmware
>   that starts, the only way in is the serial port on the board inside the
>   stick. It has no connector, and you have to open the stick to get to
>   it. This is why you never write both slots without
>   testing in between, and never commit an image you have not seen working.
>   An image for the wrong board may not start at all: check the list of
>   boards first.
> - **What no firmware can bring back.** The settings area holds the
>   identity your line uses. Back it up before you start, and keep the copy
>   private.
> - **Going back to the stock firmware.** Before you commit: reboot, and you
>   are back. After you commit: the stock firmware is still in the other
>   slot and you can start it again from System > Firmware. The stick may
>   then stay on the stock firmware: the stock firmware has been seen to
>   mark itself as the default after such a start, though not on every
>   stick. After your first
>   *update* of odi-oss, the stock firmware is usually no longer on the
>   stick, and your backup is the only copy.
>   See ["Going back, and updating"](../../README.md#going-back-and-updating).
> - Do not do this on your only internet connection without a way back, for
>   example the ISP's modem kept at hand.

## 1. What you need

1. **A supported stick.** odi-oss is written for the ODI DFP-34X-2C2. Users
   report it working on a few close relatives. Any other stick is untested
   and should not be flashed. The list, with what each board needs, is in
   ["Supported hardware"](../../README.md#supported-hardware); the full detail
   is in [QUALIFICATION.md](../QUALIFICATION.md).

2. **A place to plug it in.** One of:

   - a router with an SFP port. This is where the stick will stay;
   - a switch with an SFP port;
   - a media converter (a small box with one SFP port and one Ethernet
     port).

   By default the stick talks to that port at 1 Gb/s with auto-negotiation.
   A port that only runs at 2.5 Gb/s, or a port forced to 1 Gb/s, needs one
   setting first. On some boards it must be set before the first start of
   odi-oss: read the "what it needs" column for your board in
   ["Supported hardware"](../../README.md#supported-hardware).

3. **The details of the ONT the stick replaces.** The OLT lets a device on
   the line only when it shows the identity the ISP expects. Collect these
   from the ISP's modem (its label and its status pages) or from the ISP:

   | detail | needed | what it is |
   |---|---|---|
   | Serial number | always | four letters and eight hex digits, such as `ABCD0123ABCD`. Some modem labels show it as 16 hex digits; the setup accepts both |
   | PLOAM password | on some lines | a short password sent to the OLT while the stick registers. Many ISPs do not use one |
   | LOID and LOID password | on some lines | another name and password. Only some ISPs use them |
   | Hardware version, software version, vendor id, model | on some lines | some OLTs give service only to a device that reports the values they expect |
   | VLAN ID | on some lines | a number from 1 to 4094 that marks your internet traffic. See [step 6](#6-vlan-basics) and the [VLAN guide](vlans.md) |

   Also note how your router logs in to the ISP today (PPPoE with a user
   name and password, or DHCP). That does not change.

   If the stick already works on your line with the stock firmware, the
   identity is already stored on it. odi-oss reads the same stored settings,
   so you may not have to type anything.

4. **A computer with a browser**, and for the first install a command line
   with `telnet` and `nc` (netcat). The stock firmware has no `scp`, so
   you type the commands over telnet, and the backup and the image travel
   with `nc` (see [step 3](#3-flash-odi-oss-safely)).

## 2. Reach the stick

The stick has its own small management address. It answers only on the side
of the SFP port (your router, switch or media converter). Nothing on the
fibre side can reach it.

- **Address:** the one stored on the stick. On a stick nobody changed it is
  `192.168.1.1`, with the netmask `255.255.255.0`. odi-oss and the stock
  firmware use the same stored address.
- **Web UI:** `http://192.168.1.1/` in a browser.
- **Login of odi-oss:** user `admin`, password `admin`, on a stick that
  never had a password set. You must change it at the first login
  ([step 4](#4-first-login-and-the-setup-wizard)).
- **Before odi-oss is installed,** the stock firmware answers at the same
  address, with its own web page and its own login. Its command line is
  on telnet: `telnet 192.168.1.1`, with the login of the stock firmware
  (`admin` / `admin` unless someone changed it). The first install is
  done there ([step 3](#3-flash-odi-oss-safely)). Some stock firmwares
  accept only the first telnet connection after a boot, so keep that
  window open until the flash is done
  ([FLASHING.md](../FLASHING.md#flashing)).

Two ways to connect:

- **Directly.** Put the stick in a switch or a media converter and connect
  your computer to it. Give the computer a fixed address in the same
  network, for example `192.168.1.10` with the netmask `255.255.255.0`.
- **Through the router.** With the stick in the router's SFP port, the
  router needs an address of its own in the stick's network on that port
  (for example `192.168.1.2`), and usually a NAT rule for it. How to do
  this depends on the router, so look in its manual for "access the modem"
  or a similar title.

The picture shows both ways, with the example addresses from above:

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TB
    subgraph direct["Directly"]
        direction LR
        pc1["Computer<br>192.168.1.10"] --- box["Switch or<br>media converter"] --- st1["Stick<br>192.168.1.1"]
    end
    subgraph via["Through the router"]
        direction LR
        pc2["Computer on<br>the home network"] --- rt["Router, 192.168.1.2<br>on its SFP port"] --- st2["Stick<br>192.168.1.1"]
    end
    direct ~~~ via
```

### When your home network uses the same addresses

Many home networks also use `192.168.1.x`. A router cannot have the same
network on both sides, so it cannot reach the stick that way. You have two
choices:

- **Change the stick's address.** Connect directly, as above, with the
  computer taken off the home network (Wi-Fi off). Once odi-oss runs, open
  Config > Network, change "Management IP" and save. The change is a trial:
  the page counts down 90 seconds and shows the new address. Open the new
  address and press **Keep** there. If you do not, the stick goes back to
  the old address by itself, so a typing mistake cannot lock you out. Your
  computer needs an address in the new network to do this. The settings
  guide has more under ["Reach the stick"](settings.md#reach-the-stick), and
  the detail is in [SETTINGS.md](../SETTINGS.md#management-address-trial).
- **Or change your home network** to other addresses in the router, for
  example `192.168.10.x`.

If the page still does not open, see
["Cannot reach the web UI"](troubleshooting.md#cannot-reach-the-web-ui) in
the troubleshooting guide.

## 3. Flash odi-oss safely

"Flashing" means writing a firmware image into the stick's memory. Read the
idea here, then follow the exact steps in the reference.

**The idea:**

- The stick has **two slots**. Each can hold one complete firmware. One of
  them is running; the other is spare. The web UI calls a slot a
  "partition".
- You write odi-oss into the **spare** slot. The running firmware is not
  touched. The tool that writes (`fwu.sh`) refuses to write the slot that
  is running, and checks the image before it erases anything.
- You then ask the stick to start the new slot **once**. This is the
  **trial boot**.
- The trial goes back to the old firmware by itself when the new image does
  not start, hangs, or cannot be reached from your side for about five
  minutes. Any reboot or power cycle during the trial also goes back.
- When you have seen it work, you **commit**: the new image becomes the one
  the stick starts every time. This is the only step that removes the
  automatic way back, and only you can do it.
- Your settings are kept in a separate area that both slots share. Flashing
  does not erase them. A setting you change during a trial stays changed
  when the stick goes back.

The picture shows the same idea as a path: the only way to stay on the new
image is to see it work and commit it.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    run["The old firmware runs in one slot"] --> write["Write odi-oss to the spare slot"]
    write --> trial["Trial boot: the new slot starts once"]
    trial --> up{"Does it start, and can you reach it within about five minutes?"}
    up -- "no: it goes back by itself" --> back["The stick starts the old firmware again"]
    up -- yes --> line{"Does the line work? See step 7"}
    line -- yes --> commit["Commit: odi-oss starts every time"]
    line -- "no: reboot or power cycle" --> back
```

**The rules:**

- Never write both slots without testing in between.
- Never commit before you have checked the line
  ([step 7](#7-check-that-it-works)).
- Do not pull the power while the image is being written. If it happens,
  the slot you were writing will not start, but the running one still does:
  write it again.

**The steps, in short:**

1. Back up the stick's flash, every partition, and keep the files
   private. The settings area (the partition named `config`) holds your
   line identity in clear text, and no firmware can rebuild it. Your copy
   of the two slots is the only copy of the stock firmware once an update
   writes over it.
   ([FLASHING.md](../FLASHING.md#backing-up-the-whole-flash))
2. Download the image from the
   [releases page](https://github.com/AndreZiviani/odi-oss/releases): the
   file named after the version with `.tar` at the end (`v1.21.0.tar` for
   v1.21.0), and `SHA256SUMS` to check it with.
   ([FLASHING.md](../FLASHING.md#verifying-a-release))
3. If your host port needs a special mode (a 2.5 Gb/s port, or a port
   forced to 1 Gb/s), set it now, before the first start of odi-oss.
   Otherwise the trial starts, your router cannot talk to it, and the
   stick goes back after five minutes. This is step 3 of
   ["Install from the stock firmware"](../../README.md#install-from-the-stock-firmware).
4. Write the image, in this order
   ([FLASHING.md](../FLASHING.md#before-anything), then
   [the flashing step](../FLASHING.md#flashing)):

   - find out which slot is running;
   - check that it is also the slot the stick boots by default;
   - copy the image to the stick;
   - write it to the other slot.
5. Start the trial boot. ([FLASHING.md](../FLASHING.md#trial-booting-it))
6. Open the web UI **within five minutes**, or the stick goes back to the
   old firmware. Then go on with step 4 of this page.

The first install is the most technical part: it is done from the command
line of the stock firmware. The whole sequence, with every command, is in
["Install from the stock firmware"](../../README.md#install-from-the-stock-firmware).
Read [FLASHING.md](../FLASHING.md) once before you start.

**About the upgrade page of the stock firmware.** It takes the same file, but
keep to the command line for now. With v1.24.0 and earlier (and the v1.25.0
betas up to beta.5) it makes the new image permanent at once, with no trial.
From v1.25.0 it is meant to start
a trial, **but this has not run on a stick yet**. If you use it anyway: open
the web page of odi-oss within five minutes, check that the bar says **Trial
boot**, and press **Commit to this image** once the line works. If you close
the browser without that, the next reboot goes back to the stock firmware. If
the page does not open, wait five minutes and power-cycle the stick. The limits
are in
["From the stock web page"](../FLASHING.md#from-the-stock-web-page).

If the trial does not come up, wait a few minutes and then power-cycle the
stick: it starts the old firmware again. See
[FLASHING.md](../FLASHING.md#if-it-does-not-come-up). Why a trial goes
back, and how to try it again, is in
["After an update, the stick runs the previous image again"](troubleshooting.md#after-an-update-the-stick-runs-the-previous-image-again)
in the troubleshooting guide.

## 4. First login and the setup wizard

1. Open `http://192.168.1.1/` (or your stick's address). Sign in with
   `admin` / `admin`.
2. **Set your own password.** While the stick still uses the built-in
   password, the page shows only "Sign-in for this page" and nothing else.
   Type a new password twice and press **Save password**, then sign in
   again. Everyone on your side of the stick can reach this page, so do not
   skip it. If the stick already had a password stored, that one is still
   valid and this step does not appear.
3. Look at the top of the page. During a trial you see a bar that says
   **Trial boot**, with the button **Commit to this image**. Do not press
   it yet.
4. **The setup wizard** opens by itself when the stick sees light on the
   fibre but is not registered yet. You can also open it with the **Setup**
   button at the top. It has four steps:

   | step | what it asks |
   |---|---|
   | Admin access | optionally, an SSH public key. Leave it empty if you do not use ssh |
   | Your ISP login | the serial number, the PLOAM password, and the LOID if your ISP gave you one ([step 5](#5-enter-the-line-identity)) |
   | VLAN | who tags the VLAN ([step 6](#6-vlan-basics)) |
   | Review and apply | shows what will change. Nothing is written until you apply |

   After you apply, the wizard shows the line registering.

Every step has the button **Skip, I'll use Config**. The same settings are
under the Config tab at any time; the [settings guide](settings.md) is a
map of that tab.

If the stick was already set up for your line, it registers by itself, the
wizard does not open, and you can go straight to
[step 7](#7-check-that-it-works).

The four tabs of the web UI are **Status** (what the line is doing),
**Config** (the settings), **OMCI** (what the OLT set up on the stick) and
**System** (firmware, password, backup, logs).

## 5. Enter the line identity

In the wizard's "Your ISP login" step, or under Config > Line:

- **Serial number.** Type the serial number of the ISP's ONT. A field that
  is already filled in shows what the stick holds now; leave it unless it
  is wrong. With a wrong serial number the stick stays off the line.
- **PLOAM password (optional).** Leave it empty if your ISP does not use
  one. It can be 1 to 10 characters, or 20 hex digits.
- **LOID and LOID password.** Open "My ISP gave me a LOID" only if you have
  them. Leave both empty otherwise.

Applying a change to any of these makes the stick register again with the
OLT. The internet drops for that time: about ten seconds, then as long as
the OLT takes, typically under a minute. On a line that works, change the
login under Config > Line instead: the page tries it first and goes back by
itself if the line does not come up. The settings guide says more about
these fields under ["Join the line"](settings.md#join-the-line).

**When the OLT also checks versions.** Some OLTs give service only to a
device that reports the hardware version, software version, vendor id or
model they expect. These are under Config > ONU identity. The values you
type there are sent to the OLT only after you press **Report the stored
identity** at the top of that page. Until then the stick reports its own
defaults. Try without them first, and fill them in only if the stick
registers but gets no service
([step 7](#7-check-that-it-works)). The settings guide explains the switch
under ["Tell the OLT what the stick is"](settings.md#tell-the-olt-what-the-stick-is),
and the detail is in
[SETTINGS.md](../SETTINGS.md#the-olt-identity-keys-and-their-switch).

## 6. VLAN basics

A **VLAN tag** is a small number added to each packet. Some ISPs carry the
internet service in one VLAN, so every packet you send must have the right
number. Someone has to add it. The wizard's VLAN step asks who:

| choice | what happens | choose it when |
|---|---|---|
| **Let the OLT decide** | the stick follows the VLAN rule the OLT sends it | your ISP did not give you a VLAN. This fits most lines, and it is what a stick with no VLAN setting does |
| **My router tags the VLAN** | the stick adds and removes nothing | your router's WAN settings already have a VLAN ID |
| **The stick tags it** | the stick adds the VLAN ID you type, and your router sends plain packets | your ISP gave you a VLAN ID and your router has none set |

Notes:

- Only one device should add the tag: the stick or the router, not both.
- With "The stick tags it" you also type a priority. Use 0 unless your ISP
  says otherwise.
- A VLAN change is applied at once and the stick stays registered. But with
  the wrong choice the service stops even though the stick is still
  registered, so check the line after you change it.

The same settings are under Config > VLAN. The [VLAN guide](vlans.md)
explains each choice with a picture, and
["Which one does my line need"](vlans.md#which-one-does-my-line-need) there
helps you pick. The full rules, and what the stick does with the more
unusual OLT rules, are in
[SETTINGS.md](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does).

## 7. Check that it works

Open the **Status** tab and look at **Registration**.

The stick climbs a ladder of states, O1 to O5, each time it joins the line:

| state | name | meaning |
|---|---|---|
| O1 | Initial | not started on the line yet |
| O2, O3 | Standby, Serial number | the stick hears the OLT and offers its serial number |
| O4 | Ranging | the OLT accepted the serial number and measures the distance |
| **O5** | **Operation** | **registered. This is the goal** |
| O7 | Emergency stop | the OLT disabled this device |

The names are those of the GPON standard. For O5 the web UI says "In
service" in the drawing of the stick on the Status page. The
[glossary](glossary.md#joining-the-line) has all seven states.

At the top of the Status page a headline and a sentence say where the line
stands, and, when the stick can tell, an *On your router* line says which VLAN to set. Under the ladder,
the **link check** goes through five stages:

| stage | passes when |
|---|---|
| Light | the stick receives light on the fibre |
| Registered | the stick is in O5 |
| OMCI with the OLT | the OLT has started to configure the stick |
| Services set up | the OLT has set up at least one service |
| Traffic | data crosses the fibre port |

When all five pass, the headline says "The line is up". Now check your
router: it should log in to the ISP as it did before (PPPoE or DHCP) and the
internet should work.

What the common results mean:

| what you see | what it usually means | what to do |
|---|---|---|
| Light fails | no usable light on the fibre | check the connector, that the fibre is in the right port, and that it is clean; **Watch live** on the Receive meter shows the level once a second |
| Stays in O1 although there is light | the stick may have kept its laser off because it does not know the laser chip | see "Check the laser on the trial" in [FLASHING.md](../FLASHING.md#trial-booting-it) |
| Stays in O2 or O3 | the OLT does not know this serial number | check the serial number with your ISP |
| Reaches O5 and drops again at once, over and over | the OLT refuses the PLOAM password | check the password. On one reported line the OLT wanted the line's LOID as the PLOAM password |
| Stays in O5 for some seconds, then drops, over and over | often the OLT does not accept an identity value, such as the vendor id or the software version | see [Tell the OLT what the stick is](settings.md#tell-the-olt-what-the-stick-is) |
| O5, but the OMCI stage does not pass | the OLT does not configure the stick, which some OLTs do only for the identity they expect | fill in the versions under Config > ONU identity ([step 5](#5-enter-the-line-identity)) |
| O5 and OMCI, but Services does not pass | the OLT has set up no service. The order may not be active yet on the ISP's side | ask the ISP whether the service is active on your line |
| O5 and services, but no traffic | the VLAN choice does not fit, or the router sends nothing | check [step 6](#6-vlan-basics) and the router's login to the ISP |
| O7 | the OLT disabled this device. It is the ISP's decision, not a setting | ask the ISP |

The [troubleshooting guide](troubleshooting.md) takes each of these further,
by what you see.

**When it works, commit.** If the bar at the top still says **Trial boot**,
press **Commit to this image** (the same is under System > Firmware). From
now on the stick starts odi-oss every time. Before you commit, any reboot
takes you back to the old firmware; after it, nothing does that by itself.

Then make a backup of the settings: System > Backup & reset > **Download
encrypted backup**. It asks for a password. Write that password down: it is
not stored anywhere, and without it the file cannot be read. Keep both
somewhere safe.

## 8. When it does not work

The short version is here. The
[troubleshooting guide](troubleshooting.md) goes through each symptom.

1. **Do not reboot yet.** Most logs are kept in memory and a reboot empties
   them. On a trial, a reboot also takes you back to the old firmware.
2. **Make a diagnostics bundle** while the problem is there: System >
   Logs & tools > **Download diagnostics**. It is one file with the logs
   and the state of the line. Passwords are removed, and the serial number,
   the MAC addresses, the LOID and SSH key fingerprints are masked. IP
   addresses, VLAN IDs, the ONU-ID, the Alloc-IDs, traffic counters and
   text you typed yourself are not masked, so look the file over before you
   post it. [DIAGNOSTICS.md](../DIAGNOSTICS.md) says what is inside, and
   what to do if the button fails.
3. **Open an issue** at
   <https://github.com/AndreZiviani/odi-oss/issues> and attach the bundle.
   Add what the bundle cannot know:

   - the line type, and the OLT vendor if you know it;
   - the router behind the stick, and how it connects (VLAN, PPPoE or DHCP);
   - what you changed, and when;
   - what you see, and since when;
   - whether the stock firmware works on the same line.

4. **To get your internet back in the meantime**, during a trial: reboot or
   power-cycle the stick, and it starts the old firmware again.

**Locked out?** If you forget the web UI password, or set a port mode your
router cannot use, the **safe mode** gets you back in with nothing but the
stick's power:

1. Plug the stick in, wait about 80 seconds, pull it, wait a few seconds.
2. Do that **five times** in a row. **Three times** are enough when the
   host port is set to 2.5G, HiSGMII or SGMII, or has auto-negotiation off. If you
   are not sure, do it three times first.
3. Plug it in once more and leave it in. That boot is the safe mode.
4. After a few minutes, sign in with `admin` / `admin`. If the stick
   refuses that and you did three rounds, do five.
5. Set a new password under System > Access, acknowledge the bar at the top
   and reboot. Do it within 30 minutes, or the stick reboots by itself.

In the safe mode the fibre is off, so there is no internet through the
stick, and the host port runs at 1 Gb/s with auto-negotiation. The sign-in
page explains it under "Forgot your password?".
["The safe mode"](troubleshooting.md#the-safe-mode) in the troubleshooting
guide says what else to expect, and the detail is in
[SETTINGS.md](../SETTINGS.md#recovery-the-safe-mode).

## Where to go next

The other guides:

- [Settings, explained](settings.md): which settings most people change,
  and which to leave alone.
- [VLANs](vlans.md): the three VLAN choices, and how to find yours.
- [When something does not work](troubleshooting.md): by what you see.
- [Updating, going back, and keeping your settings](updating.md): the
  next release, and the way back.
- [Glossary](glossary.md): the words, each in one or two sentences.

The reference:

- [FLASHING.md](../FLASHING.md): every flashing step, the trial boot,
  committing, and recovery.
- [ACCESS.md](../ACCESS.md): ssh keys, copying files, and the ports the
  stick answers on.
- [SETTINGS.md](../SETTINGS.md): every setting and what applying it costs.
- [DIAGNOSTICS.md](../DIAGNOSTICS.md): the diagnostics bundle.
- ["Going back, and updating"](../../README.md#going-back-and-updating):
  how to update odi-oss later, and how to return to the stock firmware.
