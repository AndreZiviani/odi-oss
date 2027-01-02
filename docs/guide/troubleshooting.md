# When something does not work

This page is for a home user whose stick runs odi-oss and whose internet
does not work, or stops working. It is organised by what you see. Each part
says what it means in plain words, the likely causes in order, what to
check, and when to ask for help. The detail is in the reference pages,
linked from each part.

Some words used on this page (the [glossary](glossary.md) has more):

- **Stick**: the small GPON module that plugs into your router and takes
  the fibre.
- **OLT**: the ISP's equipment at the other end of the fibre. It decides
  whether your stick may join the line, and it configures it.
- **Host port**: the stick's electrical side, the one that faces your
  router, switch or media converter.
- **O1 to O7**: the states a stick goes through to join the line. **O5**
  is the one you want: the stick is registered with the OLT.
- **OMCI**: the channel the OLT uses to configure the stick once it is in
  O5. It is how the OLT sets up your services.
- **VLAN**: a number in a small tag on each packet. Many ISPs carry the
  internet service in one VLAN.
- **Web UI**: the pages the stick serves to your browser. Its four tabs
  are Status, Config, OMCI and System.

## Before you start

1. **Do not reboot or pull the stick yet.** Most logs are kept in memory
   and a reboot empties them. A power cycle loses even more.
2. **Open the Status tab.** At the top is a headline and a sentence that
   say where the line stops and what to do. Under **Registration** it shows
   the state (O1 to O5) and, below it, the **link check** in five stages.
3. **If you are going to ask for help, take the diagnostics bundle now**,
   while the problem is there: System > Logs & tools > **Download
   diagnostics**. See [Asking for help](#asking-for-help).

The five stages of the link check:

| stage | passes when | if it fails, read |
|---|---|---|
| Light | the stick receives light on the fibre | [No light](#no-light-on-the-fibre) |
| Registered | the stick is in O5 | [Not registered](#not-registered-the-state-is-not-o5) |
| OMCI with the OLT | the OLT has started to configure the stick | [O5 but no internet](#o5-but-no-internet) |
| Services set up | the OLT has set up at least one service | [O5 but no internet](#o5-but-no-internet) |
| Traffic | data crosses the fibre port | [O5 but no internet](#o5-but-no-internet) |

When all five pass, the headline says "The line is up".

The diagram below shows the same path as the table: follow it from the top
to find the part of this page to read.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    start([Something does not work]) --> ui{Does the web UI open?}
    ui -- no --> reach[Cannot reach the web UI]
    ui -- yes --> light{Link check: Light}
    light -- fails --> nolight[No light on the fibre]
    light -- passes --> reg{Registered, O5?}
    reg -- no --> notreg[Not registered]
    reg -- yes --> net{Internet works?}
    net -- no --> o5[O5 but no internet]
    net -- sometimes --> drops[The internet drops]
    net -- yes, but slow upload --> slow[Slow upload]
```

The link check waits before it calls a stage failed: about a minute while
the stick is not yet in O5, and about two minutes in O5 for the OMCI and
services stages. Until then the headline says "Connecting to your provider" or
"Connected, the set-up is not done yet". Give it that time after a start or a
change.

## The states, O1 to O7

The Status tab shows the state as a ladder from O1 to O5. A stick climbs it
every time it joins the line. The names are those of the GPON standard, as
in the [glossary](glossary.md#joining-the-line); the web UI words two of
them differently.

| state | name | in the web UI | in plain words |
|---|---|---|---|
| O1 | Initial | Initial | no usable light from the OLT |
| O2 | Standby | Standby | the stick receives the OLT and waits for it |
| O3 | Serial number | Serial number | the OLT is asking for serial numbers |
| O4 | Ranging | Ranging | the OLT knows the stick and measures the distance to it |
| O5 | Operation | "In service" in the drawing of the stick on the Status tab | registered |
| O6 | POPUP | Intermittent | the light was lost a moment ago |
| O7 | Emergency stop | Emergency stop | the OLT disabled this stick; its laser is off |

The diagram below shows how a stick moves between the states: up on the way
to O5, and back down when the light is lost or the OLT refuses it. It is the
detailed picture, with the timeouts. The
[glossary](glossary.md#joining-the-line) has a simpler one, with only the
most common paths.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
stateDiagram-v2
    direction TB
    O1 --> O2: light found
    O2 --> O3: the OLT calls
    O3 --> O4: the OLT knows the serial number
    O4 --> O5: distance measured
    O3 --> O2: no answer in 10 s
    O4 --> O2: no answer in 10 s
    O5 --> O6: light lost
    O6 --> O5: the OLT calls it back
    O6 --> O4: the OLT ranges it again
    O6 --> O1: no call within 100 ms
    O5 --> O2: the OLT drops the stick
    O5 --> O7: the OLT disables the stick
    O7 --> O2: the OLT enables it again
```

Three paths are not drawn, to keep the diagram readable:

- a loss of light takes O2, O3 and O4 back to O1;
- the OLT can drop the stick to O2 from O4 and O6 too, not only from O5;
- the OLT can disable the stick (O7) from any of O2 to O6, not only from
  O5.

The full table is in
["Link and provisioning events"](../TOOLS.md#link-and-provisioning-events)
in TOOLS.md.

## No light on the fibre

**What you see.** The headline says "No usable light on the fibre" and the
link check stops at **Light**. The stick falls back to
O1. With no light at all the Receive meter says "No reading". A red note under
**Registration** says that many routers switch the port off while there is no
light.

**What it means.** The stick does not receive the OLT. Without light it
cannot register, and no setting changes that.

**Likely causes, in order:**

1. The fibre is not plugged in all the way, or it is in the wrong port.
2. The connector is dirty or damaged, or the fibre is bent sharply.
3. The ISP's side is down: an outage, or work on the line.

**What to check:**

- Unplug the fibre and plug it in again until it clicks. Do not look into
  the fibre or the stick's port: the light is invisible and can hurt the
  eye.
- If you still have the ISP's box, try the same fibre on it. If it shows no
  light either, the problem is on the ISP's side.
- Look at the Receive meter when the light is back. It says "In window",
  "Near the edge" or "Out of window". A weak signal near the edge can also
  cause drops.
- While you clean or move a connector, press **Watch live** on the Receive
  meter. It reads the level once a second and draws it, so you see at once
  whether it got better.

**How an outage looks.** The line worked for hours or days (the "Line up"
row showed a long time), and then the Status tab shows loss of signal with
no receive reading, and it stays that way. The raw reading, under "Raw diag
output" at the bottom of the Status tab, is `-inf`: no light at all. If you
did not touch the fibre, this is the ISP's side. The stick cannot fix it
and neither can a reboot. It registers again by itself when the light
comes back. Call the ISP.

**One trap.** Many routers and switches turn off their side of the SFP port
while the stick reports no light. Then the web UI cannot be reached through
that router until the fibre is back. It is not a fault of the stick. A
media converter reaches the stick either way.

**There is light, but the stick does not start to register.** Three things
keep a stick off the line while the Light stage passes:

- A bar at the top says **Safe mode**. In the safe mode the fibre is off on
  purpose. See [Cannot reach the web UI](#cannot-reach-the-web-ui) for how
  to leave it.
- A bar at the top says **Settings recreated** and that the serial number
  is empty. The stick stays off the fibre until you set the serial number
  under Config > Line or restore a backup.
- The stick does not know its laser chip and keeps the laser off. It then
  never leaves O1. This can happen on a board that is not on the supported
  list. See "Check the laser on the trial" in
  [FLASHING.md](../FLASHING.md#trial-booting-it).

## Not registered: the state is not O5

**What it means.** The stick receives light, but the OLT has not accepted
it. The OLT accepts a stick by its **serial number**, and on some lines
also by a **PLOAM password**. Both are under Config > Line
(["Join the line"](settings.md#join-the-line) in the settings guide).

The Status page tells the cases apart. Read the sentence under the headline
first.

| what you see | what it usually means | what to do |
|---|---|---|
| Stays in O2 or O3. The link check says the OLT "most likely does not know this serial number" | The serial number is not the one the ISP registered for your line. Or the fibre belongs to another ISP | Check "ONU serial number" under Config > Line against the label of the ISP's box. Then ask the ISP |
| Reaches O4 or O5 and falls back at once, after a fraction of a second, again and again. The page says the OLT "ranges this stick and drops it again in less than a second" | The OLT refuses the PLOAM password | Check "PLOAM password" under Config > Line. On one reported line the OLT wanted the line's LOID as the PLOAM password |
| Stays in O5 for some seconds, then falls back, again and again. The page says the OLT "registers this stick and drops it again after about" so many seconds | The OLT does not accept what the stick says it is. On two reported lines it dropped the stick after 3 to 17 seconds: one over the vendor id, one over the software version | Copy the values of the ISP's ONT under [Config > ONU identity](settings.md#tell-the-olt-what-the-stick-is), and turn the identity switch on |
| Stays in O4 | Rare, and usually not a setting | Take the diagnostics bundle and open an issue |
| O7. The link check says "The OLT disabled this ONU" | The ISP's equipment switched the stick off. It is the ISP's decision, not a setting | Ask the ISP. The stick's laser stays off until the OLT enables it again |

Things to know:

- **Only one device with your serial number can be on the fibre.** Do not
  leave the ISP's box connected to the same line with the same serial
  number.
- **A change of the serial number or the password makes the stick register
  again.** The internet drops for that time: some seconds, then as long as
  the OLT takes. When you save one under Config > Line, the page offers to
  **Try it**: a login that does not bring the line up goes back by itself.
- **The stick stops trying after two refused changes.** Some ISPs block a
  line after a few wrong attempts. So when the OLT refuses two changes of
  the line identity in a row, the stick holds the next change back and
  stays on the identity it runs. A refusal stops counting after 24 hours
  (on a stick whose clock is not set, after two restarts). Check the values
  with your ISP before you try again. How to confirm a held change is in
  ["Read this first"](../SETTINGS.md#read-this-first) in SETTINGS.md
  ("Refused re-registrations are counted").
- **A refused PLOAM password** looks like O5 for a fraction of a second,
  then O2, at every try. See "A refused PLOAM password" in the same
  section of SETTINGS.md.
- **O7 can outlast a reboot** if you turned on "Stay dark when the OLT
  disables this ONU". It is off by default. See
  [SETTINGS.md](../SETTINGS.md#keeping-the-olts-disable-gpon_keep_disable).

**In the log.** Every change of state is one line with the reason. Over
ssh, `logread | grep event=onu_state` lists them. `cause=to1_expired` again
and again means the OLT does not take the stick. `cause=deactivate_onu_id`
right after O5 means the OLT dropped it. `cause=no_grants` means the OLT
stopped serving the stick without saying so, and the stick asked to be
registered again; if it keeps coming back, ask the ISP. The table of causes is in
["Link and provisioning events"](../TOOLS.md#link-and-provisioning-events).

**When to open an issue.** The serial number and the password are right
(the ISP confirmed them, or the stock firmware registers with the same
values) and the stick still does not reach O5.

## O5 but no internet

**What it means.** The stick is registered, but registering is only the
first half. After O5 the OLT must configure the stick over OMCI, and then
your router must log in to the ISP through it. Find out which half fails:
look at the headline and at the last three stages of the link check.

| the Status page says | what it usually means | what to do |
|---|---|---|
| "Registered, but the OLT has not provisioned anything over OMCI" | The OLT does not configure the stick. Some OLTs do that only for a device that reports the identity they expect | Fill in the values of the ISP's box under Config > ONU identity, and turn on the switch at the top of that page so the stick reports them. See ["Tell the OLT what the stick is"](settings.md#tell-the-olt-what-the-stick-is) in the settings guide and ["The OLT identity keys"](../SETTINGS.md#the-olt-identity-keys-and-their-switch) |
| "MIB reset loop" | The OLT configures the stick, throws the result away and starts again. It usually does not accept something it reads from the stick | The same: check Config > ONU identity. Then take the diagnostics bundle and open an issue |
| "The OLT has not set up any service (no GEM port)" | The OLT knows the stick but has no service for it (a [GEM port](glossary.md#carrying-the-traffic) is the channel the OLT creates for one service). The order may not be active yet on the ISP's side | Ask the ISP whether the service is active on your line |
| "The line is up, but nothing can go out", "... nothing goes out now" or "... your router gets almost no answers" | The VLAN choice does not fit, or the router sends nothing | See the VLAN checks below |
| "The line is up", and still no internet | Traffic passes, but the router's login to the ISP fails | See the router checks below |

**VLAN checks.** A wrong VLAN is hard to see on the stick. It stays in O5
and everything looks healthy. The [VLAN guide](vlans.md) explains the three
choices; ["Signs of a wrong choice"](vlans.md#signs-of-a-wrong-choice)
there has the same checks with more detail.

1. Read the *On your router* line at the top of the Status page, if there is
   one. Then open OMCI > Services, open *The setup with your provider, table
   by table* and read the card **VLANs this line allows**. It lists the VLAN
   IDs the OLT accepts. Traffic with another VLAN is discarded, although the
   stick stays in O5.
2. Open Config > VLAN and read which answer to "What does your router
   send?" is picked:

   | under Config > VLAN | the choice, as the Setup wizard names it |
   |---|---|
   | Automatic, the stick follows the OLT | Let the OLT decide |
   | Untagged, the stick adds the VLAN | The stick tags it |
   | Tagged with the VLAN, the stick passes it on | My router tags the VLAN |

3. Only one device should add the tag: the stick or the router, not both.
4. With "Let the OLT decide", if nothing passes, the OLT's rules may add no
   tag on your line. Choose "The stick tags it" with the VLAN from the
   card, or set that VLAN in the router and choose "My router tags the
   VLAN".

A change between these three choices is applied at once and the stick stays in
O5, so you can try, test and change back. The full rules are in
["VLAN handling"](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does)
in SETTINGS.md.

**Router checks.** The stick does not log in to the ISP. Your router does,
as it did behind the ISP's box, with PPPoE (a user name and a password) or
with DHCP (no login).

- **PPPoE gets no answer.** The router's log shows it asking again and
  again with no reply (many routers call the missing reply "PADO", or show
  a timeout). The frames do not reach the ISP's server, or reach it with
  the wrong VLAN. Do the VLAN checks above. Check that the router's WAN is
  the port the stick is in.
- **PPPoE answers and then refuses the login.** The path works. The user
  name or the password in the router is wrong.
- **DHCP gets no address.** The same as PPPoE with no answer: do the VLAN
  checks.
- **The Forwarding block on the Status tab** shows what passes through the
  stick. Healthy looks like a mirror: what the fibre receives, the host
  side sends.

**When to open an issue.** The link check shows a fault that the checks
above do not fix, or the same line works with the stock firmware and the
same settings. Take the bundle while the stick is in that state.

## The internet drops

**What it means.** The line works, and then stops for seconds or minutes.
The first question is who started the drop: the fibre, the OLT, the stick
itself, or the link between the stick and your router.

**What to check first, on the Status tab:**

- **Line up**, under Registration: the time since the stick last reached
  O5. If the internet dropped ten minutes ago and "Line up" says three
  days, the stick never left O5. The drop was not on the fibre. Look at the
  router and the host port (below).
- **Uptime** and **Last restart**, under Stick. A short uptime means the
  stick itself restarted. "Last restart" says why: "Power loss or cold
  start" is the power, and a line that starts with "Watchdog" means the
  stick reset itself after a fault.
- **Receive**: a level "Near the edge" or "Out of window" means a weak or
  too strong signal. Clean the connector and check the fibre.

The diagram below shows how those three rows point to the cause.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    drop([The internet dropped]) --> up{Uptime short?}
    up -- yes --> restart[The stick restarted: read Last restart]
    up -- no --> line{Line up short?}
    line -- no --> host[Not the fibre: check the router and the host port]
    line -- yes --> los{Loss of signal in the log?}
    los -- yes --> fibre[The fibre or the ISP side]
    los -- no --> olt[The OLT dropped the stick]
```

**The causes, in order:**

1. **The light was lost.** The log has `event=los state=on`, then
   `event=onu_state from=O5 to=O6 ... cause=los`. The stick comes back by
   itself when the light does. If it happens often: the connector, a bent
   fibre, or the ISP's network. Tell the ISP the times.
2. **The OLT dropped the stick.** The log has `event=onu_state from=O5 ...
   cause=deactivate_onu_id side=olt` with no loss of signal before it. Once
   in a while is the ISP's maintenance. Every few seconds after each O5 is
   a refused identity: see
   [Not registered](#not-registered-the-state-is-not-o5).
3. **The stick restarted.** "Power loss or cold start" means its power was
   cut: check the router and the SFP port. A bar at the top warns when the
   chip is very hot. A restart by the watchdog is a fault to report, with
   the bundle.
4. **The link to the router went down and up.** The fibre side was fine
   the whole time. See the next part.

**Where the records are.** Over ssh, `logread | grep event=` shows every
line and provisioning event in order, with the time. The stick also keeps a
short record around each drop out of O5: the minute before it and the two
minutes after. It keeps up to four of them, in memory only. The
diagnostics bundle holds them, and its `SUMMARY.txt` counts how often the
stick left O5 and why. So take the bundle **after a drop and before any
reboot**. How to read the lines is in
["Link and provisioning events"](../TOOLS.md#link-and-provisioning-events)
("Reading an outage").

### The link to the router goes down and up

**What you see.** The router's log shows its SFP port going down and up.
On the stick, "Line up" stays long.

**Likely causes, in order:**

1. **The two sides do not agree on the port mode.** By default the stick's
   host port runs at 1 Gb/s with auto-negotiation ("Fiber 1G"). A router
   port that runs at 2.5 Gb/s, or one with auto-negotiation off, needs the
   matching setting under Config > Network > **Host port** ("Link mode"
   and "Auto-negotiation").
2. **The stick fell back to 1 Gb/s.** If the stick is set to 2.5G and
   finds no link in that mode at a start, it tries Fiber 1G too, so that
   you can still reach it. When the link comes up only in Fiber 1G, it
   stays there and a bar at the top says "Host mode fallback". The setting
   is kept, and the next start tries it again. Check the router's port
   settings. Most of the 2.5G router ports that users reported linked with
   the router's own auto-negotiation off and its speed fixed at 2.5G.
3. **The router turned the port off because the stick reported no light.**
   See the trap in [No light on the fibre](#no-light-on-the-fibre).

The stick logs each loss and return of this link, as `host port link down`
and `host port link up`, so the diagnostics download shows when it happened
(`dmesg.txt`, `syslog.txt`). A link that keeps dropping is counted instead of
written line by line.

The rows under "Host port" on Config > Network show the mode now, the
stored mode and whether the host link is up. The settings guide describes
the two settings under
["The port toward the router"](settings.md#the-port-toward-the-router).

A change of the port mode is a **trial**: it goes back by itself after two
minutes unless you press **Keep**, so a wrong mode cannot lock you out.
The detail is in
["Host port SerDes mode"](../SETTINGS.md#host-port-serdes-mode) and
["Host port auto-negotiation"](../SETTINGS.md#host-port-auto-negotiation)
in SETTINGS.md.

## Slow upload, or uploads that lose packets

**What you see.** Download is fine. Upload is below the speed you pay for,
or a speed test shows lost packets. It shows most on a router port that
runs at 2.5 Gb/s.

**What it means.** The router can send to the stick faster than the fibre
takes the data upstream. The stick has to do something with the excess. By
default it throws it away, and the lost packets slow the upload down.

**What to do.** The setting **PAUSE toward the router (experimental)**, in
the *Rarely needed* fold of Config > Network (above the Host port block),
lets the stick tell the router to wait instead (Ethernet "flow control", key
`HOST_PAUSE`). It is off by default. It takes effect at once, with no reboot
and no interruption.

Turn it on only when both are true:

- upload is short of the line speed, and
- flow control is on for the port the stick is plugged into, on the router
  or on the switch.

Do not turn it on otherwise. A router that obeys PAUSE is held for as long
as the fibre takes nothing, and some network cards stop sending altogether
and may reset. A router that does not honour flow control ignores the
request, so the setting cannot help there.

**With a switch in between.** When the stick sits in a switch, flow control
has to be on for the switch port the stick is in. The stick then stops
dropping, but the switch has to hold the excess, and one with small buffers
may drop it instead. The signs, with the setting on: uploads still lose
packets, and on the Status page, under "Router side of the switch", "PAUSE
sent" grows while "Frames not forwarded" does not.

**Without PAUSE.** Many routers can limit the upload themselves (a shaper or
limiter, best with FQ-CoDel). Set it a little below the speed the line holds
without loss, and the excess waits in the router, so the stick and the
switch have little to drop. To find that speed, run
`iperf3 -c <server> -b 100M` (an upload test) on a computer at home, and
raise the number until the `Retr` column it prints, the packets sent again,
starts to grow. Loss that stays at a low speed has another cause.

The PAUSE measurements and warning are in the `HOST_PAUSE` row of
["Settings this image reads"](../SETTINGS.md#settings-this-image-reads) and
in ["Host port PAUSE"](../SWITCH.md#host-port-pause) in SWITCH.md.

**High delay while a download runs.** Limit the download in the router,
a little below your plan, best with CAKE or FQ-CoDel. The stick has no speed
limit setting, on purpose: when it was tried, a download limit in the stick
still lost the excess and a low one added delay, and an upload limit could slow
a single upload far below it. A router can queue the excess and share
the line fairly
(["Why there is no speed limit setting"](../SWITCH.md#why-there-is-no-speed-limit-setting)).

## Cannot reach the web UI

**What it means.** The stick answers only on the side of your router,
switch or media converter, on its own small management address. Nothing on
the fibre side can reach it. If the page does not open, the problem is
between your computer and the stick. The two ways to connect are drawn in
["Reach the stick"](getting-started.md#2-reach-the-stick) in the getting
started guide.

**Likely causes, in order:**

1. **The address.** The stick uses the address stored on it. On a stick
   nobody changed it is `192.168.1.1` with the netmask `255.255.255.0`.
   Type `http://` and the address: the page is plain HTTP on port 80, not
   HTTPS.
2. **The subnet.** Your computer needs an address in the same network as
   the stick, for example `192.168.1.10`. If your home network also uses
   `192.168.1.x`, the router cannot have the same network on both sides:
   change the stick's address or the home network.
3. **A router in between.** With the stick in the router's SFP port, the
   router needs an address of its own in the stick's network on that port,
   and usually a NAT rule for it. Without NAT, the stick needs a route back
   to your home network: "Static routes" under Config > Network
   (["Reach the stick"](settings.md#reach-the-stick) in the settings
   guide). Steps for common routers, and how to check each part, are in
   [Reach the stick from your network](router.md).
4. **A name in place of the address.** The page answers to the stick's IP
   address, to names without a dot and to names that end in `.lan`,
   `.local`, `.home.arpa` and similar. It refuses any other name unless you
   listed it under System > Access > Host names. Use the IP address.
5. **No light.** Many routers turn the SFP port off while the stick
   reports no light. See the trap in
   [No light on the fibre](#no-light-on-the-fibre).
6. **A port mode the router does not speak.** See
   [The link to the router goes down and up](#the-link-to-the-router-goes-down-and-up).
   A trial of a new mode goes back by itself after two minutes.
7. **You changed the address and did not press Keep.** An address change is
   a trial too: after 90 seconds without **Keep** on the new address, the
   stick is back on the old one.
   See ["Management address trial"](../SETTINGS.md#management-address-trial).

**The page opens but refuses the password.** A stick that never had a
password set answers to `admin` / `admin` and asks you to set your own. A
stick with a password set does not accept `admin` / `admin` any more. If
the password is lost, use the safe mode.

### The safe mode

The safe mode is a recovery start that needs nothing but the stick's power.
Use it when you forgot the password, or set a port mode your router cannot
use.

1. Plug the stick in, wait about 80 seconds, pull it, wait a few seconds.
2. Do that **five times** in a row. Three times are enough when the host
   port is set to 2.5G, HiSGMII or SGMII, or has auto-negotiation off. If you are
   not sure, do it three times first.
3. Plug it in once more and **leave it in**. That start is the safe mode.
4. After a few minutes, open the web UI and sign in with `admin` /
   `admin`. If there is no **Safe mode** bar at the top, the stick did not
   enter it: if you did three rounds, do five.
5. Set a new password under System > Access, press **Acknowledge** in the
   bar at the top, and reboot.

What to know about it:

- **The fibre is off** in the safe mode, so there is no internet through
  the stick until you reboot.
- **The host port runs at 1 Gb/s with auto-negotiation.** Your router's
  port must be able to run at 1 Gb/s.
- **Three settings are removed** when you entered with the power, because
  each of them can cut the way in: the two Host port settings (link mode
  and auto-negotiation), and the OLT lock of the Ethernet port if it was
  on. So the stick stays reachable after the next reboot. Set them again
  if you need them. Your other settings are kept, and so is a link mode
  of SGMII (`sgmii`): the next start runs it
  again ([how to leave it](../SETTINGS.md#recovery-the-safe-mode)).
- **Use the plain address.** Static routes and the management VLAN are not
  used during the safe mode. Reach the stick on its normal, untagged
  address, from the same network.
- **`admin` / `admin` works only when you entered with the power**, and
  only for that one start. The stick can also enter the safe mode by
  itself, after three resets in a row by its watchdog or when its settings
  cannot be read. Then your saved password still applies and the default
  one stays closed. The bar at the top says which case it is.
- **It ends by itself.** Without **Acknowledge** the stick reboots after
  30 minutes.
- **There is one more address**, for when the stored one is wrong or
  forgotten. In the safe mode the stick also answers on `169.254.1.1`. A computer plugged straight into the stick (through a
  media converter or a switch) with no other network reaches it there
  without any setup.

The sign-in page explains the safe mode under "Forgot your password?", and
System > Access has it under "Locked out? The safe mode". The reference is
["Recovery: the safe mode"](../SETTINGS.md#recovery-the-safe-mode) in
SETTINGS.md. The ports and the ways in are in
[ACCESS.md](../ACCESS.md#ways-in).

## After an update, the stick runs the previous image again

**What happened.** The stick holds two firmware images, in two
**partitions** (also called slots). An update writes the new image to the
partition that is not running and then starts it **once**, as a trial.
Until you **commit** the new image, the stick goes back to the old one.
This is the safety net doing its work, not damage: the new image is still
in its partition. The idea is explained in
["Flash odi-oss safely"](getting-started.md#3-flash-odi-oss-safely) in the
getting started guide.

The trial goes back when:

- the new image does not start, or hangs while it starts;
- nobody reaches the new image for about five minutes after it starts.
  Opening the web UI or an ssh login counts;
- the stick reboots or loses power before you commit, for any reason.

The diagram below shows the same thing: every path that does not end in a
commit leads back to the old image.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart TD
    write[New image written to the other partition] --> trial[Trial: the new image starts once]
    trial --> ok{Does it start, and do you reach it within 5 minutes?}
    ok -- no --> back[The stick resets and starts the old image]
    ok -- yes --> commit{Did you commit?}
    commit -- yes --> stay[The new image starts every time]
    commit -- no, and the stick reboots --> back
```

**How to check.**

- System > Firmware shows both partitions. **Running** marks the one that
  runs now and **Committed** the one the stick starts by default. The
  running partition shows its image name and version.
- While a trial runs, a bar at the top of every page says **Trial boot**
  and names the partition the next reboot returns to. No bar means the
  running image is the committed one.
- On the Status tab, under Stick, **Last restart** says why the previous
  start ended. "Watchdog: trial stopped answering" means nobody reached
  the new image in time. "Watchdog: the boot was not confirmed" means it
  did not finish starting.

If the stick went back to the stock firmware (your first install), you see
the stock web page in place of this one. Follow
[FLASHING.md](../FLASHING.md#if-it-does-not-come-up) from there.

**How to try again.**

1. Open System > Firmware. The new image is still in the other partition.
2. Press **Try partition N** on that partition and confirm. This does not
   reboot the stick: it only arms the trial, so the partition boots once,
   at the next reboot.
3. Press **Reboot**, under "This image" on the same page. The stick
   reboots into the new image. The fibre service drops for about two
   minutes.
4. Open the web UI **within five minutes**. Use the address the new image
   has: both images read the same stored address, so it is normally the
   same.
5. Check the line on the Status tab. When it works, press **Commit to
   this image** in the bar at the top.

If the trial goes back again although you opened the page in time, do not
commit and do not write the other partition. Take the diagnostics bundle
on the old image right away, without a power cycle: it holds the kernel
log of the failed start. Then open an issue.

The reference is ["Trial-booting it"](../FLASHING.md#trial-booting-it),
["The trial guard"](../FLASHING.md#the-trial-guard) and
["Committing"](../FLASHING.md#committing) in FLASHING.md, and
["Going back, and updating"](../../README.md#going-back-and-updating) in
the README.

## The page says "Not live", or the diagnostics download is slow

**What you see.** A bar at the top says "**Not live.** The stick has not
answered since ...", and the small state label beside the name says "No
answer". Or you pressed **Download diagnostics** and nothing seems to
happen.

**What it means.** The page asks the stick for fresh figures every
15 seconds. After 35 seconds with no answer, the page marks its figures as
old, so that old values do not look current. The figures on screen are
from the time the bar names.

**Likely causes, in order:**

1. **The stick is busy.** Its web server does one thing at a time. While it
   builds the diagnostics bundle, writes a firmware image or runs a long
   command, the other requests wait. The bar goes away by itself when the
   stick answers again.
2. **The stick is restarting.** After a reboot the page answers again in
   a little more than a minute.
3. **The path to the stick is gone.** See
   [Cannot reach the web UI](#cannot-reach-the-web-ui). Remember the trap:
   with no light on the fibre, many routers turn the SFP port off.

**About the diagnostics download.** The stick has a small processor. It
collects many files and then removes every password and masks the identity
in each of them, and the browser shows nothing until the file is ready. The
page can say "Not live" while the bundle is built. That is normal.

System > Firmware shows the version your stick runs.

- **On v1.21.0 and earlier** this can take a little more than a minute
  (65 seconds on a stick with a few settings), and the stick gives up on
  it after 60 seconds. So the download can fail although the stick is
  fine. The Download diagnostics block there says it "takes a few
  seconds": on those releases it does not. Press the button once and wait
  a minute.
- **On newer images** the bundle is made much faster, so it finishes
  well inside that minute. Press the button once and wait for the file.

If the download fails, do not press again and again: the stick does one
thing at a time, so every press waits behind the one before. Make the
bundle over ssh. The two commands are in
[DIAGNOSTICS.md](../DIAGNOSTICS.md#how-to-make-it), and they do not need
the web UI.

## Asking for help

1. **Take the diagnostics bundle while the problem is there**, before any
   reboot or power cycle: System > Logs & tools > **Download diagnostics**.
   When the Status page shows a fault, it links to that page.
   After the download, the page offers a link that opens a bug report on
   GitHub with the versions and the state filled in; you attach the file
   yourself.
2. **Look the file over before you post it.** Passwords are removed, and
   the serial number, the MAC addresses, the LOID and SSH key fingerprints
   are masked. IP addresses, VLAN IDs, the ONU-ID, the Alloc-IDs, traffic
   counters and text you typed yourself are not.
   [DIAGNOSTICS.md](../DIAGNOSTICS.md) says what is inside.
3. **Open an issue** at
   <https://github.com/AndreZiviani/odi-oss/issues> and attach the bundle.
   Add what the bundle cannot know:

   - the line type, and the OLT vendor if you know it;
   - the router behind the stick, and how it connects (VLAN, PPPoE or
     DHCP);
   - what you changed, and when;
   - what you see, and since when;
   - whether the stock firmware works on the same line.

## Where to go next

The other guides:

- [Getting started](getting-started.md): the first install and the first
  check of the line.
- [Settings, explained](settings.md): what each group of settings is for.
- [VLANs](vlans.md): the three VLAN choices, and how to find yours.
- [Glossary](glossary.md): the words, each in one or two sentences.

The reference:

- [DIAGNOSTICS.md](../DIAGNOSTICS.md): the diagnostics bundle.
- [SETTINGS.md](../SETTINGS.md): every setting and what applying it costs.
- [TOOLS.md](../TOOLS.md#link-and-provisioning-events): the log lines for
  every line event, and how to read an outage.
- [FLASHING.md](../FLASHING.md): the trial boot, committing, and recovery.
- [ACCESS.md](../ACCESS.md): the web UI, ssh, and copying files.
