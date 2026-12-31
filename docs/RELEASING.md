# リリースの作り方

版の番号は、リポジトリ直下の [`VERSION`](../VERSION) の 1 か所で決めます。エミュレータの deb、`kyf31-config`、initramfs（`/etc/garaho2k-version` と起動時のログ）は、ここから取ります。`debian/changelog`（`ui/libbananui`、`ui/shell`、`ui/apps`）と [`CHANGELOG.md`](../CHANGELOG.md) は手で合わせます。部品ごとの Meson の版は別の番号で、変えなくてかまいません。

## 1. 準備

1. `versions.lock` の `linux-msm8909`、`lk2nd`、`micromidp`、`micro-smaf-synth` が、公開されているブランチのコミットを指しているか確かめる。GPL の部品を配るので、**受け取った人が同じソースを取れる必要がある**。
2. `VERSION`、3 つの `debian/changelog`、`README.md` の版と、`CHANGELOG.md`（日付、できること、確かめていないこと、既知の不具合）を直す。
3. [`LICENSES.md`](../LICENSES.md) に、新しく足した部品が載っているか確かめる。
4. 個人情報、鍵、第三者のコンテンツ、端末から取り出したデータが、ファイルと履歴に無いか確かめる。

## 2. 作って確かめる

```sh
make check
for t in boot/tests/test-*.sh; do sh "$t" || echo "NG: $t"; done
git tag -a "v$(cat VERSION)" -m "garaho2k $(cat VERSION)"   # 手元だけ。公開は 4 で
make emulator-deb                                           # out/debs/garaho2k-emulator_<版>~ubuntu24.04_amd64.deb
```

- 番号どおりの deb は、**タグの付いたコミットで、未コミットの変更が無いとき**だけできます。それ以外は `<版>~git<日時>.<コミット>` になり、正式な版より古い扱いです。
- `make emulator-deb` は、PC に余計なものを足さないかも調べます（[`PACKAGING.md`](PACKAGING.md)）。できた deb を、きれいな Ubuntu 24.04 で、インストール、動作、削除まで確かめます。

**0.1.0 では、端末用のビルド済み一式は配りません。** 使う人が、タグのソースから [`BUILD-AND-DEPLOY.md`](BUILD-AND-DEPLOY.md) のとおりに作って入れます。リリースの前に、その手順で作れて動くことを確かめます。機種ごとに別のワークスペースで作ります（KYF39 で約 3 時間半）。

```sh
DEVICE=kyf31 scripts/build-all.sh
DEVICE=kyf39 G2K_WORKSPACE=/別の場所 scripts/build-all.sh
```

1. `boot/out/boot-mainline[-kyf39].img` で、まず RAM から起動して確かめる（[`BUILD-AND-DEPLOY.md`](BUILD-AND-DEPLOY.md) 3-2）。
2. **メイン画面は、人が目で見て確かめる。** スクリーンショットやドライバの状態は、液晶が真っ黒でも正常に見える。
3. 起動、開け閉め、自動消灯からの復帰、スリープ、充電、音、Wi-Fi、カメラ、メニューからの再起動と電源オフを試す。
4. 結果を `CHANGELOG.md` の表に書く。試していないものは「未確認」と書く。
5. 作ったファイルは配らない（rootfs はコンパイラ入りのビルド用のツリーで、Debian パッケージのソースの案内も用意していない）。

## 3. 端末への入れ方と戻し方

| 文書 | 中身 |
|---|---|
| [`PHONE-INSTALL.md`](PHONE-INSTALL.md) | 初めて入れるまで。ブートローダーの準備だけ、機種の文書に移る |
| [`devices/msm8909/LK2ND.md`](../devices/msm8909/LK2ND.md) | KYF31 と KYF39: 元の中身の保存、lk2nd の書き込み、元の Android への復元 |
| [`PHONE-RESTORE.md`](PHONE-RESTORE.md) | 前の版に戻す、garaho2k を消す |
| [`BUILD-AND-DEPLOY.md`](BUILD-AND-DEPLOY.md) の 3 | 個々の道具と、入れた後の更新 |

リリースの前に、上の 3 つの文書の最後にある「確認の状況」を、試した結果に合わせて直します。

## 4. 公開

1. `git push origin main "v$(cat VERSION)"`
2. GitHub の Releases に、`docs/releases/<版>.md` を本文にして作る。付けるもの:
   - エミュレータの deb。GitHub は名前の `~` を別の文字に変えるので、`garaho2k-emulator_<版>_ubuntu24.04_amd64.deb` という名前の写しを付ける
   - `SHA256SUMS`（`sha256sum FILE... > SHA256SUMS`）
3. 本文の最初に、緊急通報を確かめていないことを書く。端末用のビルド済みファイルは付けず、ソースから作る手順（`docs/BUILD-AND-DEPLOY.md`）を案内する。
4. GPL、LGPL の部品のソースの場所として、このタグと `versions.lock` を案内する。

## 5. そのあと

`VERSION` を次の番号に上げ、`CHANGELOG.md` に「未公開」の節を足します。
