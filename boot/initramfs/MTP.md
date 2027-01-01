# USB MTP（PC とのファイル転送）

USB 接続時に、PC のファイルマネージャから端末内のファイルへアクセスするための MTP 機能です。既存の USB ガジェット機能（NCM ネットワーク `172.16.42.1`、ACM シリアル）と併用できます。

## 公開されるストレージ

| MTP ストレージ名 | 端末内のパス（trixie chroot 内） |
|---|---|
| 機種名（`KYF31` または `KYF39`） | `$HOME/.local/share/bananui-utils/files`（データフォルダ。Flash、動画など） |
| `Pictures` | `$HOME/Pictures`（カメラ撮影写真） |

- `$HOME` は UI セッションユーザーのホームディレクトリです（一般ユーザー `phone` なら `/home/phone`、root なら `/root`）。
- ストレージ名と USB 製品名は Device Tree の `kyocera,<機種>` から自動設定されます。
- `umtprd` は UI セッションユーザー権限で動作するため、PC からコピーしたファイルはそのままファイルアプリで読み書きできます。

## 構成と動作

1. 起動直後、initramfs が configfs（`/config/usb_gadget/g1`）で NCM + ACM ガジェットを有効化します。
2. `userdata` マウント後、`kyf31-mtp` がガジェットを一時切り離して FunctionFS（`ffs.mtp`、マウント先 `/data/local/trixie/dev/ffs-mtp`）を追加し、chroot 内で `umtprd`（Debian パッケージ `umtp-responder`）を起動してから再接続します。このため起動数秒後に PC 側で USB が一度再認識されます。
3. 現行カーネルは `CONFIG_USB_CONFIGFS_F_FS` を内蔵していないため、`make kernel` が `boot/mk-usb-f-fs.sh` で外部モジュール `usb_f_fs.ko` をビルドし、`make initramfs` が `/lib/modules` へ組み込みます（カーネル内蔵時はモジュール読み込みをスキップします）。
4. `umtprd` が終了するとカーネルがガジェット全体を外すため、`kyf31-mtp` が自動再起動して再接続します。連続して失敗する場合は MTP を外して NCM + ACM のみで復帰します。
5. カーネル起動引数に `kyf31.nomtp` を指定すると MTP を無効化できます。

## 端末側の構成要素

- trixie rootfs 内の `umtp-responder` パッケージ（`/usr/bin/umtprd`）
- `/etc/umtprd/umtprd.conf`（`boot/initramfs/umtprd.conf` を `kyf31-config` で配置）
- `kyf31-mtp` および `usb_f_fs.ko` を含む initramfs（`boot/mk-initramfs.sh`）

## PC 側からのアクセス

- **Linux（動作確認済み）**: GNOME Files（`gvfs-mtp`）や KDE Dolphin（`kio-extras`）のサイドバーに表示されます。CLI からは `gio mount -li` や `gio list mtp://.../KYF31/`（KYF39 では `KYF39`）、`jmtpfs`、`simple-mtpfs` でアクセスできます。
- **Windows**: 標準 MTP ドライバによりエクスプローラーのポータブルデバイスとして表示されます。
- **macOS**: Finder は MTP 非対応のため、[OpenMTP](https://openmtp.ganeshrvel.com/) 等の MTP クライアントを使用してください。

## 注意事項

- ガジェットの再接続時（起動直後および `umtprd` 再起動時）に 1〜2 秒間 USB が切断状態になりますが、シェルは 10 秒間の連続切断までスリープ移行を待つため影響ありません。
- MTP セッションは同時に 1 クライアントのみ利用できます。Linux で `gvfs` がマウント中の場合、`mtp-tools` などの別ツールは接続できません。
- 端末側でファイルを増減した直後は PC 側のキャッシュが古い場合があります。その場合はフォルダを開き直すか USB を挿し直してください。
