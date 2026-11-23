# KYF31 フィードバック設計・実装状況

Debian feedbackd 0.8.2 にパッチを適用し、`build.sh` で armhf の Debian パッケージを作る。`install.sh` はパッケージとテーマ、udev 規則を導入する。libbananui の ABI は変更していない。

## 実装方針

LED は常時点灯を標準とし、着信・アラームは白、タイマーは緑、SMS は青、電池低下は赤とする。優先度はこの順である。`pattern` がないカーネルでも点灯し、周波数が指定され `pattern` が利用可能な場合のみ点滅する。LV5216 ドライバには、サスペンド中もチップが自律点滅する Linux LED pattern trigger のハードウェアオフロードを希望する。

LED の取得前の trigger、brightness、multi_intensity を `/run/feedbackd/` に保存し、最後の通知終了、正常終了または次回起動時に復元する。振動は `feedbackd-vibra` の有期限 wake lock をパターン長＋2秒保持し、終了時に解放する。Haptic の空パターンは設定にかかわらず停止成功、同一アプリ・同一接続の再指定は置換し、接続終了時に停止する。初期プロファイルは full である。

## 階層と接続

アプリ → libfeedback または D-Bus → セッション内 feedbackd 0.8.2 → evdev FF_RUMBLE / LED クラス → カーネル。デーモンもクライアントも phoc の `DBUS_SESSION_BUS_ADDRESS` を共有する。システムバスには置かない。libfeedback は同梱 0.8.2、feedbackd とサウンドテーマは別途インストールが必要。daemon は D-Bus 起動（`org.sigxcpu.Feedback.service`）で、最初のクライアント（shell の `lfb_init()`）が開始する。スタートスクリプトは変更しない。テーマは端末の compatible 名 `kyocera,kyf31.json` で置くと自動で選ばれ、`FEEDBACK_THEME` は不要。

通知は `org.sigxcpu.Feedback`、パス `/org/sigxcpu/Feedback` の `TriggerFeedback(s app_id, s event, a{sv} hints, i timeout) → u id`、`EndFeedback(u id)` を利用。timeout -1 は各フィードバックを一回、0 は繰り返し、正は秒。正の値は期限時に直ちに中断するのでなく再実行を止める（`src/fbd-event.c:53,76,402`）。着信・アラームは 0 で開始し応答、拒否、停止時に id を必ず終了する。接続切断時のイベント終了は `doc/feedbackd.rst:23`。LED は自然完了しないため、LED を含む通知に -1 を使ってもイベントが残る。SMS の音・振動は単発とし、別の未読 LED イベントを最後の SMS 通知削除時に終了する。電池通知は有限時間後に呼び出し側で EndFeedback を送る。不在着信の LED も通知削除時まで保持する。イベントとその接続寿命を維持する。

名前は `phone-incoming-call`, `message-new-sms`, `alarm-clock-elapsed`, `timeout-completed`, `battery-low`。本テーマは通常音（full）、振動（quiet）、LED（silent）の各層を重ねる。全体設定 `full`=音+振動+LED、`quiet`=振動+LED、`silent`=LED のみ（`src/fbd-feedback-theme.c:343`）。アラーム音は clock が再生するためテーマには含めない。着信音の実在は実機で確認。設定のマナーモード名は「通常」「バイブ」「サイレント」。警報が例外的に鳴る仕様には勝手にしない。アラーム例外は後からユーザー設定とする。

アプリ ID は安定した逆 DNS 形式（例 `org.bananui.Shell`, `org.bananui.Clock`, `org.bananui.Micromidp`）。daemon は非空を要求し、設定パスに使うとき英数字以外を `-` に置換し小文字化するため、異なる ID が衝突しうる（`src/fbd-feedback-manager.c:112,453`）。アプリ ID は認証ではなく、全て root のセッションではなりすまし可能。重要通知ヒントは許可リスト次第で全体設定を超えられる（同 `:238,751`）。設定側で許可リストを整理し、MIDlet には important を与えない。`Profile` の永続化は GSettings/dconf のセッション共有・再起動後動作を実機で確認する。

## 生振動と MIDlet

Haptic `org.sigxcpu.Feedback.Haptic.Vibrate(s app_id, a(du) pattern) → b`。振幅は 0〜1、長さは ms、最大10組、各最大10000 ms、超過は切り詰め（`data/org.sigxcpu.Feedback.Haptic.xml:13`, `src/fbd-haptic-manager.c:19,53`）。0 振幅が休止。device は強弱をほぼ持たない。空配列は profile とデバイスにかかわらず停止に成功する。false は無デバイス、silent、競合などを含み、単なるハード有無ではない。イベント振動は生振動を中断し得る。生振動は接続とアプリ ID を所有者とし、同一所有者の再指定で置換し、切断時に停止する。

MIDP [`Display.vibrate(int)`](https://nikita36078.github.io/J2ME_Docs/docs/midp-2.0/javax/microedition/lcdui/Display.html) は前面時のみ非同期、0 で停止、再指定は置換、負数は例外。デバイス非対応なら false。Haptic に対応付けるが、false に含まれるポリシー拒否とハード有無の区別は別途設計が必要。生 evdev フォールバックはユーザーポリシーと排他を迂回するので、自動選択しない。もし別途診断用に用意するなら明示 opt-in とし、実用モードにしない。

`Display.flashBacklight(int)` はディスプレイのバックライトを点滅させる API であり、通知 LED やキーバックライトとは異なる。制御できなければ false。画面の電源管理を無断で上書きしない。

DoJa の [`com.nttdocomo.ui.PhoneSystem`](https://www.docomo.ne.jp/english/binary/pdf/service/developer/make/content/iappli/technical_data/doja/jguidefordoja5_x_en_080527.pdf) は `isAvailable(DEV_VIBRATOR)` と `setAttribute(DEV_VIBRATOR, ATTR_VIBRATOR_ON/OFF)` で連続 ON/OFF、時間やパターンは API 利用側で管理する。バッテリー保護のため有限上限とライフサイクル停止を適用する。標準 DoJa の通知 LED API はこの資料では確認できていない。

KDDI ezplus 2.5 の [`com.kddi.system.DeviceController`](https://nikita36078.github.io/J2ME_Docs/docs/ezplus_2.5/com/kddi/system/DeviceController.html) は `getInstance(String)`、`setAttribute(int,int)`、`getAttribute(int)` でメーカー拡張デバイスを扱い、非対応なら `DeviceNotSupportedException`。この公開資料から振動・LED 固有のデバイス名や値を確認できず、推測して実装しない。拡張定義の一次資料が必要。将来の任意色 LED / on-off パターン用の標準 D-Bus API は 0.8.2 にはない。色と時間列、終了、接続寿命、優先度を持つサービス拡張が必要。

## LED と充電の共有

通常時は既存の充電 trigger が LED を所有する。通知中は最も優先度の高い要求を描画し、最後の要求が終了すると取得前の状態を復元する。状態ファイルが残った場合は次回デバイス発見時に復元する。提供する同名の `/etc/udev/rules.d/90-feedbackd.rules` は配布版規則を上書きし、振動と `rgb:indicator` の発見属性だけを指定する。torch とキーバックライトには触れない。

点滅を選ぶ場合だけ kernel の `CONFIG_LEDS_TRIGGER_PATTERN` とドライバの自律動作が必要。現在のテーマは点灯なので不要。

## サスペンド

上流の振動処理は GLib タイマーでパターンを進める（`src/fbd-feedback-vibra-pattern.c:183`）。daemon 内で振動開始前に `/sys/power/wake_lock` を期限付きで取得し、完了・キャンセル時に `wake_unlock` を行う。ファイルがない場合はロックなしで続行するため、サスペンド中に振動が遅れる可能性がある。長時間着信では電池を消費する。着信の shell 既存ロックだけには依存しない。

LED の timer/pattern は CPU が動くソフトウェア点滅なら s2idle 中は進まない。I2C LED という事実だけでは自律点滅とは判断できない。[LED クラスの説明](https://docs.kernel.org/leds/leds-class.html)のハードウェア点滅にはドライバの対応が必要。[LV5216CS データシート](https://www.onsemi.com/pub/Collateral/ENA1968JP-D.PDF) はチップの動作を示すが、この端末ドライバが対応するか、電源保持するかは未確認。ドライバのハード blink 対応と suspend 中の供給を実機で検証し、可能ならその経路を実装。不能なら点灯状態を保持できるか確認し、無期限にウェイクロックを持って点滅することはしない。画面消灯後に点滅を継続する要件は現状未達。

## 他リポジトリの変更順位

1. P0: LED 復元と振動ウェイクロックを実機検証。LV5216 ドライバの自律点滅対応も確認。
2. P1: shell の着信・終話と SMS・低電池からイベントを発行し ID を終了。既存音声や call wake lock との重複を避ける。起動環境で daemon を同一セッションに置く。
3. P1: settings-app にマナーモードと永続設定、例外の明示的な選択を追加。シェルと共通の設定ソースを使う。
4. P1: clock のアラームとタイマーを発行し停止時に終了。音声再生を二重化しない。
5. P2: micromidp の前面制約、Haptic・停止・エラー処理と将来ベンダ API。任意 LED D-Bus を追加後に接続。

参照する feedbackd ソースは Debian trixie の [0.8.2 orig tarball](https://deb.debian.org/debian/pool/main/f/feedbackd/feedbackd_0.8.2.orig.tar.xz)。文中の `src/` 等と行番号はこの未改変ソースに対するもの。libbananui の ABI 変更はない。
