# EX Sample — sound + no-dim sample for EX-word

A small sample app for the CASIO EX-word that shows two
things homebrew was not supposed to be able to do,
verified on real hardware:

1. **Play sound** from a homebrew app (the stock system
   gives homebrew no audio API).
2. **Keep the screen bright** past the stock 30-second
   dimming.

An original picture (starry sky, moon, drifting music
notes, waveform bars) stays on screen with a big
elapsed-seconds counter — past 30 s it says
"PAST 30 S - STILL BRIGHT!" — while an original short
melody loops in stereo, panning left and right.

日本語の説明は [README.ja.md](README.ja.md) にあります。
How it works, in detail, is in
[HOW_IT_WORKS.md](HOW_IT_WORKS.md) (Japanese, with an
English summary). The technical write-up is in
[AUDIO_FINDINGS.md](AUDIO_FINDINGS.md).

## Controls

- **Page up / Page down**: volume (0–5, default 3)
- **Power key** (or Back): exit, with full restore
- **Closing the lid**: exit, with full restore

On exit the codec is shut down, its power bits are
turned back off, every touched register is restored and
the anti-dim mask is removed, so stock dictionary
pronunciation and dimming behave as before. If audio
cannot be started, the app still runs silently and says
so on screen.

## How it works

- Audio (`src/exaudio.c`): the codec is an AK464x-family
  part on IIC0 at `0x12`, powered off while homebrew
  runs. Two GPIO bits (PCDR bit1 + PUDR bit0) turn its
  power on; then codec initialization over I2C, audio
  clock release with a two-step divider write, FSI pin
  switching, SH7724 FSI (port A) initialization and PIO
  sample supply produce sound. The sample rate is
  measured at startup over an RTC second window (about
  8000 Hz on DATAPLUS 5) rather than assumed, and
  silence is fed before the speaker stage is enabled so
  startup does not click. Details and dead ends are in
  [AUDIO_FINDINGS.md](AUDIO_FINDINGS.md).
- Anti-dim (`src/main.c`): stock dimming runs under the
  RTC periodic interrupt, so only that interrupt is
  masked (IMR10 bit1) while the app runs and unmasked
  on exit. The lid switch is polled instead.
- The picture, melody and tiny 5×7 font are original to
  this sample and drawn/synthesized in code. No ROM,
  BIOS, font file or other external asset is included.

## Supported models

- **DATAPLUS 5 (XD-A4800)**: audio procedure and
  anti-dim verified on real hardware (2026-12-18).
  This sample app itself was also run on the device
  the same day: the music played (AUDIO read 8042 Hz),
  the picture displayed, the screen stayed bright
  past 30 s, and Power key / Back key / closing the
  lid all exited cleanly.
- **DATAPLUS 7 (XD-N4700)**: the codec power/init
  procedure was confirmed on real hardware the same
  day; this sample has not been run on it yet.
- DATAPLUS 6 is the generation the precedent below
  targeted; untested here. DATAPLUS 8 and later
  reportedly do not run homebrew at all.

## Build

Needs devkitSH4 (with libdataplus):

```
export DEVKITPRO=<path to devkitPro>
export DEVKITSH4=$DEVKITPRO/devkitSH4
export PATH=$DEVKITPRO/tools/bin:$DEVKITSH4/bin:$PATH
make app
```

This produces `build/ja/EXSMP/` (APPID `EXSMP`), which
can be installed with libexword like other EX-word
homebrew. Built with `-O1 -fno-ivopts` (the SH gcc 8.3
in devkitSH4 has miscompiled loops at higher `-O`
levels before).

## Credits and sources

- **hiroki147**,
  [exword-dp6-linux](https://github.com/hiroki147/exword-dp6-linux)
  (GPL-2.0): DATAPLUS 6 Linux with working audio. Its
  published codec identity, address, power-pin
  assignment and initialization procedure were the key
  reference; this sample records that the same
  assignment and procedure work on DATAPLUS 5 (and the
  codec procedure on DATAPLUS 7).
- SH7724 hardware manual, for IIC0/FSI/CPG/PFC/INTC
  register definitions.
- The exword-template / libdataplus homebrew
  environment this builds on.

## License

GPL-2.0 (see [COPYING](COPYING)), following the
precedent this builds on.

This is an unofficial hobby project, not affiliated
with CASIO. Register values were obtained by probing
hardware the author owns. Use at your own risk.
