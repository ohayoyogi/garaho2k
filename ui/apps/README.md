# Bananui Utilities 0.2

テンキー操作向けの Bananui アプリケーション集です。メモ帳、電卓、データフォルダ、J2ME アプリ管理、電話帳、メッセージ、現在地、カメラ、動画、テレビ、設定アプリを収録しています。

追加アプリは `meson setup build -Dtv=enabled`・`meson compile -C build` のように、`contacts`・`messages`・`gps`・`camera`・`video`・`tv`・`settings` の feature オプションで個別に切り替えられます（`tv` のみ既定で無効）。設定アプリ（`apps/settings`）は `bananui/settings.d/*.ini` によりページを追加できます（[`apps/settings/README.md`](apps/settings/README.md)）。

## ライセンス

アプリ本体、共通コア、テスト、ビルド設定、スクリプト、テーマ、`.desktop` ファイル、ドキュメントは [MIT License](COPYING.md)（Copyright (c) 2026 ohayoyogi）です。ただし、設定アプリの Wi-Fi 機能（`apps/settings/src/wifi.c`・`wifi.h` およびそのテスト）は GPL-3.0-or-later であり、これを組み込んだ `bananui-settings` バイナリも GPL-3.0-or-later となります。

`patches/libbananui-input.patch` は `libbananui` 由来コードを含むため LGPL-3.0-or-later です（詳細は [`patches/README.md`](patches/README.md)）。

---

## 収録アプリ（ルート直下）

### メモ帳

- 一覧、新規作成、複数行編集、保存、再読み込み、削除確認に対応します。
- 日本語入力・変換は Bananui 共通 IME と `bInputWidget` を使用します。
- UTF-8 の `<UUID>.txt`（上限 16 KiB）として `$XDG_DATA_HOME/bananui-utils/notes/`（未設定時は `~/.local/share/bananui-utils/notes/`、`--data-dir PATH` で変更可）に保存します。ファイル権限は `0600`、新規ディレクトリは `0700` です。
- 編集から 500 ms 後に下書き（`.draft.ini`）を自動保存します。外部変更を検知した場合は SHA-256 と etag で比較して上書きを防止し、別メモ保存を提案します。
- 削除したメモは `.trash` フォルダへ移動します（復元画面なし、手動復元可）。同一セッションバス上では単一インスタンスで起動します。

| 画面 | キー | 操作 |
|---|---|---|
| 一覧 | 上下 / 決定 | 選択 / 開く |
| 一覧 | 左ソフト（F1） | 新規作成 |
| 一覧 | 右ソフト（F2） | 削除確認 |
| 一覧 | クリア / Escape | 終了 |
| 編集 | 左ソフト（F1） | 保存 |
| 編集 | 右ソフト（F2） | 一覧へ（未保存時は保存・破棄・継続を選択） |
| 編集 | 決定 | 改行（IME 変換中は先に確定） |
| 編集 | 方向 / クリア | カーソル移動 / 1 文字消去（変換中は IME 優先） |

### 電卓

入力順に計算する方式（`2+3×4=` は `20`）で、最大 12 桁相当の浮動小数点計算を行います。PC キーボードの `+ - * / . =` にも対応します。履歴・メモリー・関数計算は対象外です。

| キー | 操作 |
|---|---|
| 数字 | 数値入力（12 桁まで） |
| 上 / 下 / 左 / 右 | `＋` / `−` / `×` / `÷` |
| 決定 | 計算（続けて押すと直前の演算を反復） |
| `*` / `#` | 小数点 / 符号反転 |
| クリア | 1 文字消去 |
| 左ソフト（F1） / 右ソフト（F2） | 全消去 / 終了 |

### データフォルダ

本体ストレージ（既定 `$XDG_DATA_HOME/bananui-utils/files`、`--root PATH` で変更可）およびマウント済みリムーバブルストレージ（`--sd-root PATH` で明示可）を閲覧・操作します。

- 左ソフトの操作メニューから、名前変更、通常ファイルのコピー・切り取り・貼り付け、新規フォルダ作成、削除確認、詳細表示、保存先切替を実行できます（既存同名ファイルは上書きしません）。
- テキスト（128 KiB 以内の UTF-8）および画像（GdkPixbuf 対応形式、32 MiB・6,400 万画素以下）のプレビューに対応します。
- `.jar` / `.kjx` は J2ME アプリ管理へ渡して登録できます（`.jad` は非対応）。その他のファイルは関連付けアプリで開きます。
- 削除対象は同一保存先の `.bananui-trash/<UUID>/<元の名前>` へ移動します。
- `XDG_DATA_DIRS` の `bananui/standby/` に `.swf` がある場合は、読み取り専用の「待受の見本」として表示します。開く、コピー、詳細表示、待受への設定ができます。
- `--pick-j2me` オプションで J2ME アプリ管理からのファイル選択画面として起動します。

### J2ME アプリ管理

`micromidp`（`micromidp-linuxdev`）の suite store を読み込み、登録済み MIDlet の一覧表示・起動・登録・削除を行います。設定ファイル（`$XDG_CONFIG_HOME/bananui-utils/runtime.ini`）と操作の詳細は [`docs/J2ME.md`](docs/J2ME.md) を参照してください。

---

## 構成

- `src/note-store.*`、`src/calculator.*`、`src/file-store.*`、`src/j2me.*`: UI に依存しないコア処理（GLib/GIO ベース）
- `src/notes.c`、`src/calculator-app.c`、`src/files.c`、`src/j2me-app.c`、`src/ui.*`: Bananui / Cairo / Pango の表示とキー操作
- `apps/`: 追加アプリ群（`camera`、`contacts`、`gps`、`messages`、`settings`、`tv`、`video`）。個別の仕様は各ディレクトリの `README.md` を参照してください。

依存ライブラリと `patches/libbananui-input.patch` の詳細は [`DEPENDENCIES.md`](DEPENDENCIES.md) を参照してください。

---

## ビルドとテスト

開発依存: Meson、Ninja、C コンパイラ、GLib/GIO、Pango/Cairo、GdkPixbuf、librsvg、Wayland/protocols、xkbcommon、日本語フォント（Noto CJK 等）、インストール済みの `libbananui`（画面スモークテストには `labwc`、`wlr-randr`、`wtype`、`grim`、`dbus` が必要）。

```sh
meson setup build --prefix="$HOME/.local"
meson compile -C build
meson test -C build --print-errorlogs
meson install -C build
```

別 prefix に `libbananui` を導入した場合は `PKG_CONFIG_PATH` と共有ライブラリ検索パスを設定してください。

```sh
# コアモジュールの ASan メモリ検査
sh scripts/check-core-asan.sh

# データフォルダ / J2ME 管理のヘッドレス画面テスト（合成データ・合成ランタイム使用）
BU_TEST_PREFIX=PREFIX sh scripts/smoke-files.sh
BU_TEST_PREFIX=PREFIX sh scripts/smoke-j2me.sh
```
