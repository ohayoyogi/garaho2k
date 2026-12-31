# デバイスプロファイル

`BANANUI_DEVICE_PROFILE` が設定されている場合、そのファイルを読みます。それ以外では `/proc/device-tree/compatible` の NUL 区切りの文字列を先頭から順にたどり、各文字列に対して `$XDG_DATA_DIRS/bananui/devices/<compatible>.ini` を検索します。最初に見つかったファイル（見つからなければ `generic.ini`）を基本設定とし、`/etc/bananui/device.ini` の項目で上書きします。どのファイルにも記述がない項目には組み込みの既定値を使います。

GKeyFile 形式です。`[device]` では `name`, `model` を指定します。`[network]` では `wifi`, `qmux` を指定します。`[display]` では `subdisplay`（背面の画面があるか）と `subdisplay-rotation`（その向き。`0` か `180`。`system/subdisplay` が起動時に読みます）を指定します。`[keys]` の各値は Linux evdev の `KEY_` 名をカンマ区切りで指定し、空欄は割り当てなしを意味します。`[keys]` で指定できる役割は `soft-left`, `soft-right`, `mail`, `browser`, `user1`, `user2`, `user3`, `side`, `clear`, `call`, `end`, `ok`, `up`, `down`, `left`, `right`, `star`, `pound`, `0`〜`9` です。未知のキー名は無視します。

プロファイルは通常 `/usr/local/share/bananui/devices/` にインストールされます。端末ごとの差分だけを `/etc/bananui/device.ini` に記述できます。組み込みの既定値と `generic.ini` のキー割り当ては PC 向けです。
