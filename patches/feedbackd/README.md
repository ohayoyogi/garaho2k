# feedbackd パッチ

KYF31 / KYF39 で `feedbackd`（振動・通知 LED・通知音）を動作させるためのパッチと設定ファイル一式です。設計と詳細仕様は [DESIGN.md](DESIGN.md) を参照してください。

## ファイル構成

- `build.sh`: Debian `trixie` の `feedbackd 0.8.2-1` に `debian-patches/` を適用し、`armhf` パッケージを `out/` にビルドします。
- `install.sh`: パッケージ、テーマ（`devices/common/feedbackd/theme.json`）、udev 規則、ALSA・D-Bus 設定をインストールします。
- `sound/asound.conf`: すべての音声出力を ALSA `dmix` でミキシングし、メディアと着信音・通知の音量を分離します（カーネルの `q6asm-dai` free-running 再生対応が前提）。
- `sound/org.sigxcpu.Feedback.service`: `feedbackd` を着信音・通知用音量プロファイルで D-Bus 起動するためのサービス定義です。

## ライセンス

`debian-patches/` は `feedbackd` に対するパッチのため、upstream と同じ GPL-3.0-or-later です。
