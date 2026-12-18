# AL65 MCU 識別用ファームウェア

`via` キーマップと同じ動作のまま、MCU を見分けるための値を QMK コンソールに繰り返し出力します。
読むだけで、フラッシュにもレジスタにも書き込みません。

## ビルドと書き込み

```bash
make smart_kb16/mk650:mcu_id
```

`smart_kb16_mk650_mcu_id.bin` を QMK Toolbox で焼きます (モード切替スイッチを USB 位置にし、
ESC を押しながら USB を挿す)。

## 見方

QMK Toolbox の Tools → HID Console (または `qmk console`) を開くと、起動 5 秒後から
`#BEGIN MCUID 1` 〜 `#END` の 20 行ほどが、3 秒おきに繰り返し流れます。

| 行 | 読んでいるもの | 見分け方 |
|---|---|---|
| `CPUID` | `SCB->CPUID` | `411FC231` (Cortex-M3 r1p1) なら本物の STM32F103。`412FC231` (M3 r2p1) は GD32F103 / APM32 / CKS32 などの互換品 (USENIX WOOT 2020, Obermaier ら)。`410FC241` など `C24` なら Cortex-M4 で、GD32F30x 系 |
| `SELFTEST` | 存在しないアドレス `0x60000000` の読み出しがバスフォールトとして検出できたか | `ok` でなければ、下の `SRAM` / `FLASH` / `SYSMEM` は当てにならない |
| `IDCODE` | `DBGMCU->IDCODE` | 下位 12 ビットが DEV_ID。本物の F10x はアプリから読むと 0 になる |
| `DENSITY` | `0x1FFFF7E0` の 32 ビット | 下位 16 ビットがフラッシュ容量 (KB)。GD32 は上位 16 ビットに SRAM 容量 (KB) を入れる |
| `UID0`〜`UID2` | 固有 ID (96 ビット) | このチップ 1 個を特定する値なので、公開の場には貼らないこと |
| `FMC_PID` | `0x40022100` | GD32F30x の Product ID レジスタ。STM32F103 では予約領域で 0 |
| `FMC_WSEN` | `0x400220FC` | GD32F30x の待ち状態の設定。STM32F103 では予約領域で 0 |
| `ADC_OVS` | ADC1 + `0x80` | GD32 のオーバーサンプリング設定。ベンダーの `adc_init()` が 10 ビット設定 (`0x1000`) を書いているので、GD32 なら `00001000`、STM32F103 なら 0 のまま |
| `SRAM` | `0x20000000` から 1 KB ずつ、読めなくなるまで | STM32F103xB は `00005000` (20 KB)。GD32F303CB なら `0000C000` (48 KB) のはず |
| `FLASH` | `0x08000000` から 2 KB ずつ | 公称より大きければ、隠れた領域がある |
| `SYSMEM` | `0x1FFFF800` (オプションバイト) の手前から 1 KB ずつ下へ、読める範囲の先頭 | STM32F103 は `1FFFF000` (2 KB)。GD32F30x のマニュアルでは `1FFFB000` (18 KB) |
| `SYSCRC` | 上のシステムメモリ (ROM のブートローダー) の CRC-32 | 同じチップどうしなら一致する |
| `SYSVEC` / `SYSRST` | システムメモリ先頭の初期 SP / リセットベクタ | ROM ブートローダーの作りの違い |
| `ROMTBL` / `ROMREV` | CoreSight ROM テーブル (`0xE00FF000`) の ID | `JEP 0:20` なら STMicroelectronics。ほかの値は JEP106 の表で継続コード:コードを引く。`P` は部品番号 |
| `SCSJEP` / `SCSREV` | ARM の System Control Space の ID | ARM (`JEP 4:3B`) のはず。リビジョンが CPUID と合うかの確認用 |

存在しないかもしれないアドレスは、フォールトを一時的に無視する読み方 (FAULTMASK と
CCR.BFHFNMIGN) で読んでいます。読めなかったところは `FAULT` と表示します。
ARMv7-M の仕様どおりに動かないコアだと、この読み方でコアが止まる (ロックアップ) おそれが
あるため、`CPUID` だけは先に出力してから読み始めます。止まった場合も、USB 位置で
ケーブルを抜けば電源が切れ、ESC を押しながら挿せば別の FW を焼けます
(ESC の判定はブートローダーが行うので、アプリの状態に関係なく入れます)。

## 終わったら

公式の `YUNZII_AL65_RESET_V0104_20241207.bin` か `via` キーマップのビルドを焼き直してください。
