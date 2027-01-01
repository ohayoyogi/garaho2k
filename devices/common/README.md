# 機種共通設定（KYF31 / KYF39）

KYF31 と KYF39 の両方の rootfs に共通で組み込む設定ファイル群です。機種固有の差分のみ [`../kyocera-kyf31/`](../kyocera-kyf31/README.md) と [`../kyocera-kyf39/`](../kyocera-kyf39/README.md) に配置しています。

| パス | 内容 | 組み込みスクリプト |
|---|---|---|
| `config-pkg/` | 設定パッケージ `kyf31-config` のソース（`home.ini`、`input-method.ini`、IPv4 優先の `gai.conf`、`DEBIAN/`） | `rootfs/mk-kyf31-config.sh` |
| `feedbackd/theme.json` | 通知 LED・バイブレータ・効果音の feedbackd テーマ（`kyocera,<機種>.json` として配置） | `rootfs/mk-kyf31-config.sh`、`patches/feedbackd/install.sh` |
| `udev/90-feedbackd.rules` | 通知 LED とバイブレータの権限設定 | 同上 |
| `browser/` | ブラウザ起動スクリプト、設定、`.desktop` ファイル | `scripts/install-rootfs.sh` |
| `session/bananui-session-user` | UI セッションユーザーを `root` と `phone` 間で切り替える移行ツール | `scripts/install-rootfs.sh` |

## 機種別オーバーライドのルール

- `config-pkg/`、`feedbackd/`、`udev/` 配下のファイルは、`../kyocera-<機種>/` 側に同じ相対パスのファイルが存在する場合、機種側のファイルが優先されます。
- `browser/` と `session/` は常に本ディレクトリのファイルを使用します。
- `shell.ini` は物理キー割り当てが機種ごとに異なるため、各機種ディレクトリ（`../kyocera-<機種>/config-pkg/etc/bananui/shell.ini`）に配置しています。
- キー面タッチパッド無効化規則（`80-bananui-touchpad-off.rules`）は該当ハードウェアを持つ KYF31 のみに配置しています。
