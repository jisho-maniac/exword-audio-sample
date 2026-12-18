# EX-word自作アプリで音を出し、画面を暗くしない方法

CASIO EX-wordの自作アプリ（追加コンテンツ）で、

1. **音を出す**（純正の仕組みでは自作アプリに音声APIがない）
2. **画面を暗くしない**（純正では約30秒で暗転する）

ための実現方法を、実機で確認した手順として詳細に記します。
このサンプルアプリ（EX Sample、APPID `EXSMP`）は、その
実演です。絵も音楽も自作で、外部素材は含みません。

- 実機確認: 2026-12-18、DATAPLUS 5（XD-A4800）で音楽・
  表示・30秒を過ぎても暗転しないこと・電源キー／戻る
  キー／蓋閉じでの終了を確認済みです。
- DATAPLUS 7（XD-N4700）は、コーデックの電源・初期化
  手順のみ同日に実機確認済みです。このサンプル自体は
  まだ動かしていません。
- DATAPLUS 6は下記の先行例の対象世代で、こちらでは
  未確認です。DATAPLUS 8以降は自作アプリ自体が
  動かないと言われています。

English summary is at the end of this file.

## 全体の流れ

音声は次の順序で立ち上げます（実装は `src/exaudio.c`）。

1. 触るレジスタの元の値を全部保存する
2. 音声クロックの分周を2段階書き込みで設定し、停止
   ビットを解除する
3. FSIピンをPFCで切り替える
4. FSI（ポートA）を初期化する
5. GPIOの2ビットでコーデックの電源を入れる
6. I2C（IIC0）でコーデックを初期化する。ただし最後の
   2書き込み（スピーカー側の有効化）は保留する
7. FSIのFIFOに無音を詰めてクロックを回し始める
8. 無音が流れている状態で、保留した最後の2書き込みを
   行う（起動時のカチッという音の対策）
9. サンプリング周波数をRTCの1秒窓で実測し、生成側を
   その値に合わせる
10. 以後はPIOで16ビット・ステレオのサンプルをFIFOへ
    供給し続ける

終了時は逆順に、コーデック停止の5書き込み→電源OFF→
触ったレジスタの全復元を行います。純正の発音も暗転も
元通りになります。どこかで失敗した場合は無音で動き
続け、アプリは落ちません（無音フォールバック）。

## 1. 音声チップの居場所と電源

- 音声コーデックは**AK464x系**で、I2Cバス**IIC0**
  （ベース `0xA4470000`）の7ビットアドレス **`0x12`**
  にいます。
- 自作アプリ実行中はコーデックの**電源が切れていて**、
  I2Cに応答しません。そのため普通にバスをスキャン
  してもタッチ側（DATAPLUS 5では `0x48`、DATAPLUS 7
  では `0x40`）しか見つかりません。これが長らく
  「自作アプリでは音が出せない」と思われていた理由の
  一つです。
- 電源はGPIOの2ビットで、**両方**入れる必要があります。

  | レジスタ | アドレス | ビット |
  |---|---|---|
  | PCDR | `0xA4050124` | bit1 |
  | PUDR | `0xA4050162` | bit0 |

- 待機状態では両ピンとも出力・Low（＝電源OFF）が
  定常状態でした。両ビットを立てると `0x12` がACKを
  返します。DATAPLUS 5ではスキャン結果が `0x12` と
  `0x48`、DATAPLUS 7では `0x12` と `0x40` になることを
  実機で確認しました。つまり電源ピンの割り当ては
  両世代で同じです。
- 電源を入れた直後は少し待ち（このサンプルでは
  ループ待ち）安定させてから初期化します。終了時は
  停止書き込みのあと、元の値に戻して電源を切ります。

## 2. コーデック初期化（52書き込み）とWAIT方式

初期化は、公開されていたDATAPLUS 6向け手順に沿った
AK464x系のレジスタ列です。合計**52書き込み**で、
内訳は次の通りです（値の一覧は `src/exaudio.c` の
`codec_init_tbl` と `codec_final_tbl` にあります）。

- 先頭50書き込み: 共通の初期化
- 51番目: `00=D4`（スピーカー／ライン出力／DAC電源）
- 52番目: `02=B1`（スピーカー信号選択、最終書き込み）

停止は5書き込み（`02=21, 02=01, 00=40, 01=00, 00=00`）
のあと電源OFFです。

各書き込みはIIC0で `[0x24][レジスタ][値]`＋STOPの形
です（`0x24` は `0x12` を左へ1ビット＋書き込み）。
ここでSH7724のIIC0特有の注意があります。

### WAIT方式の注意（ここで一度つまずきました）

- WAITEを有効にした場合、WAITフラグは**立ってから**
  消さなければなりません（8クロック目の立ち下がりで
  立ちます）。立つのを待たずに先に消すと転送が
  進みません。
- 最後のバイトは、WAITが立っている間にSTOPを出して
  からWAITを消します。最後のWAITを消し忘れても
  タイムアウトします。
- WAITを消す書き込みでは、AL／TACKは「1を書くと
  保持」なので、読み取った値のAL／TACKビットを
  残して書きます（このサンプルでは `ICSR = st & 0x0C`）。
- セットアップ順序も大事です。まずICE=1にしてから
  ICIC／ICCL／ICCHを設定します（ICE=0のまま書くと
  無視され、クロックが出ません）。このサンプルでは
  ICCR=`0x91`（ICE=1）→ ICIC=`0x0E`（ALE|TACKE|WAITE）
  → ICCL=`0xAF`、ICCH=`0x9B` → ICSRクリア →
  ICCR=`0x94` でスタート、という順です。
- バスが空いていないときは何も触らずに失敗として
  返します。転送のたびにIIC0レジスタの元の値を保存し、
  終わったら復元します。タッチ側とIIC0を共有している
  ので、この復元を怠るとタッチ等に影響しかねません。
- NACKやタイムアウト時はSTOPを試み、それでもバスが
  解放されなければICE=0で強制解放します。

## 3. クロックと分周（2段階書き込み）

関係するCPGレジスタは次の3つです。

| レジスタ | アドレス | 役割 |
|---|---|---|
| FCLKACR | `0xA4150008` | 音声クロックの源と分周。bit8が停止 |
| MSTPCR2 | `0xA4150038` | bit9がSPU停止 |
| SPUCLKCR | `0xA415003C` | bit8が停止 |

立ち上げ時は、FCLKACR／SPUCLKCRのbit8とMSTPCR2の
bit9を下ろして停止を解除します。

### 分周は2段階で書かないと効きません

サンプリング周波数を決める分周（FCLKACRのSRC／DIV）は、
**停止中に設定してから起動する**2段階書き込みで
なければ反映されません。1回の書き込みで変えたつもり
でも、実レートは変わりませんでした。手順は次の通りです。

```
FCLKACR = 設定値 | 0x100   // 停止したまま設定
（少し待つ）
FCLKACR = 設定値           // 起動
```

### 実測値（DATAPLUS 5、単体測定、2026-12-18）

候補を切り替えて無音の消費フレームを数えた実測です。

| 候補 | 設定 | 実測 |
|---|---|---|
| A stock | 純正値 `0x157`（SRC=01、DIV=23）の停止解除のみ | 16000 Hz |
| B DIV5 | DIV=5へ2段階書き込み | 64001 Hz |
| C DP6 2e | DATAPLUS 6の値 `0x2e`（SRC=00、DIV=46） | 8042 Hz |
| D SRC0 | SRC=00、DIV=23 | 15748 Hz |
| E CKG128 | 純正分周＋FSIのCKG1を128fsに | 31999 Hz |

BがAのちょうど4倍になったことで、2段階書き込みで
分周が効くことが確定しました。

### 実測して合わせるのが確実です

全体のクロックを下げるアプリの中では、実レートも
比例して下がります。決め打ちの公称値で音を生成すると、
生成と消費がずれて音が震えたり途切れたりします。
このサンプルでは起動時に次のように実測します。

- まず候補C（約8000Hz級）を試し、RTCの秒境界で
  1秒窓を取り、その間に消費されたフレーム数を数える
  （FIFO残量の変化で補正）。
- 7000〜12000Hzに入ればそのまま採用する（測定済みの
  状態がそのまま稼働状態なので、再初期化は不要）。
- 外れたら残りの候補も同じ方法で測り、8000〜22050Hz
  の中で一番小さいものを選ぶ。なければ8000Hz未満で
  一番速いもの、それもなければ一番小さいものを選ぶ。
  勝者は最初から手順をやり直して、確実な状態で
  鳴らす。
- どれも測れなければ無音フォールバックにする。

生成側（メロディの音程と長さ）は、実測した周波数を
基準に計算します。

## 4. ピン切り替えとFSI供給

- FSIのピンはPFCで切り替えます。PUCR
  （`0xA4050142`）でPTU1／PTU2／PTU5をFSI機能
  （function 00）にします。このサンプルでは元の値に
  `~0x0C3C` のマスクを掛けています。
- **PTU0はコーデック電源のGPIOなので切り替えない**
  でください。
- FSIはSH7724のポートA（ベース `0xFE3C0000`）です。
  主なレジスタは次の通りです。

  | レジスタ | オフセット | 設定 |
  |---|---|---|
  | DO_FMT | `0x0000` | `0x20`（24bit PCM、左詰め） |
  | DOFF_CTL | `0x0004` | FIFOクリア等 |
  | DOFF_ST | `0x0008` | FIFO残量（bit8から9ビット） |
  | DI_FMT | `0x000C` | `0x20` |
  | CKG1 | `0x0018` | `0x1111`（256fs／64fs）。候補Eのみ `0x2111` |
  | CKG2 | `0x001C` | `0x1100` |
  | DODT | `0x0024` | サンプル供給口 |
  | CLK_RST | `0x0210` | クロック開始／停止 |
  | SOFT_RST | `0x0214` | ソフトリセット |
  | FIFO_SZ | `0x0218` | FIFOサイズ |

- 初期化の順序は、CLK_RST→SOFT_RSTの手順→
  DO_FMT／DI_FMT／CKG1／CKG2設定→CLK_RSTを止めた
  まま、です（正確な値は `src/exaudio.c` の
  `fsi_init_ckg()` にあります）。
- サンプル供給はDMAも割り込みも使わず、PIOでDODTへ
  書くだけです。左、右の順に交互に、16ビット
  サンプルを左へ8ビット寄せて書きます
  （`DODT = (uint16_t)sample << 8`）。FIFO残量を
  DOFF_STで見て、空きの分だけ供給します。
- FIFOサイズはFIFO_SZから読み取り、満杯直前まで
  詰めます（このサンプルでは上限から4フレーム手前）。

## 5. クリック音の対策

初期化52書き込みを一気に実行すると、起動時に
「カチッ、カチッ」という音が出ました。最後の2書き込み
（`00=D4` と `02=B1`）が、FSIクロックと無音供給の
開始前にスピーカー側を有効化してしまうためです。

対策は順序を変えるだけです。書き込み値と最終状態は
同じです。

1. 先頭50書き込みを実行する
2. FIFOに無音を詰めてFSIクロックを開始し、無音を
   供給しながら落ち着かせる
3. `00=D4` を書く。無音供給のまま少し待つ
4. `02=B1` を書く。無音供給のまま少し待つ
5. 音楽の最初の約0.25秒は音量を徐々に上げる

これで起動時のクリックは解消しました（DATAPLUS 5
実機確認済み）。

## 6. 暗転対策（RTC PRIマスク）

- 純正の約30秒暗転は、RTC周期割り込み（PRI）で
  動いています。その割り込みだけをマスクすれば、
  画面は暗くなりません。
- マスクはIMR10（`0xA40800A8`）のbit1です。IMR10へは
  「1を書いたビットだけが効く」ので、`IMR10 = 0x02`
  と書きます。解除はIMCR10（`0xA40800E8`）へ `0x02`
  を書きます。
- 入口で既にマスクされていた場合は、自分のものでは
  ないので終了時も外しません。実行中は定期的に
  マスクを再主張します（誰かに外されても戻すため）。
- 注意: PRIをマスクしている間は、蓋を閉じたときの
  純正の画面オフも働きません。蓋の開閉は自分で
  ポーリングする必要があります（次項）。
- 終了時にマスクを外せば、純正の暗転は元通りです。

なお、割り込み全体を止める方法（SR.IMASK）でも暗転は
止まりますが、蓋閉じや自動電源オフまで止めてしまう
ので、PRIだけをマスクする方法がよいです。

## 7. 蓋閉じ検出

- 蓋スイッチはPSDR（`0xA405013E`）のbit4で、
  開いていると1、閉じると0です。
- ポーリングで見ます。ただし、**開いている状態を
  一度見てから**監視を有効にします。機種によって
  極性が逆だった場合に、起動直後に終了してしまう
  事故を避けるためです。
- 閉じた状態が一定回数続いたら（このサンプルでは
  2000ポーリング）、電源キーと同じ終了経路に入り
  ます。セーブが必要なアプリでは、この経路で保存
  してから終了してください。

## 8. 終了戻り値は -2

`main()` の戻り値に注意してください。

- **`return -2;` が「純正OSへ戻る終了」**です。
  テンプレートや実機確認済みの自作アプリは皆これを
  使っています。
- `return 0;` を返すと、OSが `main()` を呼び直します。
  このサンプルでも最初は0を返していて、電源キー／
  戻るキー／蓋閉じのどれでも「一瞬止まってまた
  最初から始まる」状態になりました（2026-12-18実機で
  発生し、-2に直して解消）。

終了処理の順序は、音声の停止と全復元→暗転マスク
解除→`return -2;` です。

## 9. ビルド時の注意

### `_etext` の整列

リンカスクリプトは `_etext` を整列しません。起動時の
`__copy_data` が `_etext` から `mov.l` で `.data` を
コピーするため、`.rodata` の末尾が奇数アドレスだと
`main()` の前に落ちて、タイトルすら出ません。

対策として、4バイト整列したダミーを `.rodata.zzalign`
セクションに置きます（`src/exaudio.c` の
`etext_align_pad`）。ビルドのたびに
**`_etext % 4 == 0`** を確認してください。

### コンパイラの最適化

devkitSH4のSH gcc 8.3は、高い `-O` でループを
誤コンパイルしたことがあります。このサンプルは
`-O1 -fno-ivopts` でビルドしています。また
`--gc-sections` を付けた初回ビルドが画面表示前に
落ちたため、付けていません。

### ファイル名は8.3形式

microSDのFATはファイル名を8.3形式に切り詰めます。
長い名前で保存すると、別の名前のつもりが同じ名前に
潰れて衝突します。SDへ書くファイルは最初から
8.3ちょうど（例: `AUHHMMSS.TXT`）の名前にして
ください。このサンプル自体はSDへ書きませんが、
調査用アプリで実際に踏んだ落とし穴です。

### その他

- APPIDは英大文字5文字です（このサンプルは `EXSMP`）。
- 画面の右端には純正のタッチボタン列が重なるので、
  内容はx=460より左に収めると安全です。
- 使えるRAMは約2.3MB、BSS／スタックは窮屈です。
  大きなバッファはmalloc側に置いてください。

## 10. 行き止まり（やっても分からなかったこと）

調査の過程で、次は実機で確かめて「駄目だった」もの
です。同じ道を辿らなくて済むよう残しておきます。

- **純正発音の前後でレジスタ差分を取る**: 音声関係
  157レジスタを発音前後で撮影しても差分はゼロでした。
  純正OSは再生後に音声まわりを即座に初期化して
  しまうため、設定は残りません。発音直後に急いで
  撮影しても同じでした。
- **電源を入れずにI2Cをスキャンする**: タッチ側
  （DATAPLUS 5では `0x48`）しか応答しません。
  コーデックは電源OFFで沈黙しています。
- **アドレス `0x1A` の推測**: 別の電子辞書で使われて
  いるコーデックのアドレスとして候補に挙がりましたが、
  この機種では応答がありませんでした。居場所は
  `0x12` です。
- **分周の1回書き込み**: 値を書いても実レートは
  変わりません。2段階書き込みが必要です（3項）。
- **公称値決め打ちの生成**: 実レートとずれると音が
  震えます。実測して合わせてください（3項）。

## 謝辞と出典

- **hiroki147** さん、
  [exword-dp6-linux](https://github.com/hiroki147/exword-dp6-linux)
  （v0.3.0、GPL-2.0）: 音の出るDATAPLUS 6向けLinux。
  公開されていたコーデックの正体（AK464x系）・
  アドレス `0x12`・電源ピンの割り当て・初期化手順が
  決め手でした。今回の成果は、同じ割り当てと手順が
  DATAPLUS 5でも使えること（コーデック手順は
  DATAPLUS 7でも）を実機で確認し、暗転対策や
  クリック対策、実測によるレート合わせと合わせて
  サンプルとしてまとめたことです。
- SH7724ハードウェアマニュアル: IIC0／FSI／CPG／
  PFC／INTCのレジスタ定義。
- 土台になっているexword-template／libdataplusの
  自作アプリ環境。

非公式の趣味プロジェクトで、CASIOとは関係ありません。
レジスタ値は作者所有の実機を調べて得たものです。
自己責任でお願いします。ライセンスはGPL-2.0です
（[COPYING](COPYING) 参照）。

---

# English summary

How to play sound and keep the screen bright from
homebrew on the CASIO EX-word, verified on real
hardware (DATAPLUS 5 / XD-A4800, 2026-12-18; the codec
procedure also on DATAPLUS 7 / XD-N4700 the same day).
This sample app (EX Sample, APPID `EXSMP`) demonstrates
both with an original picture and melody; no external
assets are included.

- **Codec**: AK464x-family part on IIC0 at 7-bit
  address `0x12`. It is powered off while homebrew
  runs, so a plain I2C scan finds only the touch
  controller (`0x48` on DATAPLUS 5, `0x40` on
  DATAPLUS 7). Power is two GPIO bits, both required:
  PCDR (`0xA4050124`) bit1 and PUDR (`0xA4050162`)
  bit0. With both set, `0x12` ACKs on both generations.
- **Codec init**: 52 register writes over IIC0
  (`[0x24][reg][val]` + STOP), following the published
  DATAPLUS 6 procedure; shutdown is 5 writes, then
  power off. IIC0 detail that matters: clear the WAIT
  flag only after it rises (falling edge of the 8th
  clock); for the final byte, issue STOP while WAIT is
  asserted, then clear it. Set ICE=1 before writing
  ICIC/ICCL/ICCH (here ICCR=`0x91`, ICIC=`0x0E`,
  ICCL=`0xAF`, ICCH=`0x9B`, then ICCR=`0x94` to start).
  Save and restore the IIC0 registers on every
  transfer; the bus is shared with the touch side.
- **Clocks**: release FCLKACR (`0xA4150008`) bit8,
  SPUCLKCR (`0xA415003C`) bit8 and MSTPCR2
  (`0xA4150038`) bit9. Divider changes only latch with
  a two-step write: set FCLKACR with bit8 set (stopped),
  wait, then write it again running. Measured
  standalone on DATAPLUS 5: stock `0x157` 16000 Hz,
  DIV5 two-step 64001 Hz, DATAPLUS 6 value `0x2e`
  8042 Hz, SRC=00 DIV=23 15748 Hz, CKG1 128fs
  31999 Hz. Inside an app that lowers the overall
  clock the real rate drops proportionally, so measure
  the actual rate at startup (here: consumed silence
  frames over an RTC second window, candidate C first,
  about 8000 Hz) and match generation to it.
- **Pins and FSI**: switch PTU1/2/5 to the FSI function
  via PUCR (`0xA4050142`, mask `~0x0C3C`); PTU0 is the
  codec power GPIO, do not switch it. FSI port A
  (base `0xFE3C0000`): DO_FMT/DI_FMT `0x20`, CKG1
  `0x1111` (256fs/64fs), CKG2 `0x1100`. Feed 16-bit
  stereo by PIO to DODT (`0x0024`), left/right
  alternating, each sample shifted left 8 bits; watch
  FIFO level in DOFF_ST (`0x0008`). No DMA or
  interrupts needed.
- **Click fix**: hold back the last two init writes
  (`00=D4`, then `02=B1`) until FSI silence is
  clocking, settle with silence between them, and ramp
  the first ~0.25 s of audio. Same values and final
  state; only the order changes.
- **Anti-dim**: stock 30 s dimming runs under the RTC
  periodic interrupt. Mask only IMR10 (`0xA40800A8`)
  bit1 (`IMR10 = 0x02`; only 1 bits take effect),
  reassert periodically, unmask via IMCR10
  (`0xA40800E8`) on exit, and do not unmask if it was
  already masked on entry. While masked, stock
  lid-close screen-off does not work, so poll the lid.
- **Lid**: PSDR (`0xA405013E`) bit4, open=1, closed=0.
  Arm monitoring only after the open state has been
  seen (polarity safety), debounce, then exit through
  the normal path.
- **Exit value**: return **-2** from `main()` to exit
  to the stock OS. Returning 0 makes the OS call
  `main()` again — Power/Back/lid-close then only
  pause and restart the app (seen on device,
  2026-12-18).
- **Build notes**: the linker script does not align
  `_etext`; crt0 copies `.data` from `_etext` with
  `mov.l`, so an odd `_etext` crashes before `main()`.
  Keep a 4-byte aligned pad in `.rodata.zzalign` and
  check `_etext % 4 == 0` on every build. Built with
  `-O1 -fno-ivopts` (SH gcc 8.3 has miscompiled loops
  at higher `-O`). microSD FAT truncates names to 8.3;
  write SD files with exact 8.3 names. Keep content
  left of x=460 (stock touch-button column).
- **Dead ends**: register snapshots before/after stock
  pronunciation show no difference (the stock OS cleans
  up immediately); scanning I2C without codec power
  finds only the touch controller; address `0x1A`
  (a codec used in some other dictionaries) is not
  present here; one-step divider writes do not latch;
  generating at an assumed nominal rate makes the
  sound tremble.
- **Restore**: on exit, run the codec off writes, turn
  the power bits back off and restore every touched
  register, so stock pronunciation and dimming behave
  as before. On any failure, run silently instead of
  crashing.

Credits: **hiroki147**,
[exword-dp6-linux](https://github.com/hiroki147/exword-dp6-linux)
(v0.3.0, GPL-2.0), DATAPLUS 6 Linux with working
audio; its published codec identity, address,
power-pin assignment and initialization procedure were
the key reference. This note records that the same
assignment and procedure work on DATAPLUS 5, and that
the codec procedure also works on DATAPLUS 7. Register
definitions follow the SH7724 hardware manual.

Unofficial hobby project, not affiliated with CASIO.
Register values were obtained by probing hardware the
author owns. Use at your own risk. License: GPL-2.0
(see [COPYING](COPYING)).
