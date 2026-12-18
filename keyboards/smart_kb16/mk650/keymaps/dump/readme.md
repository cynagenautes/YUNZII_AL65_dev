# AL65 ブートローダー吸い出し用ファームウェア

`via` キーマップと同じ動作のまま、QMK コンソールに次の内容を繰り返し出力します。

- ブートローダー領域 `0x08000000`〜`0x08001FFF` (8 KB)
- オプションバイト `0x1FFFF800`〜`0x1FFFF80F`
- `FLASH_OBR` (読み出し保護の状態)、`FLASH_WRPR` (書き込み保護)、フラッシュ容量、`DBGMCU_IDCODE`

フラッシュは読むだけで、書き込みはしません。フラッシュ上で動くコードが読むので、
読み出し保護 (RDP Level 1) がかかっていても読み出せます。

## ビルド

```bash
make smart_kb16/mk650:dump
```

`smart_kb16_mk650_dump.bin` ができます。QMK Toolbox で、いつもの FW と同じように焼きます
(ESC を押しながら USB を挿して stm32duino のブートローダーに入る)。

## 吸い出し

1. USB ケーブルで PC につなぐ (コンソールは USB 接続時のみ動きます)。
2. 受信してファイルに保存する。起動から 5 秒後に始まり、1 回の出力に約 10 秒、
   その後 3 秒休んで繰り返します。1 分ほど記録してから Ctrl-C で止めます。

   ```bash
   qmk console > dump.log
   ```

   QMK Toolbox を使う場合は、メニューの Tools → HID Console で開くウィンドウに
   出力が表示されます (メインウィンドウには出ません)。そこで AL65 Keyboard を選び、
   1 分ほど待ってから全文をコピーしてテキストファイルに保存したものでも使えます。

   Windows では QMK MSYS のシェルで同じコマンドを使えます。PowerShell 5.1 の `>` は
   UTF-16 で保存しますが、`dump2bin.py` はそのまま読めます。

3. `.bin` に戻す (リポジトリのルートで実行)。

   ```bash
   uv run --no-project python util/al65/dump2bin.py dump.log
   ```

   行ごとのチェックサムと、キーボード側で計算した CRC-32 の両方が合ったときだけ
   `al65_bootloader_08000000.bin` と `al65_option_bytes.bin` を書き出します。
   欠けた行があると、その位置を表示して終了コード 1 で終わります。その場合は
   もう少し長く記録するか、複数のログをまとめて渡してください
   (`dump2bin.py a.log b.log`)。

## 終わったら

この FW を焼いている間は、元の FW は消えています。吸い出し後は、公式の
`YUNZII_AL65_RESET_V0104_20241207.bin` か `via` キーマップのビルドを焼き直してください。

## 復元するとき

吸い出した `al65_bootloader_08000000.bin` は、ST-Link などの SWD で
`0x08000000` に書き込むためのものです。QMK Toolbox (DFU) では書き込めません。
このキーボードの FW は起動後に SWD を無効にするので、接続は NRST を使った
Connect under reset か、BOOT0 を High にした状態で行います。
