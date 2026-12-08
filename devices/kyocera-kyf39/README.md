# Kyocera GRATINA (KYF39)

MSM8909 世代の後継ガラホ（2019 年モデル）向けターゲット定義ディレクトリです。

## KYF31 との主なハードウェア差分

| 項目 | KYF31 (GRATINA 4G) | KYF39 (GRATINA) |
|---|---|---|
| SoC | Qualcomm MSM8909 | Qualcomm MSM8909 |
| メイン画面 | FWVGA (480×854) | qHD (540×960, R69338 パネル) |
| USB コネクタ | microUSB | USB Type-C |
| ワンセグ | FC8180 搭載 | 非搭載 |
| ブートローダ署名 | AVB1 (`avb1_sign.py`) | `lk2nd` `kyf39` ブランチ参照 |

## ブートローダ・DTB 参照先（`versions.lock`）

- **Linux カーネル / DTS**: `LINUX_KYF39_BRANCH` = `kyf39` (`06354a6515f472d034d2c564c5298b9ef2475033`)
- **lk2nd**: `LK2ND_KYF39_BRANCH` = `kyf39` (`37f279ff81633109673f9f408186c87add5c307f`)

KYF39 固有の `bananui` スケール設定（qHD 540×960 向け出力スケール）や feedbackd テーマを追加する場合は、
`devices/kyocera-kyf31/` と同じ構成で本ディレクトリ配下に配置します。
