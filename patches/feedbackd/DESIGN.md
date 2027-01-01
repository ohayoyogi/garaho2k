# 振動・通知ランプ・通知音の設計（feedbackd）

garaho2k（KYF31 / KYF39 共通）において、振動・通知 LED・通知音を `feedbackd` で制御する仕組みとパッチの内容を説明します。

---

## 全体構成

通知イベントからハードウェア出力までの流れは次のとおりです。

```text
アプリケーション
  → libfeedback または D-Bus
  → UI セッションの feedbackd
  → evdev (FF_RUMBLE 振動) / LED クラス (通知ランプ) / ALSA dmix (通知音)
  → カーネル
```

### パッケージとテーマ

- Debian `trixie` の `feedbackd 0.8.2-1` に `debian-patches/0001-kyf31-feedback.patch` を適用し、`build.sh` で `armhf` パッケージ（`0.8.2-1+kyf31`）を生成します（`libbananui` の ABI 変更はありません）。rootfs 構築（`rootfs/mk-rootfs.sh`）にもこのパッケージを組み込みます。
- テーマは `devices/common/feedbackd/theme.json` です。設定パッケージ `kyf31-config` により `/usr/share/feedbackd/themes/kyocera,<機種>.json`（`kyocera,kyf31.json` または `kyocera,kyf39.json`）として配置されるため、端末の Device Tree `compatible` 名によって自動選択されます（`FEEDBACK_THEME` の設定は不要です）。
- 手動導入には `install.sh` を使用できます（パッケージ、テーマ、udev 規則、ALSA・D-Bus サービス設定を配置）。

### セッションバスと権限

- `feedbackd` は UI セッションのセッション D-Bus（`boot/initramfs/kyf31-bananui` が `dbus-run-session` で起動）上で、UI と同じユーザー（既定は一般ユーザー `phone`）として動作します。システムバスには配置しません。
- D-Bus activation（`sound/org.sigxcpu.Feedback.service`）により、シェルの `lfb_init()` 呼び出し時に着信音・通知用音量プロファイルで起動します。
- 一般ユーザー権限で動作するため、LED の `trigger` 書き込みと wake lock の取得は特権デーモン `bananui-sysd`（`system/sysd`）へ `led-grant` および `wakelock feedback <ミリ秒>` で依頼します（root 起動時は `/sys/power/wake_lock` へ直接書き込みます）。
- 通知音は ALSA `dmix`（`sound/asound.conf`）経由で出力します。

---

## イベントとテーマ

### プロファイル階層

テーマは `full`（通常）、`quiet`（マナー）、`silent`（サイレント）の 3 層を重ねる構成です。

| 全体プロファイル | 有効になる層 | 動作 |
|---|---|---|
| `full`（通常） | `full`、`quiet`、`silent` | 音・振動・LED |
| `quiet`（マナー） | `quiet`、`silent` | 振動・LED |
| `silent`（サイレント） | `silent` | LED のみ |

マナーモードは設定アプリまたはサイドキー（`manner` 割り当て）から切り替えます。通話中および `full` 以外のプロファイルでは、シェルがメディア音声をミュートします（`ui/shell/src/manner.c`）。

### 使用するイベント

| イベント名 | 送信元 | 音 | ランプ | 動作・備考 |
|---|---|---|---|---|
| `phone-incoming-call` | シェル（`ui/shell/src/call.c`） | `phone-incoming-call` | 白（点灯） | 着信中は繰り返し、応答・拒否・終話で終了 |
| `message-new-sms` | シェル通知（`ui/shell/src/notification_manager.c`） | `message-new-instant` | — | 音と振動を 1 回実行 |
| `x-kyf31-unread-message` | シェル通知ヒント | — | 青（0.5 Hz 点滅） | 未読 SMS 通知が消えるまで継続 |
| `x-kyf31-missed-call` | シェル通知ヒント | — | 白（0.5 Hz 点滅） | 不在着信通知が消えるまで継続 |
| `battery-low` | シェル（`ui/shell/src/homescreen.c`） | `battery-low` | 赤（点灯） | — |
| `alarm-clock-elapsed` | 時計アラーム（`ui/clock/src/alarmd.c`、`org.bananui.Clock`） | なし | 白（点灯） | アラーム音は時計アプリ側で再生 |
| `screen-capture` | 画面録画（`ui/shell/src/screen_record.c`）、タッチパッド切替（`ui/shell/src/touchpad.c`） | — | — | 短い振動 |
| `timeout-completed` | — | `complete` | 緑（点灯） | テーマ定義済み（現時点で送信元なし） |

---

## D-Bus API の利用方針

### 通知イベント

インターフェースは `org.sigxcpu.Feedback`、オブジェクトパスは `/org/sigxcpu/Feedback` です。

- `TriggerFeedback(s app_id, s event, a{sv} hints, i timeout) → u id`
- `EndFeedback(u id)`

`timeout` には `-1`（1 回のみ実行）、`0`（繰り返し）、または正の秒数（期限到来後に繰り返しを停止）を指定します。LED フィードバックは自然終了しないため、LED を含むイベントは送信側が `EndFeedback` を呼ぶか D-Bus 接続を閉じるまで維持されます。

`app_id` には逆 DNS 形式（例: `org.bananui.Shell`、`org.bananui.Clock`）を使用します。重要通知ヒント（`important`）は許可リスト次第で全体プロファイルを上書きできるため、MIDlet 等には付与しません。

### ハプティック（振動パターン）

直接的な振動制御には `org.sigxcpu.Feedback.Haptic.Vibrate(s app_id, a(du) pattern) → b` を使用します。

- 振幅は `0.0`〜`1.0`（`0` は休止）、長さはミリ秒単位で最大 10 組・1 組あたり最大 10000 ミリ秒まで指定可能です（端末のバイブレータは実質 ON/OFF 制御）。
- 空配列を渡すと停止します。同じ接続・同じ `app_id` からの再呼び出しは前の振動を置き換え、接続切断時は自動停止します。
- Flash Lite の `StartVibrate` はこの Haptic API へ変換して送信します（`ui/flashlite/src/device.rs`）。
- 任意色の LED や点滅パターンを直接指定する標準 D-Bus API は `feedbackd 0.8.2` には存在しません。

---

## パッチの変更点（`0001-kyf31-feedback.patch`）

- **LED の制御と点滅**: `pattern` trigger を持たないカーネルでも点灯できるよう対応し、点滅にはドライバの `blink_set` を使う `timer` trigger を優先します（利用できない場合のみ `pattern` trigger にフォールバック）。
- **充電ランプ状態の保存と復元**: 通常時は充電用 trigger が LED を制御しているため、通知 LED を使用する前の `trigger`・`brightness`・`multi_intensity` を `/run/feedbackd/` に保存し、全通知終了時・正常終了時・次回起動時に復元します。
- **振動時の wake lock**: 振動パターンは GLib タイマーで進行するため、振動開始時に「パターン長 + 2 秒」の期限付き wake lock を取得し、完了時に解放します（一般ユーザー時は `bananui-sysd` 経由、1 回あたり上限 60 秒。取得できない場合は wake lock なしで振動を継続）。
- **udev 規則**: `devices/common/udev/90-feedbackd.rules`（配置先 `/etc/udev/rules.d/90-feedbackd.rules`）により、制御対象をバイブレータと `rgb:indicator` のみに限定し、ライト（`torch`）やキーバックライトには干渉しないようにしています。
- **初期プロファイル**: 既定のプロファイルを `full` に設定しています。
