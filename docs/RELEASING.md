# リリースの作り方

版の番号は、一番上の [`VERSION`](../VERSION) の 1 か所で決めます。エミュレータの deb、`kyf31-config`、initramfs（`/etc/garaho2k-version` と起動時のログ）は、ここから取ります。`debian/changelog`（`ui/libbananui`、`ui/shell`、`ui/apps`）と [`CHANGELOG.md`](../CHANGELOG.md) は手で合わせます。部品ごとの Meson の版は別の番号で、変えなくてかまいません。

## 1. 準備

1. `versions.lock` の `linux`、`lk2nd`、`micromidp`、`micro-smaf-synth` が、公開されているブランチのコミットを指しているか確かめる。GPL の部品を配るので、**受け取った人が同じソースを取れることが必要**です。
2. `VERSION`、3 つの `debian/changelog`、`CHANGELOG.md`（日付、できること、確かめていないこと、既知の不具合）、`README.md` の版を直す。
3. [`LICENSES.md`](../LICENSES.md) に、新しく足した部品があるか確かめる。
4. 個人の情報、鍵、第三者のコンテンツ、端末から取り出したデータが、ファイルと履歴に無いか確かめる。

## 2. 作って確かめる

```sh
make check
for t in boot/tests/test-*.sh; do sh "$t" || echo "NG: $t"; done
git tag -a "v$(cat VERSION)" -m "Garaho2k $(cat VERSION)"   # 手元だけ。公開は 4 で
make emulator-deb                                           # out/debs/garaho2k-emulator_<版>~ubuntu24.04_amd64.deb
```

- 番号どおりの deb は、**タグの付いたコミットで、変更が無いとき**だけできます。それ以外は `<版>~git<日時>.<コミット>` になり、正式な版より古い扱いです。
- `make emulator-deb` は、PC に余計なものを足さないかも調べます（[`PACKAGING.md`](PACKAGING.md)）。できた deb を、きれいな Ubuntu 24.04 で入れ、動かし、消すところまで確かめます。

端末の一式は、機種ごとに別のワークスペースで作ります（数時間）。

```sh
DEVICE=kyf31 scripts/build-all.sh
DEVICE=kyf39 G2K_WORKSPACE=/別の場所 scripts/build-all.sh
```

1. `boot/out/extlinux-<機種>.tar.gz` を、まず RAM から起動して確かめる（[`BUILD-AND-DEPLOY.md`](BUILD-AND-DEPLOY.md) 3-2）。
2. **メイン画面は、人が目で見て確かめる。** スクリーンショットやドライバの状態は、液晶が真っ黒でも正常に見えます。
3. 起動、開け閉め、自動消灯からの復帰、スリープ、充電、音、Wi-Fi、カメラ、メニューからの再起動と電源オフを試す。
4. 結果を `CHANGELOG.md` の表に書く。試していないものは「未確認」と書く。

## 3. 端末への入れ方と戻し方

次の 2 つの文書に書きます（準備中）。ここと `BUILD-AND-DEPLOY.md` には重ねて書きません。

| 文書 | 中身 |
|---|---|
| `docs/PHONE-INSTALL.md` | 端末を買った状態から、保全のダンプ、lk2nd の書き込み、rootfs と `/cache` の配置まで。使うスクリプトは `tools/scripts/` に置く |
| `docs/PHONE-RESTORE.md` | 前の版に戻す、元の Android に戻す |

## 4. 公開

1. `git push origin main "v$(cat VERSION)"`
2. GitHub の Releases に、`CHANGELOG.md` のその版の部分を本文にして作る。付けるもの:
   - エミュレータの deb
   - 端末の一式（出すと決めたとき）
   - `SHA256SUMS`（`sha256sum FILE... > SHA256SUMS`）
3. 本文の最初に、緊急通報を確かめていないことを書く。
4. GPL、LGPL の部品のソースの場所として、このタグと `versions.lock` を案内する。

## 5. そのあと

`VERSION` を次の番号に上げ、`CHANGELOG.md` に「未公開」の節を足します。
