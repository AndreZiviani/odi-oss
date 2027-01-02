# Settings, explained

A map of the settings on the web UI's **Config** tab: what each group is
for, which settings most people change, and which ones to leave alone.
This page does not list every setting. The complete list, with every
value and every detail, is the reference:
[`SETTINGS.md`](../SETTINGS.md).

Three words used on this page (the [glossary](glossary.md) has more):

- **OLT**: your ISP's equipment at the other end of the fibre. It decides
  whether the stick may join the line, and it configures it.
- **ONU** (or ONT): the device at your end of the fibre. The stick is one.
  So is the box your ISP installed.
- **Host**: what the stick is plugged into, usually your router.

In this page a setting is written with the name the web UI shows and, in
code style, the name of the key that stores it: for example ONU serial
number (`GPON_SN`).

## The settings most people need

Most lines work after these. The **Setup** button at the top of the web UI
asks for the first four, in order; the getting started guide walks through
it from ["First login and the setup wizard"](getting-started.md#4-first-login-and-the-setup-wizard)
on.

1. **A password of your own for the web UI** (System, Access). A stick with
   no saved password answers to `admin` / `admin`.
2. **ONU serial number** (`GPON_SN`): the serial number your ISP has
   registered for your line. See [Join the line](#join-the-line).
3. **PLOAM password** (`GPON_PLOAM_PASSWD`), and **LOID** (`LOID`) with
   **LOID password** (`LOID_PASSWD`): only if your ISP uses them.
4. **The VLAN**: who adds the VLAN tag, and which VLAN ID. See
   [Choose who tags the VLAN](#choose-who-tags-the-vlan).
5. **Management IP** (`LAN_IP_ADDR`): only if the stick's address does not
   fit your network. See [Reach the stick](#reach-the-stick).

Useful, not required: **NTP server** (`NTP_SERVER`) and **Time zone**
(`POSIX_TZ_STRING`), so the logs carry the right time.

Everything else has a default that works on most lines. Change another
setting only when you have a reason to.

## Where the settings are

The Config tab has one subtab per task. Settings that few people change are
folded under *Rarely needed* after the others; one that you have set stays in
sight. An empty setting that does nothing until another one is on stays hidden, and the page names it under
that one. A link such as `#config/LOID` after the stick's address opens one
setting.

| subtab | what it is for | do you need it? |
|---|---|---|
| Line | what the OLT checks before it lets the stick join | yes |
| VLAN | who tags your internet traffic | usually |
| ONU identity | what the stick tells the OLT about itself | only for an OLT that checks it |
| Network | the stick's own address, and the port toward the router | sometimes |
| Services | time, logs, DNS and multicast | optional |
| Stock keys | settings of the stock firmware, read-only | no |

A few controls are on the System tab: the web UI password, the SSH keys and
the device name (System, Access), and backup, restore and reset (System,
Backup & reset).

The diagram shows the same map: the subtabs of the Config tab, and the two
subtabs of the System tab that hold settings.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart LR
  config["Config tab"] --> line["Line"]
  config --> vlan["VLAN"]
  config --> identity["ONU identity"]
  config --> network["Network"]
  config --> services["Services"]
  config --> stock["Stock keys<br>read-only"]
  system["System tab"] --> access["Access<br>password, SSH keys,<br>device name"]
  system --> backup["Backup & reset"]
```

## What a change costs

Above the settings, the page shows a legend that starts with "If changed:".
Every setting carries a small badge with one to four bars. More bars mean
a higher cost.

| badge | what it means | what the page does when you save |
|---|---|---|
| **Live** | takes effect at once, nothing is interrupted | applies it straight away |
| **Service restart** | one program on the stick restarts; internet stays up | restarts it straight away |
| **Interrupts internet** | the stick leaves the line and joins it again; internet drops meanwhile | saves, then offers **Apply now** and asks you to confirm (the serial number, passwords and LOID are tried first, see [Join the line](#join-the-line)) |
| **Reboot** | read only when the stick starts | saves, then offers **Reboot** and asks you to confirm |

The diagram shows the same four cases: what happens after a save, by the
badge of the setting.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart LR
  save["Save<br>changes"] --> live["Live<br>applied at once,<br>nothing is interrupted"]
  save --> restart["Service restart<br>one program restarts,<br>internet stays up"]
  save --> internet["Interrupts internet<br>saved, not yet in force"]
  save --> reboot["Reboot<br>saved, not yet in force"]
  internet -->|Apply now| rejoin["The stick joins<br>the line again,<br>internet drops<br>meanwhile"]
  reboot -->|Reboot| restarted["The stick restarts,<br>internet drops<br>meanwhile"]
```

How saving works:

- Nothing is written while you type. A bar at the bottom counts your
  changes and shows their badges, so you see the cost before you save.
  **Discard** drops all of them; **Undo** beside a field drops that one.
- **Save changes** writes them. Live and Service restart changes are then
  applied by the page. For the other two, the setting is saved but not yet
  in force until you press **Apply now** or **Reboot**.
- **Apply now** makes the stick register with the OLT again. The page says
  it takes about ten seconds, then however long the OLT takes to configure
  the stick again, typically under a minute.
- **A reboot also interrupts internet**, for more than a minute. If you
  are still trying a new image (a
  [trial boot](glossary.md#firmware-and-updates)) and have not committed
  it, a reboot starts the other image, usually the stock firmware. The
  confirmation says which image the stick comes back on. See
  [`FLASHING.md`](../FLASHING.md#committing).

Two kinds of change are **trials**, because a mistake there could lock you
out: the stick's own addresses, and the port toward the router. The stick
applies a trial at once and goes back by itself unless you press **Keep**
in time. They are described below.

Detail: [`SETTINGS.md`, "Read this first"](../SETTINGS.md#read-this-first)
and [the table of web UI controls](../SETTINGS.md#web-ui-controls).

## Join the line

*Config, Line.*

The OLT accepts only the ONUs your ISP registered. It knows them by what
they send when they join. The stick must send what the ISP's ONT sent, so
you copy these values from that ONT, or you ask your ISP for them.

- **ONU serial number** (`GPON_SN`): four characters and eight hexadecimal
  digits, for example `ABCD12345678`. Every OLT checks it. With a serial
  number the OLT does not know, the stick stays off the line.
- **PLOAM password** (`GPON_PLOAM_PASSWD`): a second secret that some OLTs
  ask for. Many do not use one. An OLT that checks it drops the stick
  again right after it joins when the password is wrong. The Setup wizard
  takes it as text. The Config field stores it as hexadecimal digits and
  shows the text under the field.
- **LOID** (`LOID`) and **LOID password** (`LOID_PASSWD`): a line
  identifier some OLTs ask for. Leave both empty if your ISP gave you
  none. The two rows marked "(in force)", under *Rarely needed* while they
  are empty, are filled in by the page; you do not edit them.

Only one device can use a serial number at a time. Unplug the ISP's ONT
from the fibre before the stick uses its serial number.

These settings carry the **Interrupts internet** badge. The page asks you to
tick a box before it changes the serial number or the PLOAM password,
because the stick cannot make these values up again. When you save, it asks
**Try the new ISP login?** and, on **Try it**, joins the line with the new
values without storing them. The internet drops meanwhile, typically under a
minute. If the line comes up, the stick watches it for 10 minutes and then
stores the values; otherwise it goes back to the old ones by itself. Save
these four on their own: with other changes, the page saves the others first
and asks you to press Save again. A bar at the top shows this, with **Keep
now** and **Go back now**. With no light from the OLT, or in the safe mode,
the values are saved without a trial. Take a backup first ([Backup, restore
and reset](#backup-restore-and-reset)).

If the OLT refuses a new identity twice in a row, the stick holds further
identity changes back.
[`SETTINGS.md`, "Read this first"](../SETTINGS.md#read-this-first)
explains how the hold ends, and what a refused PLOAM password looks like.
If the stick does not join the line with the values you set, see
["Not registered"](troubleshooting.md#not-registered-the-state-is-not-o5)
in the troubleshooting guide.

**Leave alone** on this subtab, unless you know you need them (they are under
*Rarely needed*):

- **Stay dark when the OLT disables this ONU** (`GPON_KEEP_DISABLE`) and
  **Dying_Gasp on a reboot** (`GPON_DYING_GASP`): experimental, off by
  default.
  [Reference](../SETTINGS.md#keeping-the-olts-disable-gpon_keep_disable).
- **Laser on an unverified laser driver** (`ODI_LASER_UNVERIFIED`): marked
  "danger". A laser that sends at the wrong time takes down every other
  customer on the same fibre.

## Choose who tags the VLAN

*Config, VLAN.*

The [VLAN guide](vlans.md) explains this choice in full, with a picture
for each way. In short:

A VLAN is a number carried in a tag on each Ethernet frame. Many ISPs
expect internet traffic to carry one VLAN ID, and often IPTV and voice
each carry another. Something has to add that tag on the way up and
remove it on the way down. The page asks **What does your router send?** and
you pick one answer:

| under Config > VLAN | in the Setup wizard | what your router does |
|---|---|---|
| **Automatic, the stick follows the OLT** | **Let the OLT decide** | depends on the rules the OLT sends; if they add no tag, the router must |
| **Untagged, the stick adds the VLAN**, with Service VLAN ID and VLAN priority | **The stick tags it** | sends plain, untagged traffic |
| **Tagged with the VLAN, the stick passes it on** | **My router tags the VLAN** | adds the tag itself, one VLAN interface per service |

Two more answers are for a line with two VLANs ([VLAN
guide](vlans.md#two-tags-and-the-olt-adds-neither)). The other guides use
the names of the Setup wizard. ["Which one does my line
need"](vlans.md#which-one-does-my-line-need) in the VLAN guide helps you
pick.

"The stick tags it" is the simple choice for one internet service on one
VLAN. "My router tags the VLAN" passes every frame through untouched,
which is what you want when the router handles several VLANs itself, for
example internet and IPTV.

Use the VLAN ID and priority your ISP uses. **A wrong VLAN does not show on
the Status page:** the stick stays registered and looks healthy, and there
is no internet. See ["Signs of a wrong
choice"](vlans.md#signs-of-a-wrong-choice).

The VLAN settings carry the **Live** badge. Turning an outer VLAN (the two
answers for a line with two VLANs) or **S-VLAN TPID 0x8100** (below) on or off
needs a restart. A Live change applies at once and the stick stays on the line. One catch: while a change to the line identity (the
serial number, a password or the identity fields) is saved and not yet
applied, a VLAN change waits too. Press **Apply now** for the identity
change first.

The diagram shows what happens to a Live VLAN change in each case.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
  v["You save a VLAN change"] --> q{"Is a line identity change<br>saved and not yet applied?"}
  q -->|No| now["Applied at once<br>the stick stays on the line"]
  q -->|Yes| wait["Saved, and it waits"]
  wait -->|you press Apply now| both["Both changes are applied<br>the stick joins the line again"]
```

**Leave alone** unless your line needs it. Each of these is for one special
kind of line, and the help under the field says which. All but the outer
VLAN are under *Rarely needed* at the end of the tab. The VLAN guide
describes them under ["Settings for unusual
lines"](vlans.md#settings-for-unusual-lines):

- **802.1X EAPOL without the service tag** (`VLAN_EAPOL_UNTAGGED`),
  experimental.
  [Reference](../SETTINGS.md#vlan_eapol_untagged-8021x-beside-the-service-tag).
- **VLAN forward operation override** (`RTK_DEVINFO_SPECVER`).
- **Multicast VID of a GEM the OLT never bridges** (`OMCI_MCAST_VID`),
  experimental.
  [Reference](../SETTINGS.md#omci_mcast_vid-a-multicast-gem-nothing-bridges).
- **Outer VLAN of a double-tagged line** (`VLAN_MANU_OUTER_VID`),
  experimental: the two answers "Tagged, and the stick adds an outer VLAN"
  and "Untagged, the stick adds both VLANs".
  [Reference](../SETTINGS.md#vlan_manu_outer_vid-an-outer-tag-the-olt-does-not-ask-for).
- **S-VLAN TPID 0x8100** (`SVLAN_TPID_8100`), experimental. Do not set it
  on a line with a single VLAN tag: the help says every downstream frame
  was dropped there.

Detail:
[`SETTINGS.md`, "VLAN handling"](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does).

## Tell the OLT what the stick is

*Config, ONU identity.*

After the stick joins, the OLT can ask what it is: vendor, model, hardware
version, software version. Some OLTs give service only to an ONU they
expect. With such an OLT the stick joins the line and still gets no
internet, or is dropped a few seconds after it joins, until it reports
what the ISP's ONT reports.
["O5 but no internet"](troubleshooting.md#o5-but-no-internet) in the
troubleshooting guide says how to tell this case from the others.

**The ONU identity switch.** At the top of the subtab is a switch with two
states. It is a switch of its own, not one of the fields below it:

- **Reporting the image defaults** (the normal state): the stick reports
  its own fixed answers, whatever the fields below hold. The fields are
  stored and shown, and not sent.
- **Reporting the stored identity**: the stick reports the fields below.
  An empty field keeps the default.

The switch exists because the stock firmware has usually filled some of
these fields already. Without the switch, installing odi-oss would change
what your OLT sees. Changing the switch carries the **Interrupts
internet** badge.

The fields the switch controls:

- **ONU vendor id** (`ONU_VENDOR_ID`), **ONU model** (`GPON_ONU_MODEL`)
  and **ONU hardware version** (`ONU_HW_VERSION`)
- **Software version, image 0** (`OMCI_SW_VER1`) and **image 1**
  (`OMCI_SW_VER2`)
- **OMCC version** (`OMCC_VER`) and **Vendor product code**
  (`OMCI_VENDOR_PRODUCT_CODE`)

Change them only to copy what the ISP's ONT reports, and only when the
line does not work without it. Detail:
[`SETTINGS.md`, "The OLT identity keys, and their switch"](../SETTINGS.md#the-olt-identity-keys-and-their-switch).

**First captured identity.** The first time this firmware starts, the stick
keeps a copy of its serial number, passwords and the other identity values.
After the line has worked for 10 minutes, the stick keeps the values it
worked with instead, and saves them again when they change. The block says
how the identity differs from the saved one, shows it in a table, and can
put the saved values back after a wrong edit (**Restore first captured
identity**). Once the line has worked, that restore also puts back the VLAN
and OMCI settings, which the table does not show: apply OMCI afterwards.
**Keep the current values as the snapshot** takes the identity of today as
the new copy and drops the values the line worked with, until it works
again. None of this replaces a backup, because the copies live on the
stick. [Reference](../SETTINGS.md#the-identity-snapshot).

**How the stick answers requests from the OLT.** These are under *Rarely
needed*, and the defaults are the safe choice:

- **Firmware pushed by the ISP** (`OLT_SW_DOWNLOAD`): the stick never
  installs firmware the OLT sends. It can accept the download and discard
  it (the default), or refuse it.
  [Reference](../SETTINGS.md#software-download-from-the-olt).
- **Accept reboot from the OLT** (`OMCI_ACCEPT_REBOOT`): off by default.
- **Honour an OLT lock of the Ethernet port** (`OMCI_UNI_LOCK`): off by
  default, because that port is your only way into the stick.
- **Apply the OLT's upload limit per GEM port** (`OMCI_GEM_US_RATE`): off
  by default.
- **Alloc-ID of a T-CONT the OLT never set** (`OMCI_TCONT_ALLOC_UNSET`):
  leave it.

The glossary says what a [GEM port and a T-CONT](glossary.md#carrying-the-traffic)
are.

### Expert settings

At the bottom of the ONU identity subtab, behind **Expert settings**. The
page's own warning: these change how the stick presents itself to the
OLT, a wrong value can stop the OLT from configuring the stick, and the
line drops while the stick registers again.

They decide which pieces the stick claims to have (a virtual Ethernet
port, phone ports, vendor-private entries) and how it answers questions
it has no answer for. They exist for OLTs that stop at one of these
points, and the way to know is to compare with what the ISP's ONT
reports. If your line works, do not open this section. If it does not,
ask before you try them: a
[diagnostics bundle](../DIAGNOSTICS.md) shows what the OLT asked for.

Detail: the rows named `OMCI_...` in
[the settings table](../SETTINGS.md#settings-this-image-reads).

## Reach the stick

*Config, Network.*

These settings are about the stick's own web UI, SSH and metrics. They do
not change your internet service.

If you cannot open the web UI at all, start with
["Cannot reach the web UI"](troubleshooting.md#cannot-reach-the-web-ui) in
the troubleshooting guide.

**Nothing is reachable from the fibre.** The web UI, SSH and the metrics
answer only on the host side, the side of your router. Your ISP's network
cannot reach them, and no setting changes that. Everyone on the host side
can reach them, so set a password of your own.

- **Management IP** (`LAN_IP_ADDR`) and **Management netmask**
  (`LAN_SUBNET`): the stick's address. A stick with no valid stored
  address uses 192.168.1.1. Change it when that address clashes with your
  network.
- **Second management address** (`LAN_ENABLE_IP2`, `LAN_IP_ADDR2`,
  `LAN_SUBNET2`): one more fixed address, as a second way in.
- **Static routes** (`LAN_ROUTES`): only when you manage the stick from
  another subnet, through a gateway. Up to 8 routes.
- **Management VLAN** (`MGMT_VLAN`) and **Address on the management VLAN**
  (`MGMT_VLAN_ADDR`): off by default. An extra, tagged way for the router
  to reach the stick. The normal untagged way keeps working. Pick a VLAN
  ID your ISP does not use on the line. If you change it, or turn it off,
  while you are connected through it, that connection drops: open the
  stick again on its untagged address. See
  ["Reaching the stick on a VLAN of its own"](vlans.md#reaching-the-stick-on-a-vlan-of-its-own)
  in the VLAN guide.
- **UNI MAC address** (`ELAN_MAC_ADDR`): the MAC address of the stick's
  Ethernet side. Leave it. It carries the **Reboot** badge and needs the
  same tick as the serial number.

**Changing an address is a trial.** After the save the stick moves to the
new address at once and keeps the old one working beside it. A dialog
counts down 90 seconds. Open the new address and press **Keep** there:
only then is the change stored. If you do not, the stick goes back to the
old address by itself, so a typing mistake cannot lock you out. Static
routes work the same way. The management VLAN is not a trial: it applies
at once.
[Reference](../SETTINGS.md#management-address-trial).

### The port toward the router

The **Host port** block is on the same subtab. A wrong setting here cuts
the only way into the stick, so every change is a trial: the stick goes
back by itself after two minutes unless you press **Keep**, and Keep only
works if the page still answers in the new mode.

- **Auto-negotiation** (`HOST_AUTONEG`): on by default. Turn it off only
  when the router's SFP port has auto-negotiation off.
  [Reference](../SETTINGS.md#host-port-auto-negotiation).
- **Link mode** (`HOST_SERDES`): Fiber 1G is the default and the most
  compatible. Choose 2.5G only when the router's port runs at 2.5G; it
  runs with auto-negotiation off. *Automatic* (experimental, not yet tried
  on a stick) tries 2.5G and Fiber 1G, with and without negotiation, and
  keeps what works; it does not find HiSGMII or SGMII, and a router that
  sends nothing can see the link drop now and then. HiSGMII is a third mode that some hosts
  need, and SGMII is only for a router port set to SGMII at 1 Gbit/s; read
  the reference before you try either.
  [Reference](../SETTINGS.md#host-port-serdes-mode).

If a kept setting stops working later (a new router, for example), the stick
falls back to the default mode for that start and a banner says so (["The
link to the router goes down and
up"](troubleshooting.md#the-link-to-the-router-goes-down-and-up) in the
troubleshooting guide). If you still cannot reach it, the safe mode removes
these two settings (except the link mode SGMII, which it keeps) and the OLT
lock of the Ethernet port, if it was on: ["If you are locked
out"](#if-you-are-locked-out) below.

Two more settings concern this port. Both are under *Rarely needed*, above
the Host port block:

- **PAUSE toward the router** (`HOST_PAUSE`): experimental, off by
  default. It lets the stick ask the router to wait when it sends faster
  than the line carries. Leave it off unless the help under the field
  describes your problem.
- **Diagnostics for the router** (`SFP_HOST_DDM`): on by default. It lets
  the router read temperature and optical power from the stick, as from
  any SFP module. It works only on some board revisions.
  [Reference](../SETTINGS.md#host-side-diagnostics-sfp_host_ddm).

## Time, logs and multicast

*Config, Services.*

All optional. A server you name here must be reachable from the stick: an
address on the stick's own network, or one covered by a static route.

- **NTP server** (`NTP_SERVER`): where the stick gets the time. The stick
  has no clock battery, so without NTP its logs do not carry the real
  time. Your router can be the server, if it offers NTP.
- **Time zone** (`POSIX_TZ_STRING`): written as a POSIX TZ string, where
  the sign is the opposite of what you expect: `BRT3` is UTC-3 and
  `ICT-7` is UTC+7. The help under the field has more examples.
- **Remote syslog server** (`SYSLOG_SERVER`): sends the stick's log to a
  log collector. Empty means off.
- **DNS servers** (`DNS_SERVERS`): needed only if you wrote the NTP or
  syslog server as a name, not as an address. The stick uses DNS for
  nothing else.
- **IGMP snooping** (`IGMP_SNOOPING`), **MLD (IPv6) snooping**
  (`MLD_SNOOPING`) and **Drop unjoined multicast from the fibre**
  (`IGMP_PON_DROP`): experimental, off by default. They matter only for
  IPTV over multicast. Off, multicast is passed to the router as it
  arrives. The second and third show once IGMP snooping is on.
- **Drop all downstream multicast** (`GPON_MCAST_DROP`): experimental, off
  by default, under *Rarely needed*. Only for a line with no IPTV. Do not
  set it if you use IPTV: no multicast will arrive.

The time zone and the multicast drop carry the **Live** badge. The others
carry **Service restart**. None of them interrupts internet.

## Stock keys

*Config, Stock keys.*

The stick stores many more settings than this firmware uses. They belong
to the stock firmware, which reads the same store when the stick starts
it. The page shows them read-only. Leave them as they are, and keep them
in your backups.
[Reference](../SETTINGS.md#keys-this-image-stores-but-does-not-use).

## Settings and firmware updates

Settings are stored apart from the firmware. Writing a new image does not
touch them: after an update the stick has the same serial number, VLAN,
addresses, web UI password and SSH keys as before.

The stick holds two firmware images, and both read the same settings. If
the stick starts the stock firmware again, that firmware uses the same
serial number and the same addresses. This is also why the Stock keys
must stay.

One exception, off by default. If the OMCI version or the VLAN settings must
differ between the two images, turn on `ODI_OWN_LINE` and this image keeps
its own copy of them. In the web UI it is *Keep separate from the stock
firmware* on Config, VLAN, among the rarely needed settings (it needs the
web UI release that has it): see
["Own line settings"](../SETTINGS.md#own-line-settings-odi_own_line).

The diagram shows it: an update writes one image, and both images read the
one store of settings.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
  update["Firmware update"] -->|writes one image| a
  subgraph fw["Firmware: two images"]
    a["Image with odi-oss"]
    b["The other image<br>usually the stock firmware"]
  end
  a -->|reads| store[("Settings<br>one store for both images<br>an update does not touch it")]
  b -->|reads| store
```

## Backup, restore and reset

*System, Backup & reset.*

The settings are the one thing on the stick that cannot be rebuilt. If
the serial number or a password is lost, the line stays down until you
find it again. **Take a backup before you change the Line settings, and
keep it off the stick.**

**Backup** downloads one file with every setting, the serial number and
the line passwords included. Give it a password and the file is
encrypted; that password is stored nowhere, so do not lose it. Without a
password the file is plain text that anyone can read. The page refuses a
backup while the web UI still answers to `admin` / `admin`.

A backup does **not** contain the web UI password, the SSH keys, the
extra host names of the page, or the first captured identity.

**Restore** reads a backup and shows what differs before it writes
anything.

- The identity rows (serial number, PLOAM password, MAC address and the
  like) each have their own tick box, not ticked. This protects you when
  the backup comes from another stick. Tick only the rows you mean to
  copy.
- The port settings toward the router (auto-negotiation and link mode) are
  never restored. Set them again from Config, Network, Host port.
- A restore writes; it does not apply. The management addresses start a
  trial, as above. The line and identity settings wait for Apply now. A
  reboot applies the rest.

**Reset the service config** is not a factory reset. The page lists what
it keeps and what it resets. It keeps the serial number, the PLOAM
password, the VLAN, the management addresses, the web UI password and the
SSH keys. It downloads a backup first. Then it does two things:

- It empties the LOID settings. If your ISP uses a LOID, enter it again
  after a reset, or the line stays down once the change is applied.
- It resets a few keys that mostly concern the stock firmware. One of them
  also changes which optional parts the stick tells the OLT it has.

Detail: [the table of web UI controls](../SETTINGS.md#web-ui-controls),
and [`SETTINGS.md`, "Backing up from a host"](../SETTINGS.md#backing-up-from-a-host)
for a scheduled backup from another machine.

## If you are locked out

A forgotten web UI password, lost SSH keys or a port mode the router does
not speak: the safe mode gets you back in with nothing but the power. It
keeps your settings, except the ones that can cut the way in (the two Host
port settings, but not a link mode of SGMII, and the OLT lock of the
Ethernet port). The steps, one by one, are under ["The safe
mode"](troubleshooting.md#the-safe-mode) in the troubleshooting guide; the
reference is [`SETTINGS.md`, "Recovery: the safe
mode"](../SETTINGS.md#recovery-the-safe-mode).

To start it:

1. Plug the stick in, wait about 80 seconds, pull it out and wait a few
   seconds.
2. Do that five times in a row. Three times are enough when the host port
   is set to 2.5G, HiSGMII or SGMII, or has auto-negotiation off.
3. Then plug it in and leave it. Do not pull it again.

What to expect:

- The internet is **off** for that whole boot, because the stick keeps the
  fibre dark while you work on it.
- The stick restarts by itself after 30 minutes unless you acknowledge the
  safe mode in the web UI.
- The web UI answers on the stick's usual address and also on the rescue
  address, http://169.254.1.1. The sign-in page says so.
