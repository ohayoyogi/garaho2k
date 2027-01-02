# ライセンス一覧

このリポジトリは、部分ごとにライセンスが違います。**ファイルに `SPDX-License-Identifier` か著作権の表示があれば、それが優先です。** 表示の無いファイルは、下の表で決まります。表にも無い自作のファイルは、[MIT](LICENSE)（Copyright (c) 2026 ohayoyogi）です。

## 部分ごとのライセンス

| 部分 | ライセンス | 本文 |
|---|---|---|
| `boot/`、`rootfs/`、`devices/`、`tools/`、`scripts/`、`docs/`、`system/login1-shim/`、一番上のファイル（下の例外を除く） | MIT | [`LICENSE`](LICENSE) |
| `emulator/`、`system/subdisplay/`（`include/` の DRM のヘッダーは、各ファイルの表示） | MIT | [`emulator/LICENSE`](emulator/LICENSE)、[`LICENSE`](LICENSE) |
| `ui/apps/` | MIT（下の例外を除く） | [`ui/apps/COPYING.md`](ui/apps/COPYING.md) |
| `ui/flashlite/` | MIT OR Apache-2.0 | [`LICENSE-MIT`](ui/flashlite/LICENSE-MIT)、[`LICENSE-APACHE`](ui/flashlite/LICENSE-APACHE) |
| `ui/flashlite-standby/` のスクリプト | MIT | [`LICENSE`](ui/flashlite-standby/LICENSE) |
| `ui/flashlite-standby/` の SWF（自作の素材） | CC BY 4.0 | [`LICENSES/CC-BY-4.0.txt`](LICENSES/CC-BY-4.0.txt) |
| `ui/libbananui/`（`subprojects/igel-interpreter/` を含む） | LGPL-3.0-or-later | [`ui/libbananui/COPYING.md`](ui/libbananui/COPYING.md) |
| `ui/shell/`、`ui/clock/`、`ui/browser/` | GPL-3.0-or-later（`ui/shell/protocols/` は各ファイルの表示） | 各ディレクトリの `COPYING.md`、`LICENSE` |
| `system/callaudio/`、`system/sysd/`（`client.h` は MIT） | GPL-3.0-or-later | [`system/COPYING.md`](system/COPYING.md) |

## 例外: 元のライセンスのままのもの

ほかの人のコードを写したもの、それに基づくもの、組み込むことが前提のものです。

| ファイル | 元 | ライセンス |
|---|---|---|
| `boot/device-tools/kyf31-isdbt/`（`vendor/` は FCI のファイルそのまま） | FCI の FC8180 のドライバ | GPL-2.0-or-later |
| `boot/device-tools/kyf31-pixcam.c`、`kyf31-af.c`、`kyf31-dtv-probe.c`、`kyf31-usbtelnet.c` | 自作（前からの表示のまま） | 各ファイルの表示（GPL-2.0 など） |
| `devices/msm8909/kernel.config` | Linux の Kconfig が作る | GPL-2.0-only |
| `devices/common/udev/90-feedbackd.rules` | feedbackd の同じ名前の規則 | LGPL-2.1-or-later |
| `devices/common/config-pkg/etc/bananui/home.ini`、`devices/kyocera-kyf31/config-pkg/80-bananui-touchpad-off.rules` | `ui/shell/data/` の同じ名前のファイル | GPL-3.0-or-later |
| `devices/common/browser/*.desktop` | `ui/browser/` | GPL-3.0-or-later |
| `ui/apps/apps/settings/src/wifi.c`、`wifi.h`、`tests/test-wifi.c` | 前からの表示のまま | GPL-3.0-or-later |
| `ui/apps/patches/libbananui-input.patch` | libbananui | LGPL-3.0-or-later |
| `emulator/*-unstable-v1.xml` | wlroots、Wayland のプロトコル | 各ファイルの表示（MIT 系） |

`ui/flashlite/src/audio.rs` と `readback.rs` は、一部が Ruffle（MIT OR Apache-2.0、Copyright (c) Ruffle LLC and Ruffle contributors）の作りに沿っています。

`patches/` の中の `*.patch` は、当てる相手と同じライセンスです。パッチを当てるためのスクリプトは MIT です。

| パッチ | 相手 | ライセンス |
|---|---|---|
| `patches/labwc/` | labwc | GPL-2.0-only |
| `patches/feedbackd/` | feedbackd | GPL-3.0-or-later |
| `patches/modemmanager/` | ModemManager | GPL-2.0-or-later（ライブラリの部分は LGPL-2.1-or-later） |
| `patches/libcamera/` | libcamera | 直すファイルの表示（主に LGPL-2.1-or-later） |
| `patches/mesa/` | Mesa | MIT |
| `patches/ruffle/`、`patches/alsa/` | Ruffle、alsa-rs | MIT OR Apache-2.0 |

`versions.lock` にあるほかのリポジトリ（linux、lk2nd、micromidp、micro-smaf-synth、kedl など）は、それぞれのライセンスです。

## まとめて配るとき

MIT の部分は、GPL の部品と組み合わせて配れます。**できたプログラムや一式は、GPL の条件に従います。** 受け取った人にソースを渡せるようにしておく必要があります。

| 配るもの | 中の GPL、LGPL の部品 | 条件 |
|---|---|---|
| エミュレータの deb | `ui/shell`、`ui/clock`、`system/sysd`、設定アプリ（GPL-3.0-or-later）、libbananui（LGPL-3.0-or-later）、labwc と micromidp（GPL-2.0）、anthy、libfeedback、glibc ほか | プログラムごとに、それぞれのライセンス。表示は deb の `copyright` と `micromidp/licenses/` に入る |
| 起動用の一式（カーネル、initramfs） | Linux、busybox（GPL-2.0）、`kyf31-pixcam` など | GPL-2.0 |
| 端末の rootfs | Debian のパッケージ、上のすべて、libcamera、ModemManager、feedbackd ほか | パッケージごと。`/usr/share/doc/*/copyright` を消さない |

- エミュレータの deb には、Flash Lite プレーヤー（MIT OR Apache-2.0）と自作の待ち受け用 Flash（CC BY 4.0）も入ります。プレーヤーは、Ruffle（MIT OR Apache-2.0）、Rust のライブラリ（音の復号に使う Symphonia は MPL-2.0）、Noto Sans の一部（[SIL OFL 1.1](LICENSES/OFL-1.1.txt)）を含みます。表示は deb の `copyright` に入ります。
- 設定アプリ（`bananui-settings`）は、MIT の部分と GPL-3.0-or-later の `wifi.c` を 1 つにしたものなので、できたプログラムは GPL-3.0-or-later です。
- `tools/scripts/` の KEDL を使うスクリプトは MIT ですが、動かすときに GPL-3.0 の `kedl` を読み込みます。`kedl` と一緒に配るときは、GPL-3.0 の条件に従います。
- 日本語のグリフに使う GNU Unifont は、GPL-2.0-or-later（フォントを埋め込む例外つき）と SIL OFL 1.1 です。表示は `micromidp/licenses/unifont-copyright` に入れます。
