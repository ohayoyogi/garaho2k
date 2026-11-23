# KYF31 フィードバック設計・実装状況

**未完成。** このリポジトリは設計、テーマの試作と振動デバイス発見規則のみ。LED の調停・充電トリガー復元、振動中のウェイクロック、起動統合は未実装。`install.sh` はステージング専用であり、実機への導入手順ではない。テーマ中の LED の優先度は現在の feedbackd では効かない。実用化には下記 P0 が必要。

## 今回の確定方針

配布物は Debian trixie の feedbackd 0.8.2 に quilt パッチを適用して作る。LED は通常は点灯し、着信・アラームは白、タイマーは緑、SMS は青、電池低下は赤とする。優先度はこの順である。`pattern` がない現状のカーネルでも点灯を使い、将来点滅を選ぶ場合だけ利用可能な `pattern` を使う。LV5216 ドライバには、サスペンド中もチップが自律点滅する Linux LED pattern trigger のハードウェアオフロードを希望する。

LED の取得前の trigger、brightness、multi_intensity を `/run/feedbackd/` に保存し、最後の通知終了または次回起動時に復元する。振動は `feedbackd-vibra` の有期限 wake lock をパターン長＋2秒だけ保持し、終了時に解放する。Haptic の空パターンは設定にかかわらず停止成功、同一アプリの再指定は置換、接続終了時に停止する。初期プロファイルは full とする。これらは決定事項であり、**まだ実装されていない**。

## 階層と接続

アプリ → libfeedback または D-Bus → セッション内 feedbackd 0.8.2 → evdev FF_RUMBLE / LED クラス → カーネル。デーモンもクライアントも phoc の `DBUS_SESSION_BUS_ADDRESS` を共有する。システムバスには置かない。libfeedback は同梱 0.8.2、feedbackd とサウンドテーマは別途インストールが必要。セッション起動時に daemon を開始し、再起動時の復旧を設計する。スタートスクリプトは本ツリー外なので変更を消さない。

通知は `org.sigxcpu.Feedback`、パス `/org/sigxcpu/Feedback` の `TriggerFeedback(s app_id, s event, a{sv} hints, i timeout) → u id`、`EndFeedback(u id)` を利用。timeout -1 は各フィードバックを一回、0 は繰り返し、正は秒。正の値は期限時に直ちに中断するのでなく再実行を止める（`src/fbd-event.c:53,76,402`）。着信・アラームは 0 で開始し応答、拒否、停止時に id を必ず終了する。接続切断時のイベント終了は `doc/feedbackd.rst:23`。LED は自然完了しないため、LED を含む通知に -1 を使ってもイベントが残る。SMS や電池通知は呼び出し側で有限時間後に EndFeedback を送る。イベントとその接続寿命を維持する。

名前は `phone-incoming-call`, `message-new-sms`, `alarm-clock-elapsed`, `timeout-completed`, `battery-low`。本テーマは通常音（full）、振動（quiet）、LED（silent）の各層を重ねる。全体設定 `full`=音+振動+LED、`quiet`=振動+LED、`silent`=LED のみ（`src/fbd-feedback-theme.c:343`）。現状の udev 規則は LED を登録しないため実際には LED は出ない。音の実在と既存の着信音との二重再生は実機で確認。設定のマナーモード名は「通常」「バイブ」「サイレント」。警報が例外的に鳴る仕様には勝手にしない。アラーム例外は後からユーザー設定とする。

アプリ ID は安定した逆 DNS 形式（例 `org.bananui.Shell`, `org.bananui.Clock`, `org.bananui.Micromidp`）。daemon は非空を要求し、設定パスに使うとき英数字以外を `-` に置換し小文字化するため、異なる ID が衝突しうる（`src/fbd-feedback-manager.c:112,453`）。アプリ ID は認証ではなく、全て root のセッションではなりすまし可能。重要通知ヒントは許可リスト次第で全体設定を超えられる（同 `:238,751`）。設定側で許可リストを整理し、MIDlet には important を与えない。`Profile` の永続化は GSettings/dconf のセッション共有・再起動後動作を実機で確認する。

## 生振動と MIDlet

Haptic `org.sigxcpu.Feedback.Haptic.Vibrate(s app_id, a(du) pattern) → b`。振幅は 0〜1、長さは ms、最大10組、各最大10000 ms、超過は切り詰め（`data/org.sigxcpu.Feedback.Haptic.xml:13`, `src/fbd-haptic-manager.c:19,53`）。0 振幅が休止。device は強弱をほぼ持たない。空配列は停止だが、コードは profile とデバイスを先に調べるので silent に変更後は停止も false になりうる（同 `:103-135`）。false は無デバイス、silent、競合などを含み、単なるハード有無ではない。イベント振動は生振動を中断し得る。生振動は接続所有者を記録せず、他のクライアントから上書き・停止可能で、切断に連動して停止する保証もない。各項目は時間制限付きだが長時間指定時の終了や SIGTERM 後の扱いを追加修正する。アプリごとの所有権は設計上必要であり未実装。

MIDP [`Display.vibrate(int)`](https://nikita36078.github.io/J2ME_Docs/docs/midp-2.0/javax/microedition/lcdui/Display.html) は前面時のみ非同期、0 で停止、再指定は置換、負数は例外。デバイス非対応なら false。Haptic に対応付けるが、false に含まれるポリシー拒否とハード有無の区別は別途設計が必要。生 evdev フォールバックはユーザーポリシーと排他を迂回するので、自動選択しない。もし別途診断用に用意するなら明示 opt-in とし、実用モードにしない。

`Display.flashBacklight(int)` はディスプレイのバックライトを点滅させる API であり、通知 LED やキーバックライトとは異なる。制御できなければ false。画面の電源管理を無断で上書きしない。

DoJa の [`com.nttdocomo.ui.PhoneSystem`](https://www.docomo.ne.jp/english/binary/pdf/service/developer/make/content/iappli/technical_data/doja/jguidefordoja5_x_en_080527.pdf) は `isAvailable(DEV_VIBRATOR)` と `setAttribute(DEV_VIBRATOR, ATTR_VIBRATOR_ON/OFF)` で連続 ON/OFF、時間やパターンは API 利用側で管理する。バッテリー保護のため有限上限とライフサイクル停止を適用する。標準 DoJa の通知 LED API はこの資料では確認できていない。

KDDI ezplus 2.5 の [`com.kddi.system.DeviceController`](https://nikita36078.github.io/J2ME_Docs/docs/ezplus_2.5/com/kddi/system/DeviceController.html) は `getInstance(String)`、`setAttribute(int,int)`、`getAttribute(int)` でメーカー拡張デバイスを扱い、非対応なら `DeviceNotSupportedException`。この公開資料から振動・LED 固有のデバイス名や値を確認できず、推測して実装しない。拡張定義の一次資料が必要。将来の任意色 LED / on-off パターン用の標準 D-Bus API は 0.8.2 にはない。色と時間列、終了、接続寿命、優先度を持つサービス拡張が必要。

## LED と充電の共有: 実装予定

充電表示 `smb1357-charging-orange-full-green` を通常時の所有者とする。通知だけ一時的に取得し、全通知が終了したら取得直前の trigger を復帰する。優先度は着信 > アラーム > タイマー > SMS > 電池低下 > 充電。複数通知の開始・終了・切断・同一イベント重複・設定変更を、個別インスタンスと所有者ごとに管理し、現在の最高優先度を再描画。別管理者が途中で trigger を変更した場合は盲目的に上書きしない。クラッシュ復旧・開始失敗・daemon 再起動時の復帰経路も必要。起動時の単純な復元処理だけでは同時通知を扱えない。

配布版 udev の `data/90-feedbackd.rules:22-26` は indicator と torch を起動時から pattern に切り替える。提供する同名の `/etc/udev/rules.d/90-feedbackd.rules` は配布版全体を置き換え、現段階では振動だけ登録し LED と torch を触らない。パッケージインストール前に有効化し、再起動後の既存 trigger も確認する必要がある。LED 統合実装ができるまではこれを外さない。汎用 feedbackd の `src/fbd-dev-led.c:56,126` と `src/fbd-dev-leds.c:217,239` は pattern 書き込み・brightness 0 のみで元 trigger を復帰しない。`src/fbd-feedback-led.c:238` は priority を FIXME として無視する。したがって config だけでは要件を満たせない。

pattern を採用する場合は `CONFIG_LEDS_TRIGGER_PATTERN` が必要。現在の kernel では汎用 pattern 点滅が動かない。timer を使う修正案なら kernel 設定追加は不要だが、feedbackd の書き込み方式の変更が必要。いずれも充電トリガー復元・競合処理の実装が必要。

## サスペンド

上流の振動処理は GLib タイマーでパターンを進める（`src/fbd-feedback-vibra-pattern.c:183`）。この試作には wake_lock がなく、画面消灯後の s2idle で途中停止・遅延する。P0 として daemon 内で振動開始前に `/sys/power/wake_lock` を取得し、完了・キャンセル・失敗時に `wake_unlock` を行う。異常終了でも永久に保持しない timeout と所有者管理が必要。取得できない場合の扱いと長時間着信時の電池消費を明示する。着信の shell 既存ロックだけには依存しない。

LED の timer/pattern は CPU が動くソフトウェア点滅なら s2idle 中は進まない。I2C LED という事実だけでは自律点滅とは判断できない。[LED クラスの説明](https://docs.kernel.org/leds/leds-class.html)のハードウェア点滅にはドライバの対応が必要。[LV5216CS データシート](https://www.onsemi.com/pub/Collateral/ENA1968JP-D.PDF) はチップの動作を示すが、この端末ドライバが対応するか、電源保持するかは未確認。ドライバのハード blink 対応と suspend 中の供給を実機で検証し、可能ならその経路を実装。不能なら点灯状態を保持できるか確認し、無期限にウェイクロックを持って点滅することはしない。画面消灯後に点滅を継続する要件は現状未達。

## 他リポジトリの変更順位

1. P0: feedbackd 側の LED 所有権・復元・優先度、振動ウェイクロック、Haptic の所有権と停止、クラッシュ復旧を実装し実機検証。LV5216 ドライバの自律点滅対応も確認。
2. P1: shell の着信・終話と SMS・低電池からイベントを発行し ID を終了。既存音声や call wake lock との重複を避ける。起動環境で daemon を同一セッションに置く。
3. P1: settings-app にマナーモードと永続設定、例外の明示的な選択を追加。シェルと共通の設定ソースを使う。
4. P1: clock のアラームとタイマーを発行し停止時に終了。音声再生を二重化しない。
5. P2: micromidp の前面制約、Haptic・停止・エラー処理と将来ベンダ API。任意 LED D-Bus を追加後に接続。

参照する feedbackd ソースは Debian trixie の [0.8.2 orig tarball](https://deb.debian.org/debian/pool/main/f/feedbackd/feedbackd_0.8.2.orig.tar.xz)。文中の `src/` 等と行番号はこの未改変ソースに対するもの。libbananui の ABI 変更はない。
