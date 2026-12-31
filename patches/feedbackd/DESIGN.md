# 振動、通知ランプ、通知音のしくみ（feedbackd）

この文書は、garaho2k（KYF31 と KYF39 で動く Debian の携帯 OS）で振動、通知ランプ、通知音を扱う仕組みを説明します。この仕組みは KYF31 と KYF39 で共通です。

## 全体構成

通知からハードウェアまでの流れは次のとおりです。

```text
アプリ
  → libfeedback または D-Bus
  → UI セッションの feedbackd
  → evdev の FF_RUMBLE（振動）と LED クラス（ランプ）
  → カーネル
```

### パッケージとテーマ

Debian の feedbackd 0.8.2 に `debian-patches/0001-kyf31-feedback.patch` を当てています。`build.sh` は、armhf の Debian パッケージ（版 `0.8.2-1+kyf31`）を作成します。rootfs を作るとき（`rootfs/mk-rootfs.sh`）にも、このパッケージが入ります。libbananui の ABI は変えていません。

テーマは `devices/common/feedbackd/theme.json` です。設定パッケージ `kyf31-config` は、このテーマを `/usr/share/feedbackd/themes/kyocera,<機種>.json`（`kyocera,kyf31.json` または `kyocera,kyf39.json`）として配置します。ファイル名が端末の compatible 名と同じため、feedbackd はこのテーマを自動で選びます。`FEEDBACK_THEME` の指定は不要です。

手動で入れるときは `install.sh` を使います。`install.sh` は、パッケージ、テーマ、udev 規則、音の設定を入れます。このとき、テーマは `kyocera,kyf31.json` の名前で入ります。

### セッションバスと実行権限

feedbackd とアプリは、UI セッションのセッションバスを使います。このセッションバスは、コンポジタを `dbus-run-session` で起動するときのものです（`boot/initramfs/kyf31-bananui`）。既定のコンポジタは `labwc` です。部品がそろわないときは `phoc` を使います。feedbackd はシステムバスには置きません。

UI セッションは一般ユーザー `phone` で動きます。`seatd` が使えないときだけ `root` で動きます。feedbackd も、UI セッションと同じユーザーで動きます。

feedbackd は D-Bus 起動（`sound/org.sigxcpu.Feedback.service`）を使います。最初のクライアントであるシェルの `lfb_init()` が呼び出したときに、着信音と通知の音量で起動します。

一般ユーザーで動くため、feedbackd はランプの `trigger` への書き込みと wake lock を `bananui-sysd`（`system/sysd`）に依頼します。`bananui-sysd` は特権の操作を受け持ちます。依頼には、パッチの `led-grant` と `wakelock feedback <ミリ秒>` を使います。`root` で動くとき、feedbackd は自分で `/sys/power/wake_lock` に書き込みます。

### 音の出力

音は、ALSA の dmix（`sound/asound.conf`）を使います。

## イベントとテーマ

### テーマの 3 つの層

テーマは `full`（通常）、`quiet`（マナー）、`silent`（サイレント）の 3 つの層を重ねます。`full` の層は音、`quiet` の層は振動、`silent` の層はランプです。全体のプロファイル設定に対する動作は次のとおりです（`src/fbd-feedback-theme.c:343`）。

| 全体のプロファイル設定 | 有効になる層 | 動作 |
| :--- | :--- | :--- |
| `full` | `full`、`quiet`、`silent` | 音、振動、ランプ |
| `quiet` | `quiet`、`silent` | 振動、ランプ |
| `silent` | `silent` | ランプのみ |

### 使うイベント

使うイベントと、各イベントを送るプログラムは次のとおりです。

| イベント名 | 送信元 | 音 | ランプ | 動作と備考 |
| :--- | :--- | :--- | :--- | :--- |
| `phone-incoming-call` | シェル（`ui/shell/src/call.c`） | `phone-incoming-call` | 白（点灯） | 着信中は繰り返します。応答、拒否、終話で終えます。 |
| `message-new-sms` | シェルの通知（`ui/shell/src/notification_manager.c`） | `message-new-instant` | — | 音と振動は 1 回です。 |
| `x-kyf31-unread-message` | シェルの通知のヒント | — | 青（0.5 Hz、`frequency 500` で点滅） | 未読の SMS のランプです。通知を消すまで続きます。 |
| `x-kyf31-missed-call` | シェルの通知のヒント | — | 白（0.5 Hz、`frequency 500` で点滅） | 不在着信のランプです。通知を消すまで続きます。 |
| `battery-low` | シェル（`ui/shell/src/homescreen.c`） | `battery-low` | 赤（点灯） | — |
| `alarm-clock-elapsed` | 時計のアラーム（`ui/clock/src/alarmd.c`、アプリ ID `org.bananui.Clock`） | なし | 白（点灯） | アラームの音は時計が自分で鳴らすため、テーマに音は有りません。 |
| `screen-capture` | 画面の録画（`ui/shell/src/screen_record.c`）、キー面タッチの切り替え（`ui/shell/src/touchpad.c`） | — | — | 短い振動です。 |
| `timeout-completed` | なし | `complete` | 緑（点灯） | テーマには定義がありますが、現在これを送るプログラムは有りません。 |

### マナーモード

マナーモードは、設定アプリとシェルの `manner` キー（サイドキー）で選びます。

| 名前 | feedbackd の値 | 説明 |
| :--- | :--- | :--- |
| 通常 | `full` | 音、バイブ、LED |
| マナー | `quiet` | バイブと LED |
| サイレント | `silent` | LED のみ |

通話中と、マナーモードが `full` 以外のときは、シェルがメディアの音（アプリが鳴らす音）を消します（`ui/shell/src/manner.c`）。

## D-Bus の使い方

この節では、feedbackd 0.8.2 の D-Bus 仕様と garaho2k での扱いを説明します。

### 通常の通知イベント

インターフェースは `org.sigxcpu.Feedback`、パスは `/org/sigxcpu/Feedback` です。次のメソッドを使います。

- `TriggerFeedback(s app_id, s event, a{sv} hints, i timeout) → u id`
- `EndFeedback(u id)`

`timeout` の値の意味は次のとおりです。

- `-1`：各フィードバックを 1 回だけ実行します。
- `0`：フィードバックを繰り返します。
- 正の値：秒数を表します。期限が来たとき、feedbackd は実行を途中で打ち切りません。繰り返しだけを止めます（`src/fbd-event.c:53,76,402`）。

D-Bus の接続が切れると、イベントは終わります（`doc/feedbackd.rst:23`）。ランプは自然には終わりません。そのため、ランプを含むイベントは `timeout` に `-1` を指定しても残ります。呼び出した側が `EndFeedback` で終える必要があります。イベントを保つには、イベントに紐づく接続を維持する必要があります。

### アプリ ID と重要通知

アプリ ID には逆 DNS 形式を使います（例：`org.bananui.Shell`、`org.bananui.Clock`）。デーモンは空でない文字列を求めます。設定のパスに使うとき、デーモンは英数字以外を `-` に変えて小文字にします。そのため、違うアプリ ID がぶつかることがあります（`src/fbd-feedback-manager.c:112,453`）。

アプリ ID は認証ではありません。UI のアプリは同じユーザーで動くため、どのアプリもほかのアプリ ID を名乗れます。重要通知のヒント（`important`）は、許可リストしだいで全体の設定を超えられます（`src/fbd-feedback-manager.c:238,751`）。MIDlet には `important` を与えません。

### 生振動（Haptic）

生振動には `org.sigxcpu.Feedback.Haptic.Vibrate(s app_id, a(du) pattern) → b` を使います。`pattern` の仕様は次のとおりです（`data/org.sigxcpu.Feedback.Haptic.xml:13`、`src/fbd-haptic-manager.c:19,53`）。

- 振幅は 0 から 1 です。振幅 0 は休みです。
- 長さの単位はミリ秒です。
- 組の数は最大 10 組です。
- 1 組の長さは最大 10000 ミリ秒です。超えた分は切り詰めます。

端末の振動は、強弱をほとんど持ちません。空の配列は、設定とデバイスにかかわらず停止として成功します。戻り値 `false` は、デバイスが無い場合、`silent` の場合、競合がある場合などを含みます。

イベントの振動は、Haptic の振動を止めることがあります。同じ接続と同じアプリ ID から再度指定すると、前の振動を置き換えます。接続が切れると、振動は止まります。Flash Lite の `StartVibrate` は、この Haptic に変換して送ります（`ui/flashlite/src/device.rs`）。

任意の色のランプや ON/OFF の並びを指定する標準の D-Bus API は、feedbackd 0.8.2 には有りません。

## パッチの内容

`debian-patches/0001-kyf31-feedback.patch` による変更点は次のとおりです。

### ランプの制御と点滅

`pattern` の無いカーネルでも、ランプは点灯します。点滅には `timer` trigger を優先します。`timer` trigger はドライバの `blink_set` を通ります。そのため、点滅の機能を持つ部品（KYF31 の LV5216）であればハードウェアで点滅でき、スリープ中も点滅を続けられます。`timer` が使えないときは `pattern` trigger を使います。`pattern` trigger はソフトウェアで進むため、s2idle 中は止まります。

### ランプ状態の保存と復元

ふだんは充電の trigger がランプを持っています。feedbackd は、ランプを使う前の `trigger`、`brightness`、`multi_intensity` を `/run/feedbackd/` に保存します。feedbackd は、最後の通知が終わったとき、正常に終わるとき、次に起動したときに保存した状態を戻します。

### 振動と wake lock

上流の feedbackd 0.8.2 は、GLib のタイマーで振動パターンを進めます（`src/fbd-feedback-vibra-pattern.c:183`）。パッチ適用済みの feedbackd は、振動時に期限付きの wake lock を取ります。期限は、パターンの長さに 2 秒を足した時間です。振動が終わると、feedbackd は wake lock を放します。

一般ユーザーのときは、`bananui-sysd` に wake lock を頼みます。このときの期限は、1 回あたり最大 60 秒です。wake lock が取れないときは、取らずに振動を続けます。この場合、スリープ中に振動が遅れることがあります。長時間の着信では、wake lock の保持により電池を消費します。

### udev 規則

udev 規則 `/etc/udev/rules.d/90-feedbackd.rules`（リポジトリ内は `devices/common/udev/90-feedbackd.rules`）は、配布版の同じ名前の規則を上書きします。この規則は、振動と `rgb:indicator` だけを見つけます。ライト（`torch`）とキーのバックライトには触りません。

### 初期プロファイル

初期のプロファイルは `full` です。

## 未確認の事項

次の事項は未確認です。

### スリープ中のランプのハードウェア点滅

スリープ中にランプがハードウェアで点滅するかは未確認です。LV5216 のドライバがハードウェア点滅に対応しているかどうかと、スリープ中に電源が保たれるかどうかは未確認です。ハードウェア点滅にはドライバの対応が必要であり、チップの仕様だけでは判断できません（[LED クラスの説明](https://docs.kernel.org/leds/leds-class.html)、[LV5216CS データシート](https://www.onsemi.com/pub/Collateral/ENA1968JP-D.PDF)）。

### Profile の保存

`Profile` の保存（GSettings / dconf）が、セッションをまたいで効くかは未確認です。再起動の後も効くかどうかも未確認です。

### micromidp（J2ME）とベンダーの拡張 API

次の API の振動とランプは未確認です。

- micromidp（J2ME）の [Display.vibrate(int)](https://nikita36078.github.io/J2ME_Docs/docs/midp-2.0/javax/microedition/lcdui/Display.html)
- KDDI ezplus 2.5 の [com.kddi.system.DeviceController](https://nikita36078.github.io/J2ME_Docs/docs/ezplus_2.5/com/kddi/system/DeviceController.html)
- DoJa の [com.nttdocomo.ui.PhoneSystem](https://www.docomo.ne.jp/english/binary/pdf/service/developer/make/content/iappli/technical_data/doja/jguidefordoja5_x_en_080527.pdf)

MIDP の `Display.vibrate(int)` は、前面時のみ非同期で振動する仕様です。`0` は停止、再指定は置換、負数は例外、非対応は `false` です。なお、`Display.flashBacklight(int)` はディスプレイのバックライトを点滅させる API です。通知ランプやキーのバックライトとは別です。

DoJa は garaho2k では動きません。DoJa の `PhoneSystem` は、`isAvailable(DEV_VIBRATOR)` と `setAttribute(DEV_VIBRATOR, ATTR_VIBRATOR_ON/OFF)` で連続 ON/OFF を行う仕様です。公開資料では、標準 DoJa の通知ランプ API は確認できていません。

KDDI の `com.kddi.system.DeviceController` は、`getInstance(String)`、`setAttribute(int,int)`、`getAttribute(int)` でメーカー拡張デバイスを扱います。非対応のときは `DeviceNotSupportedException` を投げます。

公開資料からは、これらの振動やランプのデバイス名と値が分かりません。そのため、推測では作りません。

## 参照ソース

参照する feedbackd のソースは、Debian trixie の [feedbackd 0.8.2 orig tarball](https://deb.debian.org/debian/pool/main/f/feedbackd/feedbackd_0.8.2.orig.tar.xz) です。本文中の `src/`、`data/`、`doc/` などのパスと行番号は、この改変前のソースのものです。
