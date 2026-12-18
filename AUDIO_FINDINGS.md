# EX-word (DATAPLUS 5/7) audio output findings

How sound output was enabled from homebrew on the
CASIO EX-word XD-A4800 (DATAPLUS 5), verified on real
hardware on 2026-12-18, and confirmed for the codec
procedure on the XD-N4700 (DATAPLUS 7) the same day.

This is a summary of on-device probing with a small test app
(AUProbe). It builds on prior published work; see "Credits
and sources" at the end. In particular, the codec identity
and power-pin assignment were found by following the
published DATAPLUS 6 Linux audio procedure and verifying
that the same assignment applies to DATAPLUS 5.

日本語の要約は後半にあります。

## Summary

- The audio codec is an AK464x-family part on I2C bus IIC0,
  7-bit address `0x12`.
- While homebrew runs, the codec is powered off. Two GPIO
  bits gate its power; with power off it does not answer on
  I2C at all, which is why a plain bus scan finds nothing
  (only the touch controller answers: `0x48` on DATAPLUS 5,
  `0x40` on DATAPLUS 7).
- Turn both power bits on, initialize the codec over I2C,
  release the audio clocks, switch the FSI pins, initialize
  the SH7724 FSI (port A), and feed 16-bit stereo samples
  by PIO. That produces sound.
- On exit, shut the codec down, turn the power bits back
  off, and restore every touched register. Stock dictionary
  pronunciation then works as before.

## Details

### Power

- Codec power = PCDR (`0xA4050124`) bit1 **and** PUDR
  (`0xA4050162`) bit0. Both must be set.
- In the idle snapshot both pins were already configured as
  outputs driven low, i.e. "power off" is the resting state.
- After setting both bits, `0x12` ACKs on IIC0. Verified on
  DATAPLUS 5 (scan then shows `0x12` and `0x48`) and on
  DATAPLUS 7 (scan shows `0x12` and `0x40`).

### Codec initialization

- 52 register writes over IIC0, following the published
  DATAPLUS 6 procedure (AK464x register sequence).
- I2C transfer detail that matters on this SoC: with the
  WAIT interrupt enabled, the WAIT flag must be cleared
  after it rises (at the falling edge of the 8th clock);
  for the final byte, issue STOP while WAIT is asserted,
  then clear it. Clearing WAIT too early, or never clearing
  the final byte's WAIT, makes the transfer time out.
- Shutdown is 5 writes, then power bits off.

### Clocks and FSI

- Release the stop bits for the audio clocks (FCLKACR /
  SPUCLKCR bit8, MSTPCR2 bit9).
- Switch pins PTU1/2/5 to the FSI function via PFC.
  PTU0 is the codec power GPIO; do not switch it.
- Initialize FSI port A (DO_FMT/DI_FMT `0x20`, CKG1 `0x1111`,
  CKG2 `0x1100` in the reference procedure) and feed samples
  by PIO to DODT, left/right alternating, 16-bit
  left-shifted. No DMA or interrupts are needed.
- Sample rate: with the stock DATAPLUS 5 divider
  (FCLKACR `0x157`, SRC=01, DIV=23) the rate measured
  standalone was 16000 Hz. Divider changes only latch when
  written in two steps: set the divider while stopped, then
  start. Measured standalone candidates on DATAPLUS 5:
  stock 16000 Hz, DIV5 (two-step) 64001 Hz, DATAPLUS 6
  value `0x2e` (SRC=00, DIV=46) 8042 Hz, SRC=00 DIV=23
  15748 Hz, CKG1 128fs 31999 Hz.
- Inside an app that lowers the overall clock, the real
  rate drops proportionally, so measuring the actual rate
  at startup and matching generation to it is the robust
  approach. This sample measures the rate over an RTC
  second window and lands at about 8000 Hz.
- To avoid an audible click at startup, start feeding
  silence before enabling the speaker/output stage in the
  final init writes, and ramp the first fraction of a
  second of audio.

### What did not work / dead ends

- Snapshotting registers before/after stock pronunciation
  shows no difference: the stock OS cleans up audio state
  immediately after playback.
- Scanning I2C without codec power finds only the touch
  controller. An early guess of address `0x1A` (a different
  codec used in some other dictionaries) was tested and is
  not present here.

## Credits and sources

- **hiroki147**, [exword-dp6-linux](https://github.com/hiroki147/exword-dp6-linux)
  (v0.3.0, GPL-2.0): DATAPLUS 6 Linux with working audio
  (AK464x codec + SH7724 FSI). Its published initialization
  procedure, codec address, and power-pin assignment were
  the key reference; this note records that the same
  assignment and procedure work on DATAPLUS 5, and that the
  codec procedure also works on DATAPLUS 7.
- SH7724 hardware manual, for IIC0/FSI/CPG/PFC register
  definitions.

This is an unofficial hobby project, not affiliated with
CASIO. Register values above were obtained by probing
hardware the author owns. Use at your own risk.

---

# 日本語要約

CASIO EX-word XD-A4800（DATAPLUS 5）の自作アプリから
音を出す方法のまとめです。2026-12-18に実機で確認し、
コーデック手順はXD-N4700（DATAPLUS 7）でも同日に
確認しました。

- 音声コーデックはAK464x系で、I2C（IIC0）アドレス
  `0x12` です。
- 自作アプリ実行中はコーデックの電源が切れていて、
  I2Cに応答しません。そのため普通にスキャンしても
  タッチ側（DATAPLUS 5では `0x48`、7では `0x40`）
  しか見つかりません。
- 電源はGPIOの2ビット（PCDR `0xA4050124` bit1 と
  PUDR `0xA4050162` bit0）で、両方入れると `0x12` が
  応答します。
- そのあと、公開されていたDATAPLUS 6向け手順に沿って
  コーデックを初期化（52書き込み）し、音声クロックの
  停止を解除し、FSIピンを切り替え、SH7724のFSI
  （ポートA）を初期化して、16ビット・ステレオを
  PIOで供給すると音が出ます。
- I2C転送では、WAITが立ってから消すこと、最後の
  バイトはWAIT中にSTOPを出してから消すことが大事です。
  早すぎたり消し忘れたりするとタイムアウトします。
- サンプリング周波数は、分周を「停止中に設定→起動」の
  2段階で書くと変えられます。DATAPLUS 5単体実測:
  純正16000Hz、DATAPLUS 6の値 `0x2e` で8042Hzなど。
  全体クロックを下げるアプリ内では実レートも下がるので、
  起動時に実測して合わせるのが確実です
  （このサンプルでは約8000Hzに一致）。
- 起動時のカチッという音は、無音を流してから
  スピーカー側を有効化する順番にすると解消しました。
- 終了時はコーデックを止め、電源を切り、触った
  レジスタを全部戻します。純正の発音はそのまま使えます。

謝辞: DATAPLUS 6向けLinux
[hiroki147/exword-dp6-linux](https://github.com/hiroki147/exword-dp6-linux)
で公開されていた音声初期化手順が決め手でした。
コーデックの場所と電源ピンの割り当ては、DATAPLUS 5でも
同じであることを実機で確認した、というのが今回の
成果です。非公式の趣味プロジェクトで、CASIOとは
関係ありません。自己責任でお願いします。
