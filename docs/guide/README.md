# Guides

Plain-language pages for people who use a stick. Each guide covers one
task or one idea, in short steps, and links to the reference pages for the
detail. You do not need to be a network engineer to read them.

If you are new, read the front page first: [`README.md`](../../README.md)
says what odi-oss is, whether it will work for you and how to start.

## The guides

Read them in this order the first time. Later, open the one you need.

- [Glossary](glossary.md): the words you will meet (ONT, OLT, GPON, O5,
  OMCI, VLAN and others), each in one or two sentences.
- [Getting started](getting-started.md): from a stick with the stock
  firmware to working internet, step by step: what you need, the safe
  install, the first login, the line identity, the VLAN choice and the
  check that it works.
- [Reach the stick from your network](router.md): the address and NAT rule
  for OPNsense, pfSense, MikroTik, OpenWrt, UniFi and a Linux or Proxmox
  host.
- [Settings, explained](settings.md): a map of the Config tab. Which
  settings most people change, which to leave alone, and what saving a
  change costs.
- [VLANs](vlans.md): what a VLAN tag is, the three ways the stick can
  handle it, and how to find the one your line needs.
- [Provider notes from users](providers.md): settings that users said worked,
  by provider, with the date, the firmware version and the thread.
- [When something does not work](troubleshooting.md): by what you see. No
  light, not registered, O5 but no internet, drops, a web UI that cannot
  be reached, the safe mode, and how to ask for help.
- [Updating, going back, and keeping your settings](updating.md): how to
  learn about a new release, install it as a trial, commit it or go back,
  and return to the stock firmware.
- [Monitoring without Prometheus](monitoring.md): watch the line with
  Uptime Kuma, Home Assistant or Telegraf.
- [The diagnostics bundle](../DIAGNOSTICS.md): the one file to attach to a
  bug report. How to make it, what is in it, what it hides.

## When a guide is not enough

The reference pages are complete and detailed. The ones a user needs most:

- [`FLASHING.md`](../FLASHING.md): installing, the trial boot, committing,
  and recovery.
- [`ACCESS.md`](../ACCESS.md): logging in, passwords and SSH keys, copying
  files.
- [`SETTINGS.md`](../SETTINGS.md): every setting, and what applying it
  costs.
- [`QUALIFICATION.md`](../QUALIFICATION.md): which sticks, routers and
  lines were checked, and how to add yours.

The full list is in [`README.md`](../../README.md#documentation).

## Writing a guide

For contributors. A guide goes in this directory, one topic per file, and
gets one line in the list above.

- Write for a home user who knows a router's web page, not for an
  engineer. Many readers are not native English speakers: short sentences,
  common words, active voice.
- Explain a term the first time, or link it to the [glossary](glossary.md).
- Link another guide where it explains what you only mention, at the first
  mention in a section.
- Name an ONU state by its number and its name in the GPON standard
  (G.984.3), as the [glossary](glossary.md#joining-the-line) does: O5 is
  "Operation". Where the text says what the web UI shows, use the web UI's
  own words ("The line is up").
- Name headings after what the reader wants to do.
- Leave out how the firmware works inside. Link the reference page
  instead.
- Say only what the code and the reference pages back.
