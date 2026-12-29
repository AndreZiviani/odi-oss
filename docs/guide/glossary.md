# Glossary

The words you meet when you replace an ISP's fibre box with a stick, each
in one or two sentences. "More" points to the guide that explains the
idea, and to the reference page with the detail. The list of guides is in
[`README.md`](README.md).

## The equipment

**ONT, ONU.** The device at your end of the fibre. It turns the light into
Ethernet for your router. The two names mean the same thing here: ISPs
usually say ONT for the box they install, and the standards say ONU. A
stick running odi-oss is an ONU.
More: [`README.md`](../../README.md#supported-hardware).

**OLT.** The device at the ISP's end of the fibre. It decides which ONUs
may join, and it configures them. When this documentation says "the OLT
asks" or "the OLT provisions", it means your ISP's equipment.
More: [`QUALIFICATION.md`](../QUALIFICATION.md#olt-lines).

**PON.** Passive optical network: one fibre from the OLT is split, with no
powered equipment on the way, to many homes. All ONUs on the split share
that fibre, so each one sends only in the time slots the OLT gives it.
The picture shows one OLT serving several homes through a splitter:

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
flowchart LR
    olt["OLT, at the ISP"] -- "one fibre" --> split{{"Splitter, no power"}}
    split --> a["ONT or stick, home 1"]
    split --> b["ONT or stick, home 2"]
    split --> c["... more homes"]
```

**GPON.** The kind of PON this firmware speaks. Other kinds exist (EPON,
XGS-PON) and are not compatible with it.
More: [`REFERENCES.md`](../REFERENCES.md) names the standards.

**SFP stick.** An ONU built into an SFP module, the small metal module
that slides into the SFP port of a router or switch. It replaces the ISP's
separate box. "The stick" in this documentation always means that module.
More: [`README.md`](../../README.md#supported-hardware).

**Host, host port.** The host is whatever the stick is plugged into: your
router, a switch, a network card or a media converter. The host port is
the stick's electrical side, facing the host, as opposed to the fibre
side.
More: [`SETTINGS.md`](../SETTINGS.md#host-port-serdes-mode).

## Joining the line

**Serial number.** The identity the OLT knows an ONU by: four characters
for the vendor and eight hexadecimal digits, for example `ABCD12345678`. The
OLT accepts only the serial numbers the ISP registered. A wrong one means
no service.
More: ["Join the line"](settings.md#join-the-line) in the settings guide;
[`SETTINGS.md`](../SETTINGS.md#settings-this-image-reads), key `GPON_SN`.

**Serial number cloning.** Setting the stick's serial number to the one
the ISP registered for your line, which is usually the one of the ISP's
ONT. The OLT then sees the stick as that ONT. Only one of the two can be
on the fibre at a time. You can try a new serial number as a trial that
goes back to the old one if the OLT refuses it.
More: [`TOOLS.md`](../TOOLS.md#identity-trialsh----the-line-identity-as-a-trial).

**PLOAM password.** A second secret some OLTs ask for after the serial
number. If the OLT refuses it, the stick is dropped again right after it
registers.
More: [`SETTINGS.md`](../SETTINGS.md#read-this-first), "A refused PLOAM
password".

**LOID.** A line identifier, with its own password, that some OLTs ask
for over OMCI. If your ISP gave you a LOID, the stick needs it.
More: [`SETTINGS.md`](../SETTINGS.md#settings-this-image-reads), keys
`LOID` and `LOID_PASSWD`.

**O1 to O7 (the ONU state).** The steps an ONU goes through to join the
line. The web UI's Status page shows the current one. **O5 is the one you
want: the stick is registered with the OLT.**

| state | name | in plain words |
|---|---|---|
| O1 | Initial | no usable light from the OLT yet: check the fibre |
| O2 | Standby | the stick receives the OLT and waits for it |
| O3 | Serial number | the OLT is asking for serial numbers |
| O4 | Ranging | the OLT accepted the stick and measures the distance to it |
| O5 | Operation | registered and working |
| O6 | POPUP | the light was lost a moment ago; the stick waits for it to return |
| O7 | Emergency stop | the OLT disabled this serial number; the laser is off |

The names are those of the GPON standard (ITU-T G.984.3). The web UI words
two of them differently. For O5 it says "In service" in the drawing of the
stick on the Status page, and the headline at the top says "The line is up"
once the services run. For O6 it says "Intermittent".

The picture below is the simple one: the usual way up, O1, O2, O3, O4, O5,
and the most common ways back down. The
[troubleshooting guide](troubleshooting.md#the-states-o1-to-o7) has the
detailed one, with the timeouts.

```mermaid
%%{init: {"themeCSS": "foreignObject div { white-space: normal !important; }"}}%%
stateDiagram-v2
    O1: O1 Initial
    O2: O2 Standby
    O3: O3 Serial number
    O4: O4 Ranging
    O5: O5 Operation, working
    O6: O6 POPUP
    O7: O7 Emergency stop
    [*] --> O1
    O1 --> O2: light from the OLT
    O2 --> O3: the OLT says how to answer
    O3 --> O4: the OLT accepts the serial number
    O4 --> O5: distance measured
    O5 --> O6: light lost
    O6 --> O5: the OLT calls the stick back
    O6 --> O1: not called back in time
    O5 --> O2: the OLT drops the stick
    O5 --> O7: the OLT disables the serial number
    O7 --> O2: the OLT enables it again
```

Left out to keep it small:

- losing the light in O2, O3 or O4 goes back to O1;
- a stick that waits too long in O3 or O4 goes back to O2;
- from O6 the OLT can also send the stick to O4, to measure the distance
  again;
- the OLT can drop the stick from O4 and O6 too, not only from O5, and it
  can disable the serial number in any state from O2 to O6.

A stick that sees the light but never gets past O3 has not been accepted
by the OLT: check the serial number first. A stick that reaches O5 and
falls back to O2 again and again is being refused after it registered:
check the PLOAM password and the other identity settings.
More: ["Not registered"](troubleshooting.md#not-registered-the-state-is-not-o5)
in the troubleshooting guide;
[`TOOLS.md`](../TOOLS.md#link-and-provisioning-events).

## Carrying the traffic

**OMCI.** The management channel the OLT uses to configure an ONU once it
is in O5: which services exist, which VLANs, which speeds. In odi-oss the
program that answers it is called `omcid`. O5 alone is not internet: the
OLT must also finish this configuration.
More: ["O5 but no internet"](troubleshooting.md#o5-but-no-internet) in the
troubleshooting guide; [`TOOLS.md`](../TOOLS.md#omcid----the-omci-stack).

**T-CONT.** An upstream "lane" on the fibre. The OLT gives each T-CONT
its time slots to send in, so a T-CONT is where the upload capacity of a
service comes from. The OLT creates them.
More: [`SWITCH.md`](../SWITCH.md#upstream-pon-queues).

**GEM port.** A numbered channel on the fibre that carries one flow of
traffic, for example internet or IPTV. Upstream, each GEM port rides on a
T-CONT. The OLT creates them over OMCI.
More: [`TOOLS.md`](../TOOLS.md#omcid----the-omci-stack).

**PPPoE, DHCP.** The two usual ways a router logs in to an ISP. PPPoE
uses a user name and a password; DHCP needs none. The router does this,
not the stick: the stick only carries the frames.
More: ["O5 but no internet"](troubleshooting.md#o5-but-no-internet) in the
troubleshooting guide.

**VLAN.** A number (the VLAN ID, 1 to 4094) carried in a tag on each
Ethernet frame, which keeps several networks apart on one cable. Many ISPs
expect internet, IPTV and voice each on its own VLAN. The stick can add
the tag, or your router can.
More: the [VLAN guide](vlans.md);
[`SETTINGS.md`](../SETTINGS.md#vlan-handling-the-stick-tags-or-the-router-does).

## Firmware and updates

**Stock firmware (OEM).** The firmware the stick is sold with. odi-oss
replaces it in one of the stick's two slots.

**Image, flashing.** An image is one complete firmware: the file you
download (`v1.21.0.tar` for the release v1.21.0), and the same thing once
it is written to the stick. Flashing means writing an image into the
stick's memory (its flash).

**Slot.** The stick's flash holds two complete firmware images, in slot 0
and slot 1. You always write the one you are not running, so the running
one stays untouched. The web UI calls a slot a "partition".
More: [the updating guide](updating.md#what-an-update-does-to-the-two-slots);
[`README.md`](../../README.md#safety-model).

**Trial boot.** Starting a newly written image once, as a test. If it
does not start, or nobody can reach it within a few minutes, the stick
restarts into the image it ran before.
More: ["Flash odi-oss safely"](getting-started.md#3-flash-odi-oss-safely)
in the getting started guide;
["Updated, now what"](updating.md#updated-now-what-commit-or-go-back) in
the updating guide; [`FLASHING.md`](../FLASHING.md#trial-booting-it).

**Commit.** Making the image you are trying the permanent one. Do it only
after you have seen it work, because it removes the automatic way back.
More: ["Updated, now what"](updating.md#updated-now-what-commit-or-go-back)
in the updating guide; [`FLASHING.md`](../FLASHING.md#committing).

**Safe mode.** A recovery start, reached by cutting the power several
times in a row, that lets you back into a stick whose password or port
setting is lost.
More: ["The safe mode"](troubleshooting.md#the-safe-mode) in the
troubleshooting guide;
[`SETTINGS.md`](../SETTINGS.md#recovery-the-safe-mode).

**Diagnostics bundle.** One file, made by the stick, with the logs and the
state of the line. It is what to attach to a bug report.
More: ["Asking for help"](troubleshooting.md#asking-for-help) in the
troubleshooting guide; [`DIAGNOSTICS.md`](../DIAGNOSTICS.md).
