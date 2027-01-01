# デバイスプロファイル

`libbananui` が端末ごとの機種名・キー配列・ハードウェア有無を読み込む仕組みです。

## 読み込み順序

1. 環境変数 `BANANUI_DEVICE_PROFILE` が設定されている場合はそのファイルを読み込みます。
2. 未設定の場合は、`/proc/device-tree/compatible` の NUL 区切り文字列を先頭から順にたどり、`$XDG_DATA_DIRS/bananui/devices/<compatible>.ini` を探索します（見つからない場合は `generic.ini`）。
3. 見つかったファイルを基本設定とし、`/etc/bananui/device.ini` の項目で上書きします（いずれにも記載がない項目は組み込み既定値を使用）。

通常プロファイルは `/usr/local/share/bananui/devices/` にインストールされます。端末固有の差分のみ `/etc/bananui/device.ini` に記述できます。組み込み既定値と `generic.ini` のキー割り当ては PC 向けです。

## 書式（GKeyFile 形式）

| セクション | 主なキー | 説明 |
|---|---|---|
| `[device]` | `name`、`model` | 機種名・モデル識別子 |
| `[network]` | `wifi`、`qmux` | 無線 LAN・モデムインタフェース設定 |
| `[display]` | `subdisplay`、`subdisplay-rotation` | 背面サブ画面の有無と回転角（`0` または `180`、`system/subdisplay` が起動時に参照） |
| `[keys]` | `soft-left`、`soft-right`、`mail`、`browser`、`user1`〜`user3`、`side`、`clear`、`call`、`end`、`ok`、`up`、`down`、`left`、`right`、`star`、`pound`、`0`〜`9` | Linux evdev の `KEY_` 名をカンマ区切りで指定（空欄は割り当てなし、未知のキー名は無視） |
