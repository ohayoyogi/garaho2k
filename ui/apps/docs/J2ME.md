# J2ME アプリ管理

Bananui J2ME は、garaho2k（KYF31 と KYF39 で動く Debian の携帯 OS）で J2ME アプリを扱う管理画面です。ソースコードは `ui/apps/src/j2me-app.c` と `src/j2me.c` にあります。

Bananui J2ME は、実行環境 micromidp（`micromidp-linuxdev`）の suite store を読み込みます。登録済みの MIDlet の一覧表示、起動、登録、削除を行います。アプリの一覧を別のデータベースに写さず、実行環境が返す suite ID と MIDlet の順番を使います。

## 役割と境界

対応する実行環境は micromidp だけです。汎用の J2ME 管理規格や、別の実行環境と共通のプロトコルがあるものとは扱いません。

micromidp は phoneME をもとにした J2ME の実行環境です。別のリポジトリにあります。取得元と固定コミットは `versions.lock` の `MICROMIDP_*` に書いてあります。`scripts/build-micromidp.sh` が micromidp を端末の `/opt/micromidp` に配置します。

処理の役割は、次の 3 つに分かれています。

- データフォルダ（`src/files.c`）は、`.jar`、`.kjx`、`.jad` のファイルを管理画面に渡します。データフォルダは micromidp のコマンドや登録の形式を知りません。
- `src/j2me-app.c` は、一覧、選択、確認の画面と、子プロセスの状態を扱います。実行環境の応答の行を直接は読みません。
- `src/j2me.c` は、micromidp とのつなぎを担当します。引数、応答の形式、ID の検証、Wayland と app ID の指定をこのファイルにまとめます。

別の実行環境に対応するときは、このつなぎと設定を追加します。画面とデータフォルダは使い回す方針です。ただし、実行環境ごとの機能の差で画面の直しが必要になることがあります。実装が 1 つのうちは、プラグインの仕組みや共通のサーバーは作りません。

## 必要な実行環境

管理画面は、次の機能に対応した `micromidp-linuxdev` を必要とします。

- `--list-suites`
- `--install-only`
- `--suite ID --midlet ORDINAL`
- `--remove-suite ID`
- Wayland の表示
- `--app-id`
- version 1 の行プロトコル

古い実行環境では、一覧を読み込めません。実行ファイルには実行権限を付けてください。`lib-dir` には、実行環境が読む資材のディレクトリを指定します。ビルドの方法とオプションは、micromidp のリポジトリの `docs/LINUX.md` と `docs/LINUX-DEVICE-LAUNCHER.md` にあります。

## 設定（runtime.ini）

設定ファイルは `$XDG_CONFIG_HOME/bananui-utils/runtime.ini` です。`XDG_CONFIG_HOME` が未設定のときは、`~/.config/bananui-utils/runtime.ini` を使います。設定は `[runtime]` に書きます。

設定ファイルが無く、`/opt/micromidp` に次の 4 つがそろっている場合は、そのディレクトリの内容を使います。対象ディレクトリは環境変数 `BANANUI_MICROMIDP_DIR` で変えられます。

- `micromidp-linuxdev`
- `lib`
- `keymaps/kyf31.keymap`
- `micromidp-launch`

このとき、`executable`、`lib-dir`、`keymap`、`launcher` にはそのディレクトリのパスを使います。`scale` は `fit` になります。端末はふつうこの形で動きます。設定ファイルがあるときは、設定ファイルに書いた値だけを使います。足りない項目を既定の値で補いません。

設定の例は次のとおりです。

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

# 1 つのアプリだけ変える（グループ名は一覧に出る MIDlet-Name）
# [app:Candy Maze]
# screen=240x320
# scale=2
```

### 設定項目

| 項目 | 必須 | 説明 |
| --- | --- | --- |
| `executable` | 必須 | `micromidp-linuxdev` の絶対パスを指定します。 |
| `lib-dir` | 必須 | 実行環境が読む資材のディレクトリの絶対パスを指定します。 |
| `data-dir` | 任意 | データの保存先です。省略時は `$XDG_DATA_HOME/bananui-utils/j2me` を使います。`XDG_DATA_HOME` が未設定なら `$HOME/.local/share` を基準にします。 |
| `cache-dir` | 任意 | キャッシュの保存先です。省略時は `$XDG_CACHE_HOME/bananui-utils/j2me` を使います。`XDG_CACHE_HOME` が未設定なら `$HOME/.cache` を基準にします。 |
| `keymap` | 任意 | 物理キーの割り当てファイルを絶対パスで指定します。指定したファイルが無いと、設定の誤りになります。 |
| `font` | 任意 | MIDlet の中の日本語に使う BDF フォントを指定します。管理画面のフォントとは別です。未指定のときは、実行環境に組み込みの欧文フォントを使います。 |
| `scale` | 任意 | MIDP の画面をウィンドウに合わせる方法を指定します。 |
| `screen` | 任意 | MIDlet から見える画面の大きさを `幅x高さ`（16〜1024）で指定します。micromidp の既定は `240x320` です。 |
| `launcher` | 任意 | MIDlet の起動だけを任せるプログラムを絶対パスで指定します。指定したファイルが無いと、設定の誤りになります。 |

### 保存先（data-dir と cache-dir）

項目を省略したときに、古い `/tmp/mmdata` や `/tmp/mmcache` があり、動かしているユーザーのものであれば、そちらを使います。管理画面と `micromidp-launch` は同じ場所を使います。

### 表示とキーの割り当て

表示には Wayland を使います。`launcher` を指定しないときは、管理画面と同じ app ID（`org.bananui.J2ME`）で起動します。

micromidp は、`keymap` の指定が無いとキーの割り当てが空になります。そのため、画面が出てもキーで操作できません。端末では `keymaps/kyf31.keymap` を使います。KYF31 と KYF39 で同じファイルです。PC では実行環境の `targets/linuxdev/keymaps/pc-keyboard.keymap` を使います。PC 用の割り当てでは、Escape が終話キーです。

### ランチャー（launcher）

`launcher` を指定すると、MIDlet の起動だけを `executable` ではなくこのプログラムに任せます。管理画面は `--suite ID --midlet ORDINAL` を渡します。`screen` や `scale` の指定があれば、`--screen` と `--scale` も渡します。

表示、キーの割り当て、保存先は、ランチャーが決めます。`--screen` と `--scale` はランチャーの既定のあとに VM に渡るため、こちらの指定が優先されます。ランチャーは `data-dir` と同じ suite store を使う必要があります。

端末では、シェルの `micromidp-launch`（`ui/shell/data/micromidp/micromidp-launch`）を使います。このファイルは `scripts/build-micromidp.sh` が `/opt/micromidp/` に配置します。`micromidp-launch` を使うことで、管理画面から起動した MIDlet も、ワンタッチキーや待ち受けから直接起動した MIDlet と同じ 1 つの VM になります。前の VM を終えてから新しい MIDlet を起動します。終話キーの中断と終了のダイアログも効きます。

ランチャーで起動した MIDlet は、管理画面とは別に動きます。MIDlet の画面に入力が移ると、管理画面は閉じます。15 秒たっても画面が開かないときは、管理画面は理由を表示して残ります。

### 画面サイズと倍率（screen と scale）

`scale` には、次の値を使えます。

- `integer`: 整数倍にします（micromidp の既定）。
- `fit`: ウィンドウいっぱいに表示します。
- `none`: 等倍で表示します。
- 数値（例: `2`、`1.5`）: MIDP の 1 ピクセルを、画面の何ピクセルで描くかを指定します。

指定した大きさがウィンドウに入らないときは、収まるように縮めます。micromidp は Wayland の小数倍率に対応しています。画面のピクセルは、表示倍率（`shell.ini` の `[display] scale`）をかけた実際の画素です。幅 480 ピクセルの KYF31 では、240x320 の MIDlet は `fit` でも `2` でも 480x640 で描かれます。

`screen` は、176x208 などの機種向けの MIDlet に画面の大きさを合わせるときに使います。

### アプリごとの設定

`[app:名前]` のグループを使うと、1 つのアプリだけ `screen` と `scale` を変えられます。グループ名の「名前」には、一覧に出る MIDlet-Name を書きます。書かない項目は `[runtime]` の値を使います。

### 設定の誤りと読み直し

設定に誤りがあると、画面に理由と設定ファイルの場所を出します。設定を直したら、設定の画面で F5 か `#` を押して読み直します。一覧の画面で F5 か `#` を押すと、一覧を更新します。

## 操作

### 一覧画面

- 上下キーでアプリを選び、決定キーで詳細画面を開きます。
- 左ソフトキーでデータフォルダの選択画面（`--pick-j2me`）を開きます。
- JAR か KJX を選ぶと、登録の確認が出ます。登録の後に一覧を更新します。
- F5 か `#` で一覧を更新します。

### 詳細画面

- 上下キーで MIDlet を選び、決定キーか左ソフトキーで起動します。
- `launcher` を使わないときは、MIDlet が終わると一覧に戻ります。
- 右ソフトキーか Delete キーで削除の確認が出ます。削除すると、MIDlet と、RMS など suite の保存データも消えます。

### データフォルダからの登録と終了

- データフォルダで JAR か KJX を開くと、ファイルが管理画面に渡ります。
- 対象は、この携帯の中のファイルだけです。JAD とネットワーク上のファイルは登録できません。
- JAD を渡すと、「JADは未対応です。JARかKJXを選択してください」と表示されます。
- 登録を取り消すと、ファイルの選択からやり直せます。
- 終話キーで管理画面を閉じます。`launcher` を使わないときに MIDlet が動いていると、管理画面は実行環境に終了を頼みます。しばらく応答がなければ止めます。

### 処理の進め方

登録と削除は非同期で動きます。しばらく応答がなければ、処理をやめます。管理画面の操作は 1 つずつ順に行います。同じ suite store を別の実行環境のプロセスから同時に変える使い方はできません。

## 一覧の形式と同じ名前の JAR

実行環境は、`hello`、suite の行、MIDlet の行、件数、`bye` からなる version 1 の行プロトコルで一覧を返します。管理画面は、UTF-8、件数、順番、suite ID、終わりの行を確かめます。欠けた一覧は表示しません。

実行環境のファイル名による索引は、名前が同じで中身が違う JAR を区別できません。そのため、使い回す前に suite ID があるかと、入っている JAR の中身を照らし合わせます。中身が違えば、今のアプリと保存データを残し、新しい JAR の登録をエラーにします。アプリを更新したいときは、別のファイル名で追加し、古い suite を削除してください。

## 開発者向けの試験

次の試験は `ui/apps` で実行します。

- `meson test -C build`: 保存、一覧の応答、引数の作り方を確かめます。
- `scripts/smoke-j2me.sh`: 合成の実行環境を使う画面の試験です。phoc の上で動きます。
- `scripts/smoke-j2me-native.sh`: 本物の実行環境との試験です。

`scripts/smoke-j2me-native.sh` は、今の suite store を使いません。一時フォルダで登録、起動、削除を行います。実行には、micromidp に付いてくる SizeMIDlet のビルドと、次の環境が必要です。

- Bananui のシェル
- phoc
- wtype
- grim
- D-Bus
- ripgrep

実行環境のディレクトリには、`micromidp-linuxdev` と `lib/` が含まれるものを指定します。

```sh
BU_TEST_PREFIX=PREFIX \
BU_MICROMIDP_RUNTIME=/absolute/path/to/runtime \
BU_MICROMIDP_SIZE_JAR=/absolute/path/to/size.jar \
BU_MICROMIDP_KEYMAP=/absolute/path/to/pc-keyboard.keymap \
sh scripts/smoke-j2me-native.sh
```

## 実機での確認状況

実機での確認状況は、[CHANGELOG.md](../../../CHANGELOG.md) の「できること」を参照してください。
