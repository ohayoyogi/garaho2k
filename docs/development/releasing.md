# リリース手順

garaho2k のリリース作業（バージョン更新、ビルド・検証、GitHub Release の公開）の手順です。

バージョン番号はリポジトリ直下の [`VERSION`](../../VERSION) で一元管理しています。エミュレータの `.deb`、`kyf31-config`、initramfs（`/etc/garaho2k-version` および起動ログ）はここから自動取得します。`debian/changelog`（`ui/libbananui`、`ui/shell`、`ui/apps`）と [`CHANGELOG.md`](../../CHANGELOG.md) は手動で揃えてください（各サブコンポーネントの Meson バージョンは独立しており、更新不要です）。

---

## 1. リリース前準備

1. [`versions.lock`](../../versions.lock) の `linux-msm8909`、`lk2nd`、`micromidp`、`micro-smaf-synth` が、公開済みブランチのコミットを指していることを確認します（GPL コンポーネントの対応ソースを誰でも取得できる状態にするため）。
2. `VERSION`、3 つの `debian/changelog`、`README.md` のバージョン表記、および [`CHANGELOG.md`](../../CHANGELOG.md)（リリース日、主な変更点、既知の制限事項・注意事項）を更新します。
3. 新規追加したコンポーネントやパッチが [`LICENSES.md`](../../LICENSES.md) に漏れなく記載されていることを確認します。
4. 個人情報、秘密鍵、端末固有データ（IMEI、シリアル、較正データ等）、第三者の著作物がツリーおよびコミット履歴に含まれていないことを確認します。
5. 導入・復元ガイド（`docs/guides/`）の記載と、`scripts/first-install.py` 等の実スクリプトの挙動に食い違いがないことを確認します。

---

## 2. ビルドと検証

### 構文チェック・単体テスト・エミュレータパッケージ

```sh
make check
for t in boot/tests/test-*.sh; do sh "$t" || echo "NG: $t"; done
python3 boot/tests/test-first-install.py
git tag -a "v$(cat VERSION)" -m "garaho2k $(cat VERSION)"   # 手元タグ作成（push は手順 3 で実施）
make emulator-deb                                           # out/debs/garaho2k-emulator_<版>~ubuntu24.04_amd64.deb
```

- 正式なバージョン番号の `.deb` が生成されるのは、**タグが付与されたコミットかつ未コミットの変更がない場合のみ**です。それ以外は `<版>~git<日時>.<コミット>` となります。
- `make emulator-deb` は末尾でフットプリント検査を実行します（[デスクトップ向けパッケージング方針](packaging.md)）。生成した `.deb` はクリーンな Ubuntu 24.04 環境でインストール・起動・アンインストールを確認します。

### 実機向け一括ビルドと動作確認

携帯電話向けのビルド済みイメージを配布しないリリースでは、タグのソースコードから [ビルド・デプロイ・検証ガイド](build-and-deploy.md) の手順どおりに各機種をビルド・起動できることを事前に確認します（機種ごとに別ワークスペースを使用します）。

```sh
DEVICE=kyf31 scripts/build-all.sh
DEVICE=kyf39 G2K_WORKSPACE=/path/to/workspace-kyf39 scripts/build-all.sh
```

1. `boot/out/boot-mainline[-kyf39].img` で RAM 起動を検証します（[ビルド・デプロイ・検証ガイド 4-1](build-and-deploy.md#4-1-ram-起動検証fastboot-boot)）。
2. **メインディスプレイの表示は必ず目視で確認します**（液晶が消灯していてもフレームバッファやドライバ状態は正常に見える場合があるため）。
3. 起動、折りたたみ開閉、自動消灯からの復帰、スリープ、充電、音声、Wi-Fi、カメラ、メニューからの再起動・電源オフを確認します。
4. 動作確認できた機能・変更点と、利用者が把握すべき既知の制限事項・注意事項を [`CHANGELOG.md`](../../CHANGELOG.md) に記載します。確認できていない機能は、動作するとも「未確認」とも書かず、記載しません。現在も起きるかを確かめられない不具合も記載しません。
5. ビルド用ツリー由来の実機向け rootfs アーカイブは、そのまま配布しないでください（コンパイラ類を含み、Debian バイナリ再配布時の対応ソース案内も備えていないため）。

---

## 3. 公開

1. タグとブランチを公開します。

   ```sh
   git push origin main "v$(cat VERSION)"
   ```

2. `docs/releases/<版>.md` を本文として GitHub Release を作成し、以下のファイルを添付します。
   - エミュレータの `.deb`（GitHub Release はファイル名の `~` を置換するため、`garaho2k-emulator_<版>_ubuntu24.04_amd64.deb` にリネームしたコピーを添付）
   - `SHA256SUMS`（`sha256sum FILE... > SHA256SUMS`）
3. リリースノート冒頭に緊急通報に関する注意書きを記載し、携帯電話向けのビルド済みイメージを配布しない場合はソースビルド手順（`docs/development/build-and-deploy.md`）へ誘導します。
4. GPL / LGPL コンポーネントの対応ソース入手先として、リリースタグと `versions.lock` を案内します。

---

## 4. リリース後の作業

`VERSION` を次の開発バージョン番号へ更新し、`CHANGELOG.md` の先頭に次版用のセクションを追加します。
