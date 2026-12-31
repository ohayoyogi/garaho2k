# USB MTP（PC からファイルを見る）

USB でつなぐと、PC のファイルマネージャーに携帯のファイルが出ます。
今までの USB 機能（NCM ネットワーク 172.16.42.1 と ACM シリアル）もそのまま使えます。

## 見えるフォルダ

| MTP のストレージ名 | 電話の中の場所（trixie chroot） |
|---|---|
| 機種名（KYF31 か KYF39） | `HOME/.local/share/bananui-utils/files`（ファイルアプリのフォルダ。Flash、Videos など） |
| Pictures | `HOME/Pictures`（カメラの写真） |

HOME は UI セッションのユーザーのホームです（root なら `/root`、一般ユーザーなら `/home/phone`）。
機種名は DT の `kyocera,<機種>` から付けます（USB の製品名も同じ）。どちらのフォルダも読み書きできます。`umtprd` はそのユーザーで動くので、PC から入れたファイルはそのユーザーの所有になり、ファイルアプリでそのまま開けます。

## しくみ

- USB gadget は init（configfs `/config/usb_gadget/g1`）が NCM + ACM で先に有効にします。
- userdata のマウント後、`kyf31-mtp` が gadget を一度外して FunctionFS の `ffs.mtp` を ncm、acm の後ろに足します。続けて chroot の中で `umtprd`（Debian パッケージ `umtp-responder`）を動かしてから、gadget をつなぎ直します。このため起動の数秒後に PC 側で USB が一度切れてつながり直します。
- FunctionFS は `/data/local/trixie/dev/ffs-mtp` にマウントします（chroot の中では `/dev/ffs-mtp`）。
- 今のカーネルは `CONFIG_USB_CONFIGFS_F_FS` なしでビルドされているので、`make kernel` が `boot/mk-usb-f-fs.sh` で
  `usb_f_fs.ko` を外部モジュールとして作り、`make initramfs` が initramfs の `/lib/modules` に入れます。カーネルに FunctionFS が組み込まれていれば、モジュールは読み込みません。
- `umtprd` が落ちると、カーネルが gadget 全体（NCM と ACM も）を外します。`kyf31-mtp` が `umtprd` を再起動して gadget をつなぎ直します。何度も落ちる場合は MTP を外して NCM + ACM に戻します。
- カーネルの起動引数に `kyf31.nomtp` を付けると、MTP は動かしません。

## 電話側に必要なもの

- trixie chroot に `umtp-responder` パッケージ（`/usr/bin/umtprd`）
- `/etc/umtprd/umtprd.conf`：`boot/initramfs/umtprd.conf` を、設定パッケージ `kyf31-config` が入れたもの
- `kyf31-mtp` と `usb_f_fs.ko` が入った initramfs（`mk-initramfs.sh`）

ビルド用の rootfs（`rootfs-trixie-armhf`）にも同じものを入れてあるので、そこから作った
rootfs には最初から入っています。

## PC での使い方

- **Windows**：つなぐとエクスプローラーの「PC」に電話（KYF31 など）がポータブルデバイスとして出て、
  開くと機種名のストレージ（「KYF31」など）と「Pictures」があります。MTP は Windows 標準のドライバーで動くはずですが、Windows では動作を確かめていません。
- **macOS**：Finder は MTP に対応していません。[OpenMTP](https://openmtp.ganeshrvel.com/) や Android File Transfer などの MTP クライアントを使います。
- **Linux**：GNOME Files（Nautilus）や KDE Dolphin のサイドバーに出ます（`gvfs-mtp` / `kio-extras`）。
  端末からは `gio mount -li` で `mtp://` の場所を確かめ、`gio list mtp://.../KYF31/`（KYF39 では `KYF39`）などで見ます。
  `jmtpfs` や `simple-mtpfs` でマウントもできます。

## 注意

- 動作を確かめたのは Linux（`gvfs-mtp`、`gio`）だけです。
- gadget のつなぎ直し（起動時と `umtprd` の再起動時）の間、USB は 1〜2 秒「未接続」になります。
  シェルは USB が 10 秒続けて外れてから「抜かれた」と見なすので、このつなぎ直しではスリープしません（bananui-shell の `shell.c`、`usb_host_attached`）。古いシェルではスリープしようとすることがあります。
- MTP を同時に使えるのは 1 つのプログラムだけです。Linux で gvfs がつかんでいると、
  `mtp-tools` など別のツールはつながりません。
- 電話側でファイルを足したり消したりしたとき、PC の表示が古いままのことがあります。
  そのときは PC 側で開き直すか、USB を抜き差ししてください。
