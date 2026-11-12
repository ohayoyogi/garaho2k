# KYF31向け待受・通知の初期実装

KYF31向け待受・通知・メニューの設定とホストでの確認手順。

同日更新：ユーザー指定により秒連動の動く壁紙を追加。中央の大時計と本文の電池表示を外し、最上部の共通バーで電池残量と秒付き時計を一行表示するようにした。

## 基準と変更範囲

- 基準：`kyf31-device`。
- libbananui：`aa7edf259fb27036682d23556f6c92c5be6560b2`、igel-interpreter：`4fcf8c8e4522209485454d343f14cacf6ea922a7`。
- 基準版の日本語入力、グローバル終話キー、開閉時の出力制御を維持。`input_method.c`、`shell.c`、`layerwindow.c`とlibbananuiは今回変更していない。
- 待受の状態管理・描画を`standby.c`へ分離し、既存`homescreen.c`から呼ぶ。通知一覧は既存のfreedesktop Notifications受信処理へ追加。新しいコンポジターやカーネルは不要。

## 初期版で追加したこと

| 機能 | 内容と限界 |
|---|---|
| 待受 | 秒に連動する壁紙、日付・曜日、通知件数・最新件名、ソフトキー。時計と電池は最上部の共通バーに一行表示。配置は固定 |
| 壁紙 | GdkPixbufによるPNG/JPEG等の読込み、cover/contain、透過画像、文字を読みやすくする暗幕。画像なし・読込み失敗時は背景色 |
| 状態表示 | 電池・充電、接続種別、Bluetooth電源、既存wroomdの事業者名。取得できない電池は「電池 --」、他は非表示。電波バー・マナー表示は未実装 |
| 左右ソフトキー | インストール済みのdesktop IDと表示ラベルを設定。未設定・起動失敗時は待受に理由を表示 |
| 通知 | 新着一覧、上下選択、個別消去、actionsの呼出し、desktop-entryによるアプリ起動。最大100件、セッション中のみ保持 |
| メニュー | 既存アプリ一覧を3列×4行に変更し、240×427で見出しと重ならない余白に調整。既存の方向キー・決定・ページ移動を利用 |

通知件数はメールやSMSの未読件数とは異なる。標準の期限未指定通知はポップアップが消えても一覧に残す。明示的な正の期限は期限切れ、0は無期限、transientかつ期限未指定は4秒で消去する。既存の通知IDを指定すれば、別のD-Bus接続からも差し替えや消去ができる。操作のシグナルは最後にその通知を送った接続へ返す。

「開く」はdefaultアクションを優先し、なければ最初のアクションを送信元へ返す。アクションがない場合はdesktop-entryを使う。両方なければ説明を表示して通知を残す。resident以外は操作後に一覧から消える。通知の音・振動は既存feedbackdへ渡し、実機動作は別に確認する。

## キー

| 画面 | キー | 動作 |
|---|---|---|
| 待受 | 決定 | アプリメニュー |
| 待受 | 上 | 新着通知一覧 |
| 待受 | 下 | 既存の設定画面（主に明るさ。総合設定ではない） |
| 待受 | 左ソフト／F1、右ソフト／F2 | 設定したアプリを起動 |
| 待受 | 数字・*・# | 既存のダイヤル入力 |
| 通知一覧 | 上下、決定 | 選択、通知を開く |
| 通知一覧 | 左ソフト／F1／Delete | 選択通知を消去 |
| 通知一覧 | 右ソフト／F2／クリア | 待受へ戻る |
| メニュー | 方向、決定、クリア | 選択・ページ移動、起動、待受へ戻る |
| 共通 | 終話 | 基準版のグローバル処理で待受へ戻る |

KYF31のF1/F2相当の対応は基準版に含まれる。ホスト試験のキー注入と実機のevdev配線は区別する。数字によるメニュー直接選択、階層メニュー、任意ウィジェット編集は未追加。

## 設定

起動前に`data/home.ini`を`~/.config/bananui/home.ini`へコピーして編集する。`XDG_CONFIG_HOME`設定時はその配下。ユーザー用ファイルがなければ`/etc/bananui/home.ini`を読み、さらに不足した値は組込み既定値を使う。システム用とユーザー用の二つのファイルをマージする方式ではない。

```ini
[home]
wallpaper=wallpaper.png
wallpaper-mode=cover
wallpaper-animation=orbit
animation-fps=12
font=Noto Sans CJK JP
date-format=%Y年%m月%d日 (%a)
clock-format=%H:%M:%S
left-label=電話帳
left-app=
right-label=J2ME
right-app=micromidp.desktop
```

壁紙の相対パスは設定ファイルのディレクトリ基準。`left-app`は実際の電話帳のdesktop IDを指定する。`right-app`も実環境のIDに合わせる。ラベルを付けるだけでは電話帳やmicromidpはインストールされない。曜日の言語はセッションのロケールに従う。

選ばれた設定ファイルのディレクトリを監視して再読込みする。誤ったINIへの更新では直前の設定を維持する。監視開始後に別のユーザー用ファイルを新設しても選択先は切り替わらないので、最初の配置後はシェルを再起動する。ファイル変更通知が届かない共有ファイルシステムでも再起動が必要。

## 秒連動の壁紙

`wallpaper-animation=orbit`では光点が現在の秒（小数秒を含む）に従って60秒で一周する。緩やかな波と光の尾も描画する。画像ファイルの壁紙を指定した場合は、その上に重ねる。動画やGIFのデコード、外部アニメーションエンジンは使わない。`none`で静止表示へ切り替えられる。

経過フレーム数ではなく現在のローカル時刻から位置を計算するため、アプリから戻った時や時刻の修正後は、その時刻の位置を表示する。壁紙は0.25秒の差でも変化する。時計は最上部で1秒ごとに更新し、`clock-format`で書式を変更できる。電池データと設定は待受とバーで同じモデルを共有する。

`animation-fps`は既定12、1〜30の上限設定。実際の更新数は描画速度とWaylandのフレーム通知にも依存する。タイマーを各フレームの描画後に一つだけ予約し、待受を閉じる・メニューへ移る・破棄する際に解除する。消灯等でコンポジターから次のフレームが届かない間は連続描画を予約しない。最上部の時計の1秒タイマーは別に存在する。実機の消費電力・発熱・適切なfpsは未測定。

単独の`standby-preview`は待受本文だけを描くため、別ウィンドウの最上部バーは含まない。時計と電池を含む完成画面はphocでの画面試験を参照する。

## 状態の取得経路

- 電池：`/sys/class/power_supply/*`のtype=Battery、present、capacity、status。0%も有効。USB/ACの値を代用しない。30秒間隔の読取り。
- 通信：system D-BusのNetworkManager、StateとPrimaryConnectionType。BlueZの`/org/bluez/hci0`、Powered。変更通知を購読し、接続・切断の操作は行わない。
- モバイル：既存Bananuiのwroomd SIMスロット経由。機種側モデム対応は追加していない。
- 通知：session D-Busの`org.freedesktop.Notifications`。通知の履歴データベースは作成しない。
- 表示：phoc/Waylandの既存layer-shellウィンドウ上でCairo/Pango描画。ディスプレイドライバやDRM設定は変更しない。

## ホストでの再現

テーマのルートには`src/libbananui`と`src/bananui-shell`、`scripts`がある。Ubuntu 24.04／WSL2で次の開発用依存を用意した。

```sh
sudo apt-get install build-essential pkg-config meson ninja-build \
  libglib2.0-dev libcairo2-dev libpango1.0-dev libwayland-dev \
  wayland-protocols libxkbcommon-dev libgdk-pixbuf-2.0-dev \
  libgnome-desktop-3-dev libcallaudio-dev libfeedback-dev \
  libanthy-dev librsvg2-dev fonts-noto-cjk dbus-x11
bash scripts/build-bananui-standby.sh
```

ビルド先とインストール先はテーマ内の`build/bananui-host`。ホストの`/usr`や端末にはインストールしない。Alpine/postmarketOS側のパッケージ更新は別作業で、新しい直接依存は`gdk-pixbuf-2.0`の開発用パッケージ。既存のAnthy/Pango依存も引き続き必要。

画面試験では`phoc`、`wtype`、`grim`を追加し、次を実行する。

```sh
bash scripts/smoke-bananui-standby.sh
```

独立したD-Busとheadless出力を使い、物理480×854／scale=2、論理240×427で撮影する。既存セッションを置き換えず、実機にも接続しない。表示する通知・追加アプリ・壁紙はテスト用。設定の変更通知を確実に試すため、設定はLinuxの一時ディレクトリに置く。

自動テストは設定・電池・描画・画像の透過/配置と、実D-Bus上の通知更新・所有者確認・アクション・期限・上限・ポップアップ生成中の消去を検証する。D-Busテストだけはグラフィカルポップアップを代替し、実ポップアップはheadless試験で扱う。

## 次の検証

この初期版を対象環境向けにビルドし、実機で壁紙・電池表示・F1/F2・通知→起動→終話・開閉復帰を確認する。成功条件はテンキーだけでその往復ができ、既存の日本語入力と開閉処理に退行がないこと。繰返しクラッシュ、終話で復帰できない、開閉後に表示不能の場合は導入を広げず基準版へ戻して切り分ける。

未実装：アプリ別の正確な未読同期、通知の一括消去・永続履歴、ウィジェット編集、GUIの壁紙選択、マナー状態、設定パネルの拡充、数字によるメニュー直接選択、背面画面、J2MEのpause/resume/終了ポリシー。取説由来の全128行を完成したという扱いにはしない。
