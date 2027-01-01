# 電話帳・通話履歴

> ビルドとインストールのコマンドは `ui/apps/` で実行してください。

Bananui 用の電話帳・履歴アプリ `bananui-contacts` と、常駐で通話を記録する `bananui-calllogd` です（MIT License）。

## ビルドと起動

依存: Meson、Ninja、C コンパイラ、pkg-config、GLib/GIO、Pango/Cairo、`bananui2`（テストには `dbus-run-session` と `gdbus-codegen` を使用）。

```sh
meson setup build --prefix=/usr/local
meson compile -C build -j 2
meson test -C build --print-errorlogs
meson install -C build
```

アプリ、デーモン、および `.desktop` ファイル（`org.bananui.Contacts.desktop`、`org.bananui.CallHistory.desktop`）がインストールされます。システム D-Bus 起動後、端末の起動スクリプトで一度だけ常駐デーモンを起動します（ModemManager 既定 / wroomd 予備の双方に対応）。

```sh
umask 077
mkdir -p /var/lib/bananui
BANANUI_CONTACTS_DIR=/var/lib/bananui /usr/local/bin/bananui-calllogd &
```

- `bananui-calllogd` はシステムバスを使用します（非標準バスでは `DBUS_SYSTEM_BUS_ADDRESS` を指定、`--session-bus` はプライベートバスでのテスト専用）。
- `bananui-contacts --history` で通話履歴画面から直接起動できます（不在着信通知から使用）。

## キー操作

- **一覧**: 左右で電話帳 / 履歴を切替、上下で選択、決定で詳細、クリアで戻る、終話で終了。数字キーを押すと電話帳の番号検索を開始します。
- **左ソフト（メニュー）**: 電話帳では新規登録・検索・検索解除・履歴切替、詳細では編集・削除、履歴では電話帳登録・1 件削除・全件削除・電話帳切替。
- **発信**: 一覧・詳細で通話キーまたは右ソフトを押下（複数番号・複数 SIM がある場合は選択画面を表示）。
- **編集**: 名前（必須・最大 128 文字）、読み（最大 128 文字）、番号（種類: 携帯/自宅/勤務/その他、最大 64 文字）、メモ（最大 2048 文字）。右ソフトで連絡先全体を保存、クリアで変更破棄。削除確認の初期選択は「取り消す」です。

## 保存形式と通話監視

- 既定の保存先は `/var/lib/bananui/contacts.ini` および `/var/lib/bananui/call-history.ini`（環境変数 `BANANUI_CONTACTS_DIR` で両プログラム共通に変更可）です。UTF-8 の GKeyFile 形式（形式版 1、UUID 識別子）で、一時ファイル（`0600`）→ `fsync` → `rename` → 親ディレクトリ `fsync` により原子的に書き込みます。
- 二重起動・排他制御のため `contacts-app.lock`、`calllogd.lock`、`call-history.lock`（`0600`）を使用します。破損ファイルは空データで上書きしません。
- 発信は ModemManager（`org.freedesktop.ModemManager1.Modem.Voice`）または wroomd（`de.abscue.obp.Wroomd.Slot.Dial`）経由で行い、シェル側の通話画面と連携します。
- `bananui-calllogd` は ObjectManager で通話の追加・状態変化・削除を監視し、削除時に 1 件記録します（ポーリング・wake lock なし。通話時間は `CLOCK_BOOTTIME` で計測）。氏名照合時はハイフン・空白を除去し、`+81` と国内先頭 `0` を同一視します。

### 制限事項

- デーモン停止中の通話、起動前に開始した通話の正確な開始時刻、モデムデーモン消失時に終了確認できなかった通話は記録できません。
- 履歴件数の自動上限や破損ファイルの自動修復機能はありません。

## テスト

`meson test` は保存ロジックおよびプライベート D-Bus による通話監視を実機・実モデムなしで検証します。架空のデモデータを生成して画面を確認する場合は、専用の空ディレクトリを指定してください（架空番号へ実発信しないでください）。

```sh
BANANUI_CONTACTS_DIR="$PWD/build/demo-state" build/apps/contacts/contacts-demo-data
BANANUI_CONTACTS_DIR="$PWD/build/demo-state" build/apps/contacts/bananui-contacts
```

ヘッドレス撮影スクリプトは `tests/screenshots.sh` にあります（プライベートバスと架空データを使用）。
