# VLANs: what they are and how the stick handles them

This page is for a home user who has to choose a VLAN setting and has never
had to think about VLANs. It explains the idea, the three ways the stick can
work, and how to find the one your line needs. The exact rules are in the
reference pages, linked from each part.

Some words used on this page (the [glossary](glossary.md) has more):

- **Stick**: the small GPON module that plugs into your router and takes the
  fibre.
- **OLT**: the ISP's equipment at the other end of the fibre.
- **OMCI**: the channel the OLT uses to configure the stick.
- **ONT**: the fibre box the ISP installs. The stick replaces it.
- **Frame**: one packet of data on an Ethernet cable.
- **Upstream** and **downstream**: from your router to the ISP, and from the
  ISP to your router.
- **O5**: the [state](glossary.md#joining-the-line) in which the stick is
  registered with the OLT. The Status tab of the web UI shows it.

## What a VLAN tag is

One fibre often carries several services: internet, TV, phone, and the ISP's
own management of its equipment. They must not mix. So the ISP gives each
service a number, the **VLAN ID** (1 to 4094), and every frame carries a small
label with that number. The label is the **VLAN tag**.

The diagram shows four services, each on a VLAN of its own, sharing one
fibre.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart LR
  internet["Internet<br>VLAN 10"] --> fibre(["One fibre"])
  tv["TV<br>VLAN 20"] --> fibre
  phone["Phone<br>VLAN 30"] --> fibre
  mgmt["ISP management<br>VLAN 40"] --> fibre
```

The numbers are only an example. Each ISP chooses its own, and many lines
have only one service and one VLAN.

A frame with no tag is called **untagged**. A home router sends untagged
frames unless you set a VLAN ID in its WAN settings.

The tag also holds a **priority** from 0 to 7, which tells the network which
frames to send first when it is busy. Use 0 unless your ISP says otherwise.

## Who adds the tag

If your ISP uses a VLAN, every frame you send must have the right tag when it
reaches the OLT, and the tag must be handled again on the way back. Something
between your router and the OLT has to do that. There are three ways, and the
web UI asks you to pick one, in the
[setup wizard](getting-started.md#4-first-login-and-the-setup-wizard) ("Who
tags the VLAN") and under Config > VLAN
(["Choose who tags the VLAN"](settings.md#choose-who-tags-the-vlan) in the
settings guide).

| in the wizard | under Config > VLAN, "What does your router send?" | what happens |
|---|---|---|
| **Let the OLT decide** | **Automatic, the stick follows the OLT** | The stick follows the VLAN rules the OLT sends it |
| **The stick tags it** | **Untagged, the stick adds the VLAN** | The stick adds the VLAN ID you type |
| **My router tags the VLAN** | **Tagged with the VLAN, the stick passes it on** | The stick adds and removes nothing |

Only one device should add the tag: the stick or the router, not both.

### Let the OLT decide

When the stick registers, the OLT configures it over OMCI. That
configuration can include VLAN rules, for example "add
VLAN 1300 to untagged frames". With this choice the stick does what those
rules say, as the ISP's own ONT would.

The diagram shows a frame going up and a frame coming back when the OLT's
rule is that example: the stick adds the tag on the way up and removes it on
the way down.

```mermaid
sequenceDiagram
  participant R as Router
  participant S as Stick
  participant O as OLT
  R->>S: untagged
  Note over S: adds VLAN 1300,<br>as the OLT's rule says
  S->>O: tagged, VLAN 1300
  O->>S: tagged, VLAN 1300
  Note over S: removes the tag
  S->>R: untagged
```

Your router sends plain frames and needs no VLAN setting, if the OLT's rules
add the tag. This is what a stick with no VLAN setting does. Whether it
works depends on the rules your OLT sends: on some lines they do not add the
tag your service needs, and then one of the other two choices is the one to
use.

If your router also tags some frames, the stick does not stop them. They can
pass unchanged when the OLT allows their VLAN, and the OLT's rules may drop
the others.

Some OLTs send rules that take both: untagged frames, which get the VLAN, and
frames your router already tagged with that VLAN. Then the stick does what your
router does. Frames come back without the tag, until your router sends one with
the tag; from then on they come back with it. You set nothing for this. When you
change the router from tagged to untagged, restart the stick, or wait: it goes
back by itself after some minutes, as long as the router sends no tagged frame.

If the OLT sends no tagging rule, the stick adds no tag. Then the router must
tag, if the line needs a tag at all.

### The stick tags it

You type one VLAN ID and a priority. The stick adds that tag to every
untagged frame your router sends, and removes it from the frames that come
back. Your router sends plain frames. The picture is the same as above, but
the number comes from you and the OLT's own tagging rules are not used.

The diagram shows it with VLAN 10 as the number you typed, and what happens
to a frame the router has already tagged: it does not pass.

```mermaid
sequenceDiagram
  participant R as Router
  participant S as Stick
  participant O as OLT
  R->>S: untagged
  Note over S: adds VLAN 10,<br>the VLAN ID you typed
  S->>O: tagged, VLAN 10
  O->>S: tagged, VLAN 10
  Note over S: removes the tag
  S->>R: untagged
  R-xS: already tagged
  Note over S: does not pass
```

Choose this when you know the VLAN ID of your internet service and your
router has no VLAN set.

Two things to know:

- Frames that your router already tags do not pass in this mode. Do not set
  the VLAN in both places.
- The stick adds one VLAN only. If your router must handle several VLANs
  itself (for example internet and TV as separate interfaces), use "My
  router tags the VLAN".

### My router tags the VLAN

The stick adds no tag and removes none. Every frame passes with the tags it
already has, in both directions. This is also called **transparent**. The
OLT's tagging rules are not used.

The diagram shows a frame the router tagged with VLAN 999 going up and a
frame coming back: the stick changes neither.

```mermaid
sequenceDiagram
  participant R as Router
  participant S as Stick
  participant O as OLT
  R->>S: tagged, VLAN 999
  Note over S: changes nothing
  S->>O: tagged, VLAN 999
  Note over S,O: only the VLANs the OLT<br>allows get through
  O->>S: tagged, VLAN 999
  Note over S: changes nothing
  S->>R: tagged, VLAN 999
```

Choose this when your router's WAN settings already have the VLAN ID, or
when the router handles several VLANs on the same port.

The OLT still decides which VLANs it accepts. Many OLTs set a **VLAN filter**
that lets only the service VLAN through and drops everything else, untagged
frames included. Transparent means "the stick changes nothing", not "every
frame gets through".

## Which one does my line need

Start from how the line worked before.

| what you had | choose |
|---|---|
| The stick already worked on this line with its stock firmware | Nothing. The VLAN settings are stored on the stick and odi-oss reads the same ones |
| The ISP's ONT, and behind it a router with **no** VLAN in its WAN settings | **Let the OLT decide** |
| A router with a VLAN ID in its WAN settings, and you keep that router and that setting | **My router tags the VLAN** |
| Your ISP gave you a VLAN ID, and your router has no VLAN setting or you do not want to use it | **The stick tags it**, with that VLAN ID |
| You do not know | **Let the OLT decide** first |

The diagram asks the same questions as the table, from the top row down.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
  q1(["Did the stick already work on this line with its stock firmware?"])
  q1 -->|No| q2(["Did you have the ISP's ONT, and a router with no VLAN in its WAN settings?"])
  q1 -->|Yes| keep["Change nothing"]
  q2 -->|No| q3(["Does your router have a VLAN ID in its WAN settings, and you keep it?"])
  q2 -->|Yes| olt["Let the OLT decide"]
  q3 -->|No| q4(["Did your ISP give you a VLAN ID?"])
  q3 -->|Yes| router["My router tags the VLAN"]
  q4 -->|"No, or you do not know"| olt2["Let the OLT decide first"]
  q4 -->|Yes| stick["The stick tags it, with that VLAN ID"]
```

If you need the VLAN ID and do not have it, the stick can often show it.
Once the stick is in O5, an *On your router* line at the top of the Status
page says what to set on the router, when the stick can tell. The list of VLANs the OLT allows is on
OMCI > Services: open *The setup with your provider, table by table* and
look at the card "VLANs this line allows". Under Config > VLAN, the "Service
VLAN ID" field of "Untagged, the stick adds the VLAN" shows the same list as a
hint ("The OLT allows VLAN ...").

A change between these three choices is applied at once. The stick stays
registered and the fibre does not drop. So you can try a choice, test, and
change it again. The two choices with an outer VLAN need a restart.

### Signs of a wrong choice

A wrong VLAN choice is hard to see on the stick: it stays in O5 and
everything looks healthy. You see it on the router. The troubleshooting
guide covers the other causes of the same symptom under
["O5 but no internet"](troubleshooting.md#o5-but-no-internet).

| what you see | likely cause |
|---|---|
| The router's PPPoE login gets no answer | Frames reach the OLT with no tag or with the wrong one |
| The router asks for an address by DHCP and never gets one | The same |
| It worked, and stopped right after a VLAN change | The new choice does not fit. Go back to the old one |
| The Status tab says the line is up but nothing goes out, or your router gets almost no answers | The same, or the router sends nothing |

What to try, in this order:

1. Check that only one device tags. A VLAN ID in the router **and** "The
   stick tags it" together do not work.
2. With "Let the OLT decide" and no service: the OLT's rules may add no tag
   on your line. Try "The stick tags it" with your ISP's VLAN ID, or set the
   VLAN in the router and choose "My router tags the VLAN".
3. With "The stick tags it": check the VLAN ID against the card "VLANs this
   line allows" (OMCI > Services, in the table by table fold). A VLAN the OLT
   does not carry stops the service at once.
4. With "My router tags the VLAN": check that the router really sends the
   VLAN on the port the stick is in.

If none of these helps, see
["Where to see what the stick did"](#where-to-see-what-the-stick-did) and
open an issue with the diagnostics bundle
(["Asking for help"](troubleshooting.md#asking-for-help)).

The reference for all three modes is
["VLAN handling"](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does)
in SETTINGS.md.

Other users may have the same provider as you: see the
[provider notes](providers.md).

## Reaching the stick on a VLAN of its own

This is a different thing from the service VLAN above. Normally you reach
the stick's web UI on its untagged management address. The **management
VLAN** is an optional second way in: a VLAN between your router and the
stick, with its own address, for people who prefer to keep management
traffic tagged. It is off by default.

To use it:

1. Set it under Config > Network ("Management VLAN" and "Address on the
   management VLAN").
2. Give the router the same VLAN on its port to the stick, with an address
   in the same network.

What to know:

- The untagged address keeps working.
- Pick a VLAN ID that your ISP does not use. Frames of this VLAN stay
  between the router and the stick and never go out on the fibre.
- If the OLT uses that VLAN ID for a service, the stick refuses the
  setting, or pauses the management VLAN until the OLT stops using it.
- If you change this setting, or turn it off, while you are connected
  through it, that connection drops. Open the stick again on its untagged
  address.

The other ways to reach the stick are under
["Reach the stick"](settings.md#reach-the-stick) in the settings guide. The
detail is in the `MGMT_VLAN` rows of
["Settings this image reads"](../SETTINGS.md#settings-this-image-reads).

## Nothing is reachable from the fibre

The stick's web UI, ssh and its metrics page answer only on your side: the
router, switch or media converter the stick is plugged into. Nothing that
arrives from the fibre can reach them. No VLAN setting on this page changes
that, and neither does anything the OLT configures.

The one thing the stick answers from the fibre is OMCI, the OLT's
management channel, and that is not a way to log in.

Anyone on **your** side can reach the web UI, so set your own password.
The detail is in
["Read this first"](../SETTINGS.md#read-this-first) in SETTINGS.md and
["PON port isolation"](../SWITCH.md#pon-port-isolation) in SWITCH.md.

## Settings for unusual lines

Config > VLAN has a few more settings. Each one exists for one kind of line
that the three choices above cannot serve. The outer VLAN is two more
choices under "What does your router send?"; the others are in the *Rarely
needed* fold at the end of the tab. **Most people never need them.** Leave
them empty or off unless your line shows the exact problem, and read the
reference first.

| setting in the web UI | key | the problem it solves |
|---|---|---|
| VLAN forward operation override | `RTK_DEVINFO_SPECVER` | The OLT's VLAN filter drops frames your service needs. For example, the filter lets only the service VLAN through, and the ISP's login frames (802.1X) come on VLAN 0. The override replaces the filter's rule, one filter at a time |
| 802.1X EAPOL without the service tag (experimental) | `VLAN_EAPOL_UNTAGGED` | The ISP checks the line with 802.1X on untagged frames while the internet is on a VLAN. The login frames then pass untagged and everything else still gets the tag |
| Multicast VID of a GEM the OLT never bridges (experimental) | `OMCI_MCAST_VID` | The OLT sends the TV stream on a channel that it never connected to the rest, so the stick drops it. You give the VLAN ID of the stream and the stick passes that VLAN to the router, tagged, downstream only |
| S-VLAN TPID 0x8100 (experimental) | `SVLAN_TPID_8100` | The line stacks two VLAN tags of the same kind, an outer one from the network operator and an inner one from your ISP. Do not set it on any other line: it stops all downstream traffic there. It needs a reboot |
| Outer VLAN ID (experimental) | `VLAN_MANU_OUTER_VID` | The line stacks the same two tags, but the OLT sends no rule that adds the outer one, so today your router has to. You give the outer VLAN ID and the stick adds and removes it. It needs `SVLAN_TPID_8100` too (the web UI turns it on with the choice), and carries only that one service. The steps are [below](#two-tags-and-the-olt-adds-neither) |

Where to read more:

- the override:
  ["VLAN handling"](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does),
  near the end;
- [`VLAN_EAPOL_UNTAGGED`](../SETTINGS.md#vlan_eapol_untagged-8021x-beside-the-service-tag);
- [`OMCI_MCAST_VID`](../SETTINGS.md#omci_mcast_vid-a-multicast-gem-nothing-bridges);
- [`VLAN_MANU_OUTER_VID`](../SETTINGS.md#vlan_manu_outer_vid-an-outer-tag-the-olt-does-not-ask-for);
- `SVLAN_TPID_8100`: its row in
  ["Settings this image reads"](../SETTINGS.md#settings-this-image-reads),
  and ["S-VLAN TPID 0x8100"](../SWITCH.md#s-vlan-tpid-0x8100) in SWITCH.md.

### Two tags, and the OLT adds neither

This is for a line that works today only when the router adds two VLAN tags,
for example 1001 outside and 100 inside, both of the normal kind (802.1Q). The
stick can add the outer one, or both. This is experimental: if your router can
add both tags, that is the safer way.

Before you start:

- **All other services of the line stop** while it is on, for example IPTV or
  voice on a VLAN of their own.
- It needs a reboot of the stick, and the internet drops during it.
- You still reach the web UI and ssh from the router side on the stick's
  untagged address, not inside VLAN 100. If the router sends only VLAN 100,
  give its port to the stick an untagged address too, or you lock yourself
  out.

**In the web UI**, under Config > VLAN, pick "Tagged, and the stick adds an
outer VLAN" (your router sends VLAN 100) or "Untagged, the stick adds both
VLANs" (your router sends none). Type your numbers, save, and restart the
stick. The page turns `SVLAN_TPID_8100` on for you.

**Over ssh** it is the same, with your own numbers. If **the router sends VLAN
100** and the stick adds 1001:

    /etc/scripts/flash set VLAN_CFG_TYPE 1
    /etc/scripts/flash set VLAN_MANU_MODE 0
    /etc/scripts/flash set VLAN_MANU_TAG_PRI 0
    /etc/scripts/flash set VLAN_MANU_OUTER_VID 1001
    /etc/scripts/flash set SVLAN_TPID_8100 1
    reboot

If **the router sends no tag** and the stick adds both:

    /etc/scripts/flash set VLAN_CFG_TYPE 1
    /etc/scripts/flash set VLAN_MANU_MODE 1
    /etc/scripts/flash set VLAN_MANU_TAG_VID 100
    /etc/scripts/flash set VLAN_MANU_TAG_PRI 0
    /etc/scripts/flash set VLAN_MANU_OUTER_VID 1001
    /etc/scripts/flash set SVLAN_TPID_8100 1
    reboot

Then change the router to match. Once the stick is in O5, `omcli vlan` prints a
line that starts with `outer tag`: `applied`, or `not applied` and the reason.

To go back to a router that adds both tags, pick "Tagged with the VLAN, the
stick passes it on", save, and restart the stick. Over ssh:

    /etc/scripts/flash set VLAN_MANU_OUTER_VID ''
    /etc/scripts/flash set SVLAN_TPID_8100 ''
    /etc/scripts/flash set VLAN_MANU_MODE 0
    reboot

## Limits you may meet

- **A set of OLT rules the stick cannot carry out is, with one exception,
  not applied at all.**
  With "Let the OLT decide", the OLT's VLAN rules come as one table. Some
  OLTs send two, one for the Ethernet port and one for a virtual port. Then
  the one for the Ethernet port counts if the other cannot be carried out.
  Some tables discard untagged frames: the router then has to tag its traffic
  with the VLAN those rules expect, or nothing passes. That may not be the
  VLAN your provider uses on the fibre. The log then says `untagged frames
  are discarded`.

  - *The rule.* If the table has a rule the stick cannot do, the stick
    applies none of it and passes frames as they come, as in transparent
    mode. It writes one line in its log that says
    `OLT rule not applied (...), transparent on Ethernet port ...`, with the
    reason.
  - *What to do.* Until this is fixed for your line, use "The stick tags
    it" or tag in the router. Please report the line with a diagnostics
    bundle.
  - *The one exception.* A rule that matches frames with two tags of the
    same kind. The stick cannot tell such a frame from one with a single
    tag, so it leaves that rule out and applies the rest of the table. Its
    log line then says how many rules were left out and ends with
    `the rest applied`.

  The shapes the stick can and cannot do are listed in
  ["Extended VLAN rules"](../SWITCH.md#extended-vlan-rules) in SWITCH.md.
- **The stick stays in O5 with a wrong VLAN.** Registration and VLANs are
  separate. A green Status page does not prove that the VLAN is right.
- **"The stick tags it" adds one VLAN.** For several VLANs handled by the
  router, use "My router tags the VLAN".
- **Transparent does not get past the OLT's filter.** In "My router tags the
  VLAN" the OLT still accepts only the VLANs it set up.
- **A line with two stacked VLAN tags** is only covered by an experimental
  setting (see the table above).

## Where to see what the stick did

- **OMCI > Services** in the web UI. The card "What the stick does with each
  service" shows each service from the fibre to the router. The fold "Every rule omcid installed" under it
  lists the rules one by one. A rule that is installed does not prove that
  traffic passes. The card "VLANs this line allows", in the fold *The setup
  with your provider, table by table*, lists the VLAN IDs in the OLT's
  filters.
- **Config > VLAN** says under the choices whether yours is in force.
- **`omcli vlan`** over ssh. Its `handling` line says which of the three
  ways is in force: `stick tags`, `OLT rules` or `transparent`. It also lists
  any override. `omcli services` prints the installed rules, the same ones as
  the page. See
  [`omcli`](../TOOLS.md#omcli-and-omcicli----the-omcid-client) and
  ["Installed VLAN rules"](../TOOLS.md#installed-vlan-rules) in TOOLS.md.
- **The log** `/var/log/omcid.log` on the stick. This is where the
  `OLT rule not applied` line appears. The log is kept in memory, so a reboot
  empties it.
- **The diagnostics bundle** (System > Logs & tools > **Download
  diagnostics**). It holds the `omcli vlan` output as `pon/omcli_vlan.txt`
  and the logs under `log/`. VLAN IDs are not masked in it. Attach it when
  you report a VLAN problem, and take it while the problem is there. See
  [DIAGNOSTICS.md](../DIAGNOSTICS.md).

## Where to go next

- [When something does not work](troubleshooting.md): the other reasons a
  registered line has no internet.
- [Settings, explained](settings.md): the rest of the Config tab.
- [Getting started](getting-started.md): the whole way from the stock
  firmware to a working line.
- [SETTINGS.md](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does):
  the reference for the VLAN modes.
