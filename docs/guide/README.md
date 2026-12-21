# Guides

Plain-language pages for people who use a stick. Each guide covers one
task or one idea, in short steps, and links to the reference pages for the
detail. You do not need to be a network engineer to read them.

If you are new, read the front page first: [`README.md`](../../README.md)
says what odi-oss is, whether it will work for you and how to start.

## The guides

- [Glossary](glossary.md): the words you will meet (ONT, OLT, GPON, O5,
  OMCI, VLAN and others), each in one or two sentences.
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
- Name headings after what the reader wants to do.
- Leave out how the firmware works inside. Link the reference page
  instead.
- Say only what the code and the reference pages back.
