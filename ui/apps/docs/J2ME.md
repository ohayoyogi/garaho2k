# J2ME アプリ管理

`Bananui J2ME`（`ui/apps/src/j2me-app.c`、`src/j2me.c`）は、garaho2k 上で J2ME / EZ アプリ（KJX）を管理・起動するアプリケーションです。実行環境 `micromidp`（`micromidp-linuxdev`）の suite store を直接読み込み、登録済み MIDlet の一覧表示、起動、登録、削除を行います（独自の登録データベースは持ちません）。

## 設計とモジュール構成

対応ランタイムは `micromidp` です（取得元と固定コミットは `versions.lock` の `MICROMIDP_*`、`scripts/build-micromidp.sh` が `/opt/micromidp` へ配置）。

- `src/files.c`（データフォルダ）: `.jar`・`.kjx`・`.jad` を管理画面へ引き渡します。
- `src/j2me-app.c`: 一覧・詳細・確認 UI と子プロセス状態管理を担当します。
- `src/j2me.c`: `micromidp-linuxdev` の引数生成、version 1 行プロトコル解析、Wayland / app ID 設定を集約します。

### 必要なランタイム機能

`micromidp-linuxdev` が `--list-suites`、`--install-only`、`--suite ID --midlet ORDINAL`、`--remove-suite ID`、`--app-id`、Wayland 表示、version 1 行プロトコルに対応している必要があります。

---

## 設定（`runtime.ini`）

設定ファイルは `$XDG_CONFIG_HOME/bananui-utils/runtime.ini`（未設定時は `~/.config/bananui-utils/runtime.ini`）の `[runtime]` セクションに記述します。

設定ファイルが存在せず、`/opt/micromidp`（環境変数 `BANANUI_MICROMIDP_DIR` で変更可）に `micromidp-linuxdev`、`lib`、`keymaps/kyf31.keymap`、`micromidp-launch` の 4 つが揃っている場合は、それらと `scale=fit` を自動使用します。設定ファイルが存在する場合は記載値のみを使用します。

```ini
[runtime]
executable=/absolute/path/to/micromidp-linuxdev
lib-dir=/absolute/path/to/runtime/lib
# data-dir=/absolute/path/to/j2me/data
# cache-dir=/absolute/path/to/j2me/cache
# keymap=/absolute/path/to/kyf31.keymap
# font=/absolute/path/to/japanese-font.bdf
# scale=fit
# screen=240x320
# launcher=/opt/micromidp/micromidp-launch

# アプリ個別設定（グループ名は一覧表示の MIDlet-Name）
# [app:Candy Maze]
# screen=240x320
# scale=2
```

### 設定項目一覧

| 項目 | 必須 | 説明 |
|---|---|---|
| `executable` | 必須 | `micromidp-linuxdev` の絶対パス |
| `lib-dir` | 必須 | ランタイム資材ディレクトリの絶対パス |
| `data-dir` | 任意 | データ保存先（省略時は既存かつ自ユーザー所有の `/tmp/mmdata`、なければ `$XDG_DATA_HOME/bananui-utils/j2me`） |
| `cache-dir` | 任意 | キャッシュ保存先（省略時は既存かつ自ユーザー所有の `/tmp/mmcache`、なければ `$XDG_CACHE_HOME/bananui-utils/j2me`） |
| `keymap` | 任意 | キー割り当てファイルの絶対パス（未指定だとキー操作不可。実機は `keymaps/kyf31.keymap`、PC は `pc-keyboard.keymap`） |
| `font` | 任意 | MIDlet 内の日本語描画用 BDF フォント |
| `scale` | 任意 | 表示倍率（`integer` / `fit` / `none` / 数値 `2`・`1.5` 等） |
| `screen` | 任意 | 論理画面サイズ `幅x高さ`（`16`〜`1024`、既定 `240x320`） |
| `launcher` | 任意 | MIDlet 起動を委譲するラッパー（実機では `/opt/micromidp/micromidp-launch` を使用し、単一 VM 管理と終話ダイアログを統合） |

- `[app:<MIDlet-Name>]` を記述すると、特定アプリのみ `screen` と `scale` を上書きできます。
- 設定エラー画面や一覧画面で `F5` または `#` を押すと、設定や一覧を再読み込みします。

---

## 操作

- **一覧画面**: 上下でアプリ選択、決定で詳細へ。左ソフトでデータフォルダ選択画面（`--pick-j2me`）を開いて JAR / KJX を登録、`F5` / `#` で更新。
- **詳細画面**: 上下で MIDlet 選択、決定または左ソフトで起動。右ソフトまたは Delete で削除確認（RMS 等の保存データも同時に削除）。
- **データフォルダからの登録**: ローカルの `.jar` / `.kjx` のみ対応（`.jad` およびネットワーク URL は非対応）。同名で中身が異なる JAR の上書き登録は既存データ保護のため拒否します（更新時は別ファイル名で登録し、古い suite を削除してください）。
- **終了**: 終話キーで管理画面を閉じます。

---

## 開発者向けテスト

`ui/apps` ディレクトリから実行します。

- `meson test -C build`: 保存・応答解析・引数生成の単体テスト
- `scripts/smoke-j2me.sh`: 合成ランタイムと `labwc` による UI テスト
- `scripts/smoke-j2me-native.sh`: 実ランタイム（一時フォルダ上で `SizeMIDlet` の登録・起動・削除）の統合テスト（`bananui-shell`、`labwc`、`wlr-randr`、`wtype`、`grim`、D-Bus、`rg` が必要）

```sh
BU_TEST_PREFIX=PREFIX \
BU_MICROMIDP_RUNTIME=/absolute/path/to/runtime \
BU_MICROMIDP_SIZE_JAR=/absolute/path/to/size.jar \
BU_MICROMIDP_KEYMAP=/absolute/path/to/pc-keyboard.keymap \
sh scripts/smoke-j2me-native.sh
```

機種別の対応状況は [`CHANGELOG.md`](../../../CHANGELOG.md) を参照してください。
