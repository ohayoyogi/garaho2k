# 待ち受け画面と通知

garaho2k（KYF31 / KYF39 共通）の待ち受け画面、通知一覧、アプリメニュー、キー割り当て、および設定ファイル `home.ini` の仕様です。

---

## 構成

待ち受け画面には次の要素を表示します（時計と電池残量は最上部の共通バーに表示し、電池データと設定を共有します）。

- 秒に連動して動く壁紙（または静止画・Flash 待ち受け）
- 日付・曜日・カレンダー
- 通知件数と最新の件名
- 左右ソフトキーのラベル

| ファイル | 役割 |
|---|---|
| `src/standby.c` | 待ち受け画面の状態管理と描画 |
| `src/homescreen.c` | 待ち受け画面の呼び出し |
| `src/notification_manager.c` | `org.freedesktop.Notifications` の受信と通知一覧 |
| `src/cellular_manager.c` | モバイル通信の事業者名・電波強度の取得 |
| `src/jp_holiday.c` | 日本の祝日計算（1980〜2099 年、振替休日・国民の休日対応） |
| `src/im_shortcuts.c` | `shell.ini` の `[keys]` 読み込み |

描画は Wayland の layer-shell ウィンドウへ Cairo / Pango で行います（既定コンポジタは `labwc`、フォールバックは `phoc`）。ソフトキーからアプリを起動すると、アプリウィンドウが表示されるまで待ち受け画面を維持します。

---

## 設定ファイル（`home.ini`）

### 探索順と再読み込み

1. `$XDG_CONFIG_HOME/bananui/home.ini`（未設定時は `~/.config/bananui/home.ini`）
2. `/etc/bananui/home.ini`

ユーザー用ファイルが存在する場合はそのファイルのみを読み込み、システム設定とはマージしません（省略項目は組み込み既定値を使用）。設定ファイルのディレクトリを監視して変更時に自動再読み込みします（不正な INI の場合は直前の設定を維持。監視開始後にユーザー用ファイルを新規作成した場合や監視非対応ファイルシステムでは再起動が必要）。

### 見本ファイルの既定値（`data/home.ini`）

```ini
[home]
wallpaper=
wallpaper-mode=cover
wallpaper-animation=orbit
animation-fps=12
animation-seconds=10
font=Noto Sans CJK JP
date-format=%Y年%m月%d日 (%a)
clock-format=%H:%M
left-label=電話帳
left-app=
right-label=J2ME
right-app=micromidp.desktop
```

- `wallpaper` に相対パスを指定した場合は設定ファイルのディレクトリ基準で解決します。
- `left-app` / `right-app` にはインストール済み `.desktop` ファイルの ID を指定します。
- 端末向け設定パッケージ（`devices/common/config-pkg/etc/bananui/home.ini`）では、`status-line=false`、`calendar=true`、`left-app=org.bananui.Contacts.desktop`、`right-label=カメラ`、`right-app=org.bananui.Camera.desktop` を設定しています。

### 表示項目の切り替え

| 設定名 | 動作 |
|---|---|
| `calendar=true` | 日付の下に当月カレンダーを表示（日曜・祝日は赤、土曜は青、当日は丸印） |
| `status-line=false` | 共通バー直下の事業者名・通信状態行を非表示にし、日付とカレンダーを上詰め。通知がない場合は通知枠も非表示 |
| `date=false` | 日付行を非表示（日付を独自描画する Flash 待ち受けとの重複回避用。共通バーの時計は維持） |

---

## 壁紙と時計の描画

- **静止画壁紙**: `wallpaper` に画像ファイルを指定すると GdkPixbuf で読み込み、`wallpaper-mode`（`cover` / `contain`）で配置し、文字視認性のため暗幕を重ねます。
- **秒連動アニメーション**: `wallpaper-animation=orbit` では現在時刻（小数秒含む）から光点位置を計算し 60 秒で 1 周します（`wallpaper-animation=none` で静止表示）。フレームごとに 1 タイマーのみ予約し、消灯中や停止中は再描画しません。
  - `animation-fps`: `1`〜`30`（既定 `12`）
  - `animation-seconds`: `0`〜`3600`（既定 `10`。画面点灯・キー操作からの継続秒数、`0` で常時動作）
- **上部時計**: `clock-format` に秒（`%S`、`%T` 等）を含む場合は毎秒、それ以外は毎分更新します。
- **Flash 待ち受け**: `wallpaper` に SWF ファイルの絶対パスを指定すると `flashlite-run`（`flash-command` で変更可能）で背景再生します。音声・キー・ネットワークは無効で、非表示時・消灯時・`animation-seconds` 経過後は子プロセスを停止して最終フレームを保持します。`flash-quality` は `low`（既定）・`medium`・`high` を指定でき、`low` はアンチエイリアスを省いて CPU 負荷を抑えます。

---

## 状態の取得元

| 項目 | 取得元 |
|---|---|
| 電池 | `/sys/class/power_supply/*` の `type=Battery`（30 秒周期および udev イベント） |
| 通信種別・Bluetooth | NetworkManager（不在時は無線状態の定期確認）、BlueZ `/org/bluez/hci0` |
| 事業者名・電波 | `src/cellular_manager.c`（ModemManager 既定 / wroomd 予備） |
| 通知 | セッションバス `org.freedesktop.Notifications`（メモリ上に最大 100 件保持） |

---

## 通知の動作

- 期限未指定の通知はポップアップ終了後も一覧に残り、`0` 指定は無期限、正の値は期限到達で削除、`transient` かつ期限未指定は 4 秒で削除されます。
- 通知を開いた際の優先順: (1) `default` アクション → (2) 先頭アクション → (3) `desktop-entry` のアプリ起動 → (4) 説明表示のみ。`resident` 以外の通知は操作後に一覧から削除されます。
- 音・振動・通知 LED は `feedbackd` に委譲します（[`patches/feedbackd/DESIGN.md`](../../../patches/feedbackd/DESIGN.md)）。

---

## キー操作とキー割り当て

### 基本操作

| 画面 | キー | 動作 |
|---|---|---|
| 待ち受け | 決定 | アプリメニューを開く（3 列 × 4 行） |
| 待ち受け | 上 / 下 | 通知一覧 / シェル設定（明るさ・機内モード）を開く |
| 待ち受け | 左ソフト / 右ソフト | `left-app` / `right-app` を起動 |
| 待ち受け | 数字、`*`、`#` | 電話番号入力を開始 |
| 通知一覧 | 上下・決定 / 左ソフト・Delete / 右ソフト・クリア | 選択して開く / 1 件削除 / 待ち受けへ戻る |
| メニュー | 方向・決定・クリア | 選択・ページ移動・起動・待ち受けへ戻る |
| 共通 | 終話 | 待ち受けへ戻る |

### `shell.ini` の `[keys]` 割り当て

`$XDG_CONFIG_HOME/bananui/shell.ini`（なければ `/etc/bananui/shell.ini`）の `[keys]` で以下のキーに動作を割り当てられます（`mail` / `browser` は待ち受け時のみ有効、長押し判定は 0.6 秒）。

- 対象キー: `f1`〜`f3`（別名 `user1`〜`user3`、刻印ワンタッチキー。KYF39 にはなし）、`f1-long`〜`f3-long`、`side`、`mail`、`mail-long`、`browser`、`browser-long`
- 指定可能な値: `none`、`home`、`switcher`、`manner`、`record`、`touchpad`、`launch:<desktop-id>`、`toast:<文>`

```ini
[keys]
f1=record
f2=launch:micromidp.desktop
f3=switcher
f3-long=touchpad
side=manner
mail=toast:メールは未実装です
mail-long=launch:org.bananui.Messages.desktop
browser=launch:keypad-browser-kyf31.desktop
browser-long=launch:micromidp.desktop
```

### Flash 再生中のキー

ブラウザやデータフォルダから Flash を開いている間は、**クリア**で Flash を閉じて元画面へ戻り（入力欄編集中は 1 文字削除）、**終話**で起動元アプリごと閉じて待ち受けへ戻ります。**右ソフト**は長押しでも閉じず SWF へ渡します。

---

## PC でのテスト

`ui/shell` ディレクトリで実行します（事前に `libbananui` をインストールしてください）。

```sh
sudo apt-get install build-essential pkg-config meson ninja-build \
  libglib2.0-dev libcairo2-dev libpango1.0-dev libwayland-dev \
  wayland-protocols libxkbcommon-dev libgdk-pixbuf-2.0-dev \
  libgnome-desktop-3-dev libfeedback-dev \
  libanthy-dev librsvg2-dev fonts-noto-cjk dbus-x11
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
```

別 prefix に `libbananui` を配置した場合は `PKG_CONFIG_PATH` を設定してください。レイヤー描画のちらつき回帰テストは以下で実行できます（`phoc`、`wtype`、`grim`、Python 3 が必要）。

```sh
sh tests/smoke-layer-presentation.sh
```

---

## 制限事項

- アプリごとの未読数同期、通知履歴の永続保存、UI 上からの壁紙ファイル選択には対応していません。
