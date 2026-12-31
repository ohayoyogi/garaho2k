# 待ち受け画面と通知（KYF31、KYF39 で共通）

この文書では、garaho2k（KYF31 と KYF39 で動く Debian の携帯 OS）の待ち受け画面、通知、メニュー、キー操作を説明します。設定ファイルの書式と、PC での試験手順もまとめます。

## 構成

待ち受け画面は、次の要素を表示します。

- 秒に合わせて動く壁紙
- 日付と曜日
- 通知の件数と最新の件名
- 左右ソフトキーのラベル

時計と電池残量は、最上部の共通バーに 1 行で表示します。電池データと設定は、待ち受け画面と共通バーで同じモデルを共有します。

主なソースファイルと役割は次のとおりです。

| ファイル | 役割 |
|---|---|
| `src/standby.c` | 待ち受け画面の状態管理と描画 |
| `src/homescreen.c` | 待ち受け画面の呼び出し |
| `src/notification_manager.c` | freedesktop Notifications の受信と通知一覧 |
| `src/cellular_manager.c` | モバイル通信の事業者名と電波の取得 |
| `src/jp_holiday.c` | 日本の祝日の計算 |
| `src/im_shortcuts.c` | `shell.ini` の `[keys]` の読み込み |

描画は Wayland の layer-shell ウィンドウに、Cairo と Pango で行います。携帯のコンポジタは既定で labwc です。部品がそろわない環境では phoc を使います。レイヤーは完成した画像を表示用バッファへコピーし、表示側が解放したバッファを再利用します。

ソフトキーでアプリを起動すると、アプリのウィンドウが表示されるまで待ち受け画面を残します。実行中アプリの表示は、ソフトキーの行より上に置きます。

## 設定ファイル（home.ini）

### ファイルの選び方と再読み込み

シェルは次の順で `home.ini` を探して読み込みます。

1. `$XDG_CONFIG_HOME/bananui/home.ini`（`$XDG_CONFIG_HOME` が未設定なら `~/.config/bananui/home.ini`）
2. `/etc/bananui/home.ini`

ユーザー用ファイルがあれば、そのファイルだけを読みます。ユーザー用ファイルが無いときだけ `/etc/bananui/home.ini` を読みます。2 つのファイルは混ぜません。足りない設定値には、組み込みの既定値を使います。

シェルは読み込んだ設定ファイルのディレクトリを監視し、変更があれば読み直します。誤った INI に更新したときは、直前の設定を保ちます。監視を始めた後にユーザー用ファイルを新しく作ったときは、シェルを再起動してください。ファイル変更通知が届かない共有ファイルシステムでも、再起動が必要です。

### 見本ファイルの既定値（data/home.ini）

シェルに付属する見本 `data/home.ini` の既定値は次のとおりです。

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

ユーザーごとに設定を変えるときは、`data/home.ini` を `~/.config/bananui/home.ini`（`$XDG_CONFIG_HOME` 設定時はその配下）へコピーして編集します。

- `wallpaper` に相対パスを書くと、設定ファイルのディレクトリを基準に探します。
- `left-app` と `right-app` には、インストール済みの `.desktop` ファイルの ID を指定します。ラベルを書いても、アプリ本体はインストールされません。
- 曜日の言語はセッションのロケールに従います。

### 端末の設定パッケージ（/etc/bananui/home.ini）

`devices/common/config-pkg/etc/bananui/home.ini` では、次の値を設定しています。

| 設定名 | 値 |
|---|---|
| `status-line` | `false` |
| `calendar` | `true` |
| `left-label` | `電話帳` |
| `left-app` | `org.bananui.Contacts.desktop` |
| `right-label` | `カメラ` |
| `right-app` | `org.bananui.Camera.desktop` |

### 表示項目と配置の切り替え

待ち受け画面の配置は、`home.ini` の次の設定で変わります。

| 設定名 | 動作 |
|---|---|
| `calendar=true` | 日付の下に今月のカレンダーを表示します。日曜と祝日は赤、土曜は青、今日は丸で示します。 |
| `status-line=false` | 共通バーの下にある事業者名と通信状態の行を消します。日付とカレンダーを上に詰めます。通知が無いときは通知の枠も出しません。通知が届くと、件数と最新の件名の枠を出します。 |
| `date=false` | 日付の行を消します。日付を自分で描く Flash の待ち受けと重ならないようにするための設定です。共通バーの時計は残ります。 |

祝日は `src/jp_holiday.c` が祝日法の規則（2020 年以降の規則）で計算します。対応範囲は 1980〜2099 年です。春分と秋分は近似式で求めます。振替休日と国民の休日も含みます。

## 壁紙と時計の描画

### 静止画の壁紙

`wallpaper` に画像ファイルを指定すると、GdkPixbuf で PNG や JPEG などの画像を読み込みます。`wallpaper-mode` は `cover` または `contain` を指定できます。透過画像にも対応します。文字を読みやすくするため、画像の上に暗幕を重ねます。画像が無いときや読めないときは、背景色で描きます。

### 秒に連動する動き

`wallpaper-animation=orbit` では、光点が現在の秒（小数秒を含む）に合わせて 60 秒で一周します。緩やかな波と光の尾も描きます。画像ファイルを指定したときは、画像の上に重ねます。この動きでは、動画や GIF のデコード、外部アニメーションエンジンは使いません。`wallpaper-animation=none` にすると、止まった表示になります。

光点の位置は、経過フレーム数ではなく現在の時刻から計算します。そのため、アプリから戻ったときや時刻を直した後も、その時刻の位置を表示します。壁紙は 0.25 秒の差でも変化します。

| 設定名 | 既定値 | 範囲 | 内容 |
|---|---|---|---|
| `animation-fps` | `12` | `1〜30` | 更新頻度の目安です。実際の頻度は描画の速さと Wayland のフレーム通知にも左右されます。 |
| `animation-seconds` | `10` | `0〜3600` | 壁紙を動かす秒数です。画面がついたとき（開いたとき、待ち受けに戻ったとき）とキーを押したときから数えます。過ぎると光点の無い静止画面で止まります。`0` にすると動かし続けます。 |

各フレームの描画後にタイマーを 1 つだけ予約し、待ち受け画面を閉じる・メニューへ移る・破棄するときに解除します。消灯中など、コンポジタから次のフレームが来ない間は描きません。動きが止まっている間は、待ち受け画面の再描画を予約しません。実機での消費電力と発熱は測っていません。

最上部の時計のタイマーは、待ち受け画面とは別に動きます。`clock-format` に秒（`%S`、`%T` など）があるときは毎秒描き直します。秒が無いときは毎分だけ描き直します。

### Flash の待ち受け

`wallpaper` に SWF ファイルの絶対パスを書くと、`flashlite-run` で背景として再生します。実行ファイルは `flash-command` で変えられます。

- 描く大きさは、待ち受けウィンドウの論理サイズです。画面への拡大には Cairo の既定補間を使います。
- `animation-fps` と `animation-seconds` は Flash の待ち受けにも効きます。
- 待ち受けが隠れたとき、消灯中、動く時間を過ぎた後は子プロセスを止め、最後のフレームを出します。
- 文字と通知は、シェルが上に重ねて描きます。
- Flash の音、キー、ネットワークは使いません。

`flash-quality` では、`low`、`medium`、`high` を指定できます。既定は `low` です。プレイヤーは CPU で描きます。`medium` と `high` はアンチエイリアスがあり、`low` より CPU を約 4 割多く使います（`machiuke01` で 0.94 コアと 0.65 コア）。`low` では図形の縁がギザギザになります。

## 状態の取り方

| 項目 | 取得元と動作 |
|---|---|
| 電池 | `/sys/class/power_supply/*` の `type=Battery` にある `present`、`capacity`、`status` を読みます。`0%` も有効です。USB / AC の値では代用しません。30 秒ごとと、udev の `power_supply` の通知で読みます。読めないときは「電池 --」と表示します。 |
| 通信の種類 | システムバスの NetworkManager から、`State` と `PrimaryConnectionType`（Wi-Fi、モバイル）を受け取ります。NetworkManager が無いときは、無線の状態の定期確認で Wi-Fi を出します。Bluetooth は BlueZ の `/org/bluez/hci0` の `Powered` を使います。変更通知を受けるだけで、接続や切断の操作はしません。 |
| 事業者名と電波 | シェルのモバイル通信の管理（`src/cellular_manager.c`）から受け取ります。モデムの管理は ModemManager（既定）か wroomd（予備）です。どちらでも同じように表示します。 |
| 通知 | セッションバスの `org.freedesktop.Notifications` から受け取ります。履歴のデータベースは作りません。 |
| 表示 | Wayland の layer-shell ウィンドウに Cairo と Pango で描きます。携帯のコンポジタは既定で labwc（部品がそろわないときは phoc）です。 |

## 通知

通知一覧では、新着の一覧表示、上下キーでの選択、1 件ずつの削除、アクションの呼び出し、`desktop-entry` によるアプリ起動ができます。保持する通知は最大 100 件です。通知はシェルが動いている間だけ保ちます。通知の件数は、メールや SMS の未読数とは別です。

期限と ID の扱いは次のとおりです。

- 期限を指定しない通知は、ポップアップが消えても一覧に残ります。
- 正の期限を指定した通知は、期限が来ると消えます。
- 期限に `0` を指定した通知は、無期限で残ります。
- `transient` かつ期限を指定しない通知は、4 秒で消えます。
- 既にある通知の ID を指定すると、別の D-Bus 接続からも差し替えや消去ができます。操作のシグナルは、最後にその通知を送った接続に返します。

通知を「開く」ときの動きは次のとおりです。

1. `default` アクションがあれば、それを送り元に返します。
2. `default` アクションが無ければ、最初のアクションを送り元に返します。
3. アクションが無ければ、`desktop-entry` のアプリを起動します。
4. どちらも無ければ、説明を出して通知を残します。

`resident` 以外の通知は、操作の後に一覧から消えます。通知の音、振動、ランプは feedbackd に頼みます（`patches/feedbackd/DESIGN.md`）。

## キー操作

### 待ち受け・通知一覧・メニューのキー

| 画面 | キー | 動作 |
|---|---|---|
| 待ち受け | 決定 | アプリのメニューを開きます。 |
| 待ち受け | 上 | 通知の一覧を開きます。 |
| 待ち受け | 下 | シェルの設定画面（主に明るさ。設定アプリではありません）を開きます。 |
| 待ち受け | 左ソフト、右ソフト | `left-app`、`right-app` のアプリを起動します。未設定や起動の失敗時は、待ち受け画面に理由を出します。 |
| 待ち受け | 数字、`*`、`#` | 電話番号を入力します。 |
| 通知一覧 | 上下、決定 | 通知を選び、開きます。 |
| 通知一覧 | 左ソフト、Delete | 選んだ通知を消します。 |
| 通知一覧 | 右ソフト、クリア | 待ち受け画面に戻ります。 |
| メニュー | 方向、決定、クリア | 選択やページ移動、起動、待ち受け画面への復帰を行います。 |
| どこでも | 終話 | 待ち受け画面に戻ります。 |

メニューは 3 列 × 4 行で並びます。数字でメニューを直接選ぶ機能と、階層のメニューはありません。

### 割り当てを変えられるキー（shell.ini の [keys]）

`src/im_shortcuts.c` は、`$XDG_CONFIG_HOME/bananui/shell.ini` があればそれを読みます。無ければ `/etc/bananui/shell.ini` を読みます。`[keys]` セクションで次の設定名を指定できます。

| 設定名 | 対象のキー |
|---|---|
| `f1`、`f2`、`f3` | 刻印 F1〜F3 のワンタッチキー（Linux の `KEY_F5`〜`KEY_F7`。別名 `user1`〜`user3`） |
| `f1-long`〜`f3-long` | 上記ワンタッチキーの長押し |
| `side` | サイドキー（`KEY_CAMERA`） |
| `mail`、`mail-long` | メールキー（`KEY_F3`） |
| `browser`、`browser-long` | ブラウザキー（`KEY_F4`） |

指定できる値は次のとおりです。

| 値 | 動作 |
|---|---|
| `none` | 何もしません。 |
| `home` | 待ち受け画面に戻ります。 |
| `switcher` | アプリを切り替えます。 |
| `manner` | 通常・マナー・サイレントを選びます。 |
| `record` | 画面の録画を開始・停止します。 |
| `touchpad` | キー面タッチを切り替えます。 |
| `launch:<desktop-id>` | アプリを起動します。`.desktop` まで書きます。 |
| `toast:<文>` | 待ち受け画面に 1 行の文を出します。 |

メールキーとブラウザキーは、待ち受け画面でだけ働きます。押すと `mail` または `browser` の動作を実行します。0.6 秒長押しすると `-long` の動作を実行します。アプリの中では、アプリのキーのまま渡します。文字入力中の F3 は改行です。

`side=manner` を指定すると、サイドキーを押すたびに通常・マナー・サイレントを順に選びます。カメラが前面にあるときは、サイドキーをカメラに渡します。

KYF31 の設定パッケージ（`devices/kyocera-kyf31/config-pkg/etc/bananui/shell.ini`）の例は次のとおりです。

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

KYF39 には、ワンタッチキーとキー面タッチがありません。

### Flash を開いているときのキー

ブラウザやデータフォルダから Flash を開いているときは、次のキーが働きます。

| キー | 動作 |
|---|---|
| クリア | Flash を閉じて、元のページや一覧に戻ります。入力欄の編集中は 1 文字消し、空欄でも閉じません。 |
| 終話 | Flash と、それを開いたアプリを閉じて、待ち受け画面に戻ります。 |
| 右ソフト | 長押しでも閉じず、SWF のキーとして渡します。 |

## PC での試験

試験は `ui/shell` ディレクトリで実行します。Ubuntu 24.04 では、次のパッケージと、先に入れておいた libbananui が必要です。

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

libbananui を別の prefix に入れたときは、`PKG_CONFIG_PATH` にその pkgconfig ディレクトリを足します。

自動試験は次の項目を確かめます。

- 設定、電池、描画、画像の透過と配置
- D-Bus 上の通知（更新、所有者の確認、アクション、期限、上限、ポップアップを作っている間の消去）

D-Bus の試験では、ポップアップを代わりのもので置き換えます。

ちらつきの試験は、`phoc`、`wtype`、`grim`、Python 3 を使って次のコマンドで動かします。必要なら `BSH_TEST_PREFIX` に libbananui の入れ先を指定します。

```sh
sh tests/smoke-layer-presentation.sh
```

この試験は、画面を出さない出力で、ゆっくり描き直す不透明なレイヤーの下に赤いウィンドウを置きます。撮った 40 枚の画像で、下の赤い画面が見えないことを確かめます。

`standby-preview`（`tests/standby-preview.c`）は、待ち受け画面の本体だけを描きます。最上部の共通バーは含みません。

## まだない機能

- アプリごとの未読の同期
- 通知の履歴の保存
- 画面での壁紙の選択
