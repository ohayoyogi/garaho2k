# feedback

feedbackd（振動、通知 LED、通知音）を KYF31 で動かすための一式です。

- `build.sh`: Debian の feedbackd 0.8.2 に `debian-patches/` のパッチを当てて armhf のパッケージを作る（出力は `out/`）。
- `install.sh`: パッケージ、テーマ（`devices/common/feedbackd/theme.json` → `kyocera,kyf31.json`）、udev 規則、音の設定を入れる。
- `sound/asound.conf`: すべての再生を dmix で混ぜ、用途（メディア、着信音・通知）ごとに音量を分ける。カーネルの q6asm-dai の修正（free-running な再生）が前提。
- `sound/org.sigxcpu.Feedback.service`: feedbackd を着信音・通知の音量で起動する。

設計と実装状況は [DESIGN.md](DESIGN.md) にあります。

`debian-patches/` は feedbackd への変更なので、feedbackd と同じ GPL-3.0-or-later です。
