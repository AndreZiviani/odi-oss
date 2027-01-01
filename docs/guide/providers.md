# Provider notes from users

Settings that users of odi-oss said worked on their own line, one section per
provider. They come from public issues and discussions of this project.

Read them as hints, not as a recipe:

- Each note is one user on one line, with the firmware of that date. The
  maintainer has not tested these lines. Newer releases may behave
  differently.
- VLAN numbers can differ from line to line, even with the same provider.
- Serial numbers, passwords, LOIDs and the identity values of the provider's
  unit are yours alone. Use those of your own line. None are listed here.
- Try the [trial boot](updating.md) first, and keep the firmware that works
  in the other partition.

The three main VLAN choices named below are under Config > VLAN, "What does
your router send?", and are explained in the [VLAN guide](vlans.md). The
identity fields are described in
[Settings, explained](settings.md).

Had a line that works, and it is not here or is out of date? Open an issue
with the provider, the firmware version and the settings.

## AT&T

Reported in November and December 2026.

The provider may require 802.1X. It runs on your router, not on the stick: the
stick only has to pass the login frames. This page does not cover the login
credentials.

Two VLAN setups that a user confirmed:

- **Untagged, the stick adds the VLAN**, with 802.1X EAPOL without the service
  tag turned on, and the VLAN forward operation override left empty. The
  802.1X exchange completed and the router received it untagged. The VLAN ID
  on that line was 2. Firmware v1.17.0, 2026-11-16,
  [issue 301](https://github.com/AndreZiviani/odi-oss/issues/301).
- **Automatic, the stick follows the OLT**, with 802.1X EAPOL without the
  service tag turned on. 802.1X authenticated after a reboot, and the router
  sends untagged. Firmware v1.21.0-beta.9, 2026-12-14,
  [issue 526](https://github.com/AndreZiviani/odi-oss/issues/526). On this
  line the other VLANs the router tags are dropped in this mode.

Another user wrote a full walk-through for v1.19.0 (2026-11-24, updated
2026-11-29),
[discussion 516](https://github.com/AndreZiviani/odi-oss/discussions/516). It
takes the serial number, model, hardware and software versions from the
reader's own equipment, and gives fixed values for the PLOAM password, the
vendor product code and the OMCC version. It says the stick works only with the standard GPON
variant of the service, not the alternative optics one. The maintainer has not
checked the guide.

Not working yet, as of 2026-12-12: taking the VLAN priority from the DSCP mark.
The rules of the provider's OLT ask for it, and on that line the stick uses
priority 0 for all traffic
([issue 526](https://github.com/AndreZiviani/odi-oss/issues/526)).

## MTS (Russia)

- The router gets its address by DHCP. VLAN ID 30 and priority 0 in the
  stick's manual VLAN settings. Firmware v1.8.0, 2026-10-21,
  [issue 42](https://github.com/AndreZiviani/odi-oss/issues/42).
- The line has six upstream services, which older firmware (v1.2.2-beta.1)
  did not handle. The user confirmed v1.3.0 on 2026-10-13.

Not confirmed: releases from v1.9.0 on should work with any priority value,
but the user did not report back on that.

## O2

- The router tags VLAN 196, and the stick is set to **Tagged with the VLAN,
  the stick passes it on**. The user confirmed it on 2026-12-21, and a bundle
  from v1.23.0 on 2026-12-25 showed traffic both ways
  ([issue 669](https://github.com/AndreZiviani/odi-oss/issues/669); the
  provider is named in
  [issue 630](https://github.com/AndreZiviani/odi-oss/issues/630)).

Not confirmed: **Automatic** on this line. The maintainer wrote in the issue on
2026-12-25 that a fix then in progress makes that mode expect VLAN 7 from the
router, not 196. Nobody there has reported trying it.

## One Hungary (formerly Digi)

The router logs in with PPPoE and sends untagged.
[Issue 530](https://github.com/AndreZiviani/odi-oss/issues/530).

- v1.19.0, 2026-11-27: **Untagged, the stick adds the VLAN**, VLAN ID 924,
  priority 0. The default setting did not work.
- v1.21.0, 2026-12-23: **Automatic** also worked, with VLAN 924 read from the
  provider. It was tested for a few minutes, then the user went back to the
  manual setting.

VLAN 904 also appears on the line. It is not the internet service.

## Openreach

- **Untagged, the stick adds the VLAN**, VLAN ID 101, works. Firmware v1.24.0,
  2026-12-31, and v1.25.0-beta.5, 2027-01-01,
  [issue 738](https://github.com/AndreZiviani/odi-oss/issues/738).

The automatic mode is under investigation in the same issue.

## SilkNet (Georgia)

Firmware v1.21.0-beta.4 on 2026-12-10, and v1.21.0 on 2026-12-16,
[issue 589](https://github.com/AndreZiviani/odi-oss/issues/589).

- **Untagged, the stick adds the VLAN**, VLAN ID 100.
- The stick kept dropping out of O5 until the ONU vendor id
  (`ONU_VENDOR_ID`) was set to the value the stock firmware's settings held.
  The hardware version was also set from those settings, with the ONU
  identity switch on.

## Stadtwerke Osnabrück (Germany)

- The router tags VLAN 7 for PPPoE, and the stick passes it on (**Tagged with
  the VLAN, the stick passes it on**). Firmware v1.21.0, 2026-12-21, relayed
  in [issue 530](https://github.com/AndreZiviani/odi-oss/issues/530).

Not confirmed: **Automatic** on this line with later releases.

## stc (Saudi Arabia)

Firmware v1.20.0-beta.1, 2026-11-30,
[issue 535](https://github.com/AndreZiviani/odi-oss/issues/535). The stick
reached O5 and stayed there through reboots.

- The GPON serial number of the user's own provider unit, and the ONU identity
  switch on with that unit's model, software version and hardware version.
- The PLOAM password was the LOID of the user's own line, typed as text, even
  though the provider's unit showed the password as empty. See
  [A refused PLOAM password](../SETTINGS.md#read-this-first).
- The router tags VLAN 10 and logs in with PPPoE. No VLAN setting was changed
  on the stick.

Not confirmed: the second service on VLAN 11 (voice) was not used.

## Türk Telekom and TurkNet (Turkey)

TurkNet runs over Türk Telekom's fibre. VLAN numbers differ between the reports
below, so check your own.

- Türk Telekom,
  [issue 639](https://github.com/AndreZiviani/odi-oss/issues/639),
  v1.22.0-beta.1, 2026-12-21: both **Untagged, the stick adds the VLAN** with
  VLAN ID 268, and **Automatic** with the router on VLAN 35, worked. Before
  this release upload did not work on that line. The user confirmed the
  problem solved on 2026-12-28.
- TurkNet,
  [issue 532](https://github.com/AndreZiviani/odi-oss/issues/532),
  v1.20.0-beta.1, 2026-11-29: ONU identity switch on, and the provider set the
  service up with no manual VLAN. PPPoE on the router. v1.19.0 capped upload
  at about 10 Mbit/s on that line. The host port was set to HiSGMII for the
  user's media converter.
- TurkNet,
  [issue 552](https://github.com/AndreZiviani/odi-oss/issues/552),
  v1.25.0-beta.4, 2026-12-31: `OMCC_VER` 128 and 176 both reached O5 with
  both services. The router tagged the VLAN that goes on the fibre (2171 on
  that line).

Not confirmed: v1.25.0-beta.5 with `OMCC_VER` 176 applies the provider's own
VLAN rules, and the maintainer expects that the router then has to use VLAN 35.
Nobody had reported it on 2026-12-31. Beta.3 with 176 made the stick unreachable, do not use that release.

## VNPT

Internet on VLAN 11 (PPPoE) and TV on VLAN 12. The live TV stream arrives on a
third VLAN, 9, which appears nowhere in what the OLT sends.

- The router tags everything: **Tagged with the VLAN, the stick passes it
  on**. IGMP snooping off on the stick. The router merges VLAN 9 and VLAN 12
  for its IGMP proxy. The user posted the whole router setup. Firmware
  v1.20.0 (with the user's own web page changes), 2026-12-12,
  [issue 593](https://github.com/AndreZiviani/odi-oss/issues/593).
- **Automatic** dropped the TV stream on this line with that release.

Not confirmed: the *Multicast VID* setting of newer releases
([VLAN guide](vlans.md#settings-for-unusual-lines)) on this line.

## Lines with two VLAN tags (QinQ)

The provider puts an outer VLAN on top of the service VLAN. Reported in
[issue 520](https://github.com/AndreZiviani/odi-oss/issues/520), opened by a
Dawiyat user. The tests were by a second user of that thread,
who did not name a provider. The outer VLAN there was 1001 and the inner one
100.

- The stick can add the outer VLAN, or both. See
  [two tags, and the OLT adds neither](vlans.md#two-tags-and-the-olt-adds-neither).
  Adding both worked at full speed on v1.25.0-beta.1 and beta.2, 2026-12-28
  and 2026-12-29. Adding only the outer one worked on 2026-12-29.
- Keep the OMCC version at 128 there. In November 2026, setting 160 or 176
  broke the connection on that line. Support for the extended messages of 176
  came later, in v1.25.0-beta.3, and was not tried again there.
- v1.18.1 capped upload at about 10 Mbit/s. v1.20.0-beta.1 fixed it.

## Related

- [When something does not work](troubleshooting.md)
- [The diagnostics bundle](../DIAGNOSTICS.md), which you can attach to an
  issue
