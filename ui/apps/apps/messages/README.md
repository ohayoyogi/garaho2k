# メッセージ（SMS）

> ビルドとインストールのコマンドは `ui/apps/` で実行してください。

Bananui 向けの日本語 SMS アプリ `bananui-messages` と、常駐保存デーモン `bananui-smsd` です（MIT License）。既定の ModemManager および予備の wroomd の双方に対応しています。

## ビルドと起動

依存: Meson、Ninja、C コンパイラ、pkg-config、GLib/GIO、Pango/Cairo、`bananui2`。

```sh
meson setup build --prefix=/usr/local
meson compile -C build -j 2
meson test -C build --print-errorlogs
meson install -C build
```

アプリ、保存デーモン、`.desktop` ファイル、システム D-Bus ポリシー（`root` と `phone` 向け）をインストールします。システム D-Bus 起動後、モデムデーモンより先に一度だけ `bananui-smsd` を起動します。

```sh
umask 077
mkdir -p /var/lib/bananui
LANG=C.UTF-8 BANANUI_SMS_DIR=/var/lib/bananui /usr/local/bin/bananui-smsd &
```

アプリは Wayland セッション内で起動します（`--session-bus` はプライベートバスでのテスト専用）。

```sh
XDG_RUNTIME_DIR=/run/bananui BANANUI_SMS_DIR=/var/lib/bananui /usr/local/bin/bananui-messages
```

## キー操作

- **会話一覧**: 新着順（`●` は未読）。上下で選択、決定で会話、左ソフトで新規作成、右ソフトで会話削除。
- **会話 / 本文**: 決定で全文表示、左ソフトで返信（失敗・結果不明時は再送）、右ソフトで 1 件削除。
- **新規作成・送信確認**: 宛先・本文を `bInputWidget` で入力し、確認画面から最終確認へ進みます（最終確認・削除確認の初期選択は「取り消す」）。複数 SIM がある場合は回線を選択します。
- **文字数と分割**: GSM-7 は単独 160 / 連結 153 septets（拡張記号は 2 septets 換算で分割しない）、UCS-2 は単独 70 / 連結 67 文字。サロゲートペア（絵文字等）および 255 通超の本文は送信不可。
- 「送信済み」はモデムによる全パート受付を意味し、配達確認ではありません。自動再送は行いません（結果不明や途中失敗のメッセージを手動再送すると重複課金の可能性があります）。

## 保存形式と電話帳連携

- `BANANUI_SMS_DIR`（既定 `/var/lib/bananui`）の `sms.ini`（UTF-8 GKeyFile 形式・形式版 1）に一時ファイル（`0600`）→ `fsync` → `rename` → 親ディレクトリ `fsync` で原子的に保存します。
- 排他・二重起動防止のため `sms.lock`、`smsd.lock`、`messages-app.lock`（`0600`）を使用します。破損ファイルは空データで上書きしません。
- 電話帳は `BANANUI_CONTACTS_DIR`（既定 `/var/lib/bananui`）の `contacts.ini` を読み取り専用で参照し、ハイフン・空白除去および `+81` / 先頭 `0` 同一視で氏名を照合します。
- `bananui-smsd` は D-Bus シグナル監視のみで動作し、ポーリング・定期タイマー・wake lock は使用しません。

## 制限事項

- デーモン停止中の通知は遡って取り込みません。電源断等で最終結果を得られなかった `pending` は次回起動時に `unknown` となります。
- 連結受信の結合は 24 時間以内の未完成メッセージに対しスロット・送信元・8 ビット参照番号・通数で行います。
- 件数上限・自動削除・配達確認機能はありません。

## テスト

`meson test` の保存テスト・プライベート D-Bus テストは実モデムに接続せず、`fake-wroomd` が送信要求を固定の QMI エラー通知へ置き換えます。画面確認用の架空データ生成には専用ディレクトリを指定してください。

```sh
BANANUI_SMS_DIR="$PWD/build/demo-state" BANANUI_CONTACTS_DIR="$PWD/build/demo-contacts" \
  dbus-run-session -- build/apps/messages/fake-wroomd --demo
```
