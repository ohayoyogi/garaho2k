# Kyocera GRATINA (KYF39)

MSM8909 世代の後継ガラホ向けターゲット定義ディレクトリです。

## KYF31 との主なハードウェア差分

| 項目 | KYF31 (GRATINA 4G) | KYF39 (GRATINA) |
|---|---|---|
| SoC / PMIC | Qualcomm MSM8909 / PM8916 | Qualcomm MSM8909 / PM8916 |
| メイン画面 | FWVGA (480×854, `jdi`) | FWVGA (480×854, `jdi` / `djn1` / `djn2`) |
| サブ画面 | 0.9 インチ モノクロ有機 EL (`LD7032`) | 0.9 インチ モノクロ有機 EL (`LD7032`) |
| 充電 IC / USB | SMB1357 / microUSB | SMB358 / USB Type-C |
| キーパッド | 6×8 マトリクス（F1〜F4 + ワンタッチ F5〜F7） | 6×8 マトリクス（F1〜F4、F5〜F7 キーなし） |
| 周辺機能 | ワンセグ (FC8180)・赤外線搭載 | NFC・地磁気センサ搭載、ワンセグ・赤外線なし |
| GPT (p1〜p18) | `boot`=p10, `cache`=p17, `userdata`=p18 | 同一 LBA (`boot`=p10, `cache`=p17, `userdata`=p18) |
| ブートローダ署名 | AVB1 (`avb1_sign.py`) | AVB1 (`avb1_sign.py` 同一鍵) |

## KYF31 と共通のコード

機種名ではなく、機能や種類で見分けている部分です。KYF39 のために分岐を足す必要はありません。

- 電池と充電器：`power_supply` の `type`（Battery / USB / Mains）で探します。KYF31 の `smb1357` と KYF39 の `smb347-usb` のどちらでも動きます（サブ画面の時計、設定アプリ、`kyf31-sleep-cycle`）。
- 充電 LED：`rgb:indicator` のトリガーのうち、`*-charging-orange-full-green` の名前のものを選びます（USB の充電器を優先）。
- WCNSS の較正データ：`/system/etc/firmware/wlan/prima` に無ければ `/system/etc/wifi` から取ります（KYF39 では前者が絶対パスのリンクのため）。
- ホスト名：DT の `kyocera,<機種>` から付けます。
- キー：`ui/libbananui/data/devices/kyocera,kyf39.ini`（DT の compatible で選ばれます）。
- ビルド：`make kernel|cache-payload|lk2nd|device-config DEVICE=kyf39` と `boot/mk-boot.sh kyf39`。設定パッケージは、`config-pkg/` に置いたファイルだけを KYF31 のものと差し替えます。

## ブートローダ・DTB 参照先（`versions.lock`）

- **Linux カーネル / DTS**: `LINUX_KYF39_BRANCH` = `kyf39` (`06354a6515f472d034d2c564c5298b9ef2475033`, `qcom-msm8909-kyocera-kyf39.dts`)
  - **実機検証済み DT 注意点**: `&pm8916_l17` の電圧は PM8916 PLDO の 12.5 mV 刻み（純正 `qcom,init-voltage = <0x2e593c>`）に合わせ、`regulator-min/max-microvolt = <3037500>;` を指定すること（`<3040000>` では `qcom_rpm_smd_regulator` が `-EINVAL` で失敗する）。
- **lk2nd**: `LK2ND_KYF39_BRANCH` = `kyf39` (`37f279ff81633109673f9f408186c87add5c307f`, `msm8909-kyocera-kyf39.dts`)
