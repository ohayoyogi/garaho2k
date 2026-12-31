# KYF31 の Debian rootfs（/data/local/trixie）の中身（2026-12-07 時点）

実機の rootfs から取り出した一覧。rootfs を作り直すときの材料と、作り直したものの照合に使う。

| ファイル | 中身 |
|---|---|
| `packages-20261207.tsv` | 入っている全パッケージ（728 個）。`dpkg-query -W` の出力（状態、パッケージ名:アーキテクチャ、版） |
| `manual-20261207.txt` | 明示的に入れたパッケージ（251 個）。`apt-mark showmanual` の出力。依存で入ったものは含まない |
| `dpkg-verify-20261207.txt` | `dpkg --verify` の結果。パッケージのファイルを後から書き換えた箇所がわかる。「missing」の行はディレクトリごとの件数にまとめた |
| `unowned-20261207.txt` | どのパッケージにも属さないファイルの一覧（パスだけ）。由来ごとに分けてある |
| `deployed-manifest-20261207.txt` | 実機に配備されたファイルの md5 照合一覧（2026-12-07 時点） |

## 版について

一覧の版は**必須ではない**。動作確認時点で入っていた版を記録したもの。
作り直すときは、その時点の trixie の最新版を入れてかまわない。

- apt の取得元は `deb http://deb.debian.org/debian trixie main` だけ。
- パッケージは 2026-11-06〜11-24 の間に入れたもので、それ以後の point release は当たっていない
  （48 個はいまの trixie より古い版）。
- 同じ版で再現したい場合（新しい版で動かなくなり、原因を切り分けたいときなど）は、
  snapshot.debian.org のその日付の時点を取得元にすれば入れられる。
- Debian 以外の版は `feedbackd` 一式の `0.8.2-1+kyf31` だけ（`patches/feedbackd/` のパッチで作り直したもの）。

## 作り直す

スクリプトは `rootfs/`（使い方は [`rootfs/README.md`](../../rootfs/README.md)）。
mmdebstrap で minbase と `rootfs/packages.txt` のパッケージを入れ、パッチを当てた `feedbackd`、`labwc`、`ModemManager` と
自作の設定パッケージ `kyf31-config` を足す。udev は普通にパッケージとして入る。

この一覧と比べるには `rootfs/compare-rootfs.sh TREE`。版は比べない。

### `unowned-20261207.txt` の節の意味

- `state`：端末ごとのデータ。イメージに入れない。
- `udev`：dpkg を通さずに展開されていた udev。作り直した rootfs ではパッケージになる。
- `boot`：起動のたびに initramfs が書く。
- `own`：自作の設定。`kyf31-config` か、自作のプログラムと一緒に入る。
- `firmware`：rootfs の中身ではない。起動時にモデムパーティション（p1）を `/usr/lib/firmware` に読み取り専用で mount しており、その中身が一覧に混入している。
- `generated`：パッケージのスクリプトなどが作るもの。
