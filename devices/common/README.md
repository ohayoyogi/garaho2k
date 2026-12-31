# 両機種で使う設定

KYF31 と KYF39 の両方の rootfs に入る設定です。機種で違うものだけを `../kyocera-kyf31/` と `../kyocera-kyf39/` に置きます。

| パス | 中身 | 入れるスクリプト |
|---|---|---|
| `config-pkg/` | 設定パッケージ `kyf31-config` のソース（`home.ini`、`input-method.ini`、IPv4 優先の `gai.conf`、`DEBIAN/`） | `rootfs/mk-kyf31-config.sh` |
| `feedbackd/theme.json` | 通知 LED・バイブレータ・効果音の feedbackd テーマ。`kyocera,<機種>.json` の名前で入る | `rootfs/mk-kyf31-config.sh`、`patches/feedbackd/install.sh` |
| `udev/90-feedbackd.rules` | LED とバイブレータの権限 | 同上 |
| `browser/` | ブラウザの起動スクリプト、設定、`.desktop` | `scripts/install-rootfs.sh` |
| `session/bananui-session-user` | UI のユーザーを `root` と `phone` の間で切り替える道具 | `scripts/install-rootfs.sh` |

`config-pkg/`、`feedbackd/`、`udev/` のファイルは、`../kyocera-<機種>/` に同じパスのファイルを置くと、その機種ではそちらが使われます。`browser/` と `session/` は、いつもここのものが入ります。

`../kyocera-kyf31/config-pkg/80-bananui-touchpad-off.rules`（キー面タッチの無効化）は、その部品がある KYF31 にだけ置きます。KYF39 には入りません。

`shell.ini` は、キー割り当てが機種で違うので、ここには置きません（`../kyocera-<機種>/config-pkg/etc/bananui/shell.ini`）。
