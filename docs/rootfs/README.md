# KYF31 の Debian rootfs（/data/local/trixie）の中身（2026-12-07 時点）

実機の rootfs から取り出した一覧。rootfs を作り直すときの材料と、作り直したものの照合に使う。

| ファイル | 中身 |
|---|---|
| `packages-20261207.tsv` | 入っている全パッケージ（728 個）。`dpkg-query -W` の出力（状態、パッケージ名:アーキテクチャ、版） |
| `manual-20261207.txt` | 明示的に入れたパッケージ（251 個）。`apt-mark showmanual` の出力。依存で入ったものは含まない |
| `dpkg-verify-20261207.txt` | `dpkg --verify` の結果。パッケージのファイルを後から書き換えた箇所がわかる。「missing」の行はディレクトリごとの件数にまとめた |
| `unowned-20261207.txt` | どのパッケージにも属さないファイルの一覧（パスだけ）。由来ごとに分けてある |

## 版について

一覧の版は**必須ではない**。動作確認をしたときに、たまたまその版が入っていたというだけ。
作り直すときは、その時点の trixie の最新版を入れてかまわない。

- apt の取得元は `deb http://deb.debian.org/debian trixie main` だけ。
- パッケージは 2026-11-06〜11-24 の間に入れたもので、それ以後の point release は当たっていない
  （48 個はいまの trixie より古い版）。
- 同じ版で再現したい場合（新しい版で動かなくなり、原因を切り分けたいときなど）は、
  snapshot.debian.org のその日付の時点を取得元にすれば入れられる。
- Debian 以外の版は `feedbackd` 一式の `0.8.2-1+kyf31` だけ（下の「apt の外」）。

## 作り直す手順（案）

1. mmdebstrap で trixie armhf の最小構成を作り、`manual-20261207.txt` のパッケージを入れる
   （開発用のパッケージ（`-dev`、コンパイラなど）は、実機に置かずビルド用 rootfs だけに入れる案もある）。
2. apt の外にあるものを足す：
   - **feedbackd**：`kyf31-mainline/feedback/` のパッチで Debian のソースから .deb を作り
     （`feedback/build.sh`）、ローカルの apt リポジトリから入れる。
   - **udev**：実機では `udev_257.13-1~deb13u1` の .deb を `dpkg -x` で展開して置いただけで、
     dpkg の管理外になっている。作り直すときは普通に apt で `udev` を入れる。
   - **自作の設定と変更**（`unowned` の `own` の節）：`/etc/bananui`、`/etc/xkb`、dbus のポリシー、
     udev のルール、feedbackd のテーマ、アイコン、`/etc/asound.conf` など。
     `kyf31-config` パッケージにまとめる案。
   - **パッケージのファイルを書き換えたもの**（`dpkg-verify`）：
     `/usr/share/X11/xkb/keycodes/evdev`（キー割り当ての修正）、`/etc/gai.conf`（IPv4 優先）、
     `/etc/umtprd/umtprd.conf`（MTP）。dpkg-divert か `/etc` 側の上書きにして kyf31-config に入れる。
3. 自作のプログラム（/usr/local、/opt）は、各リポジトリでビルドして入れる（`../REPRODUCE-KYF31.md`）。
4. **入れてはいけないもの**：
   - `firmware` の節：端末のモデムパーティションから取り出したもの。配布しない。
     作り直したあと、端末ごとに取り出して置く。
   - `state` の節：ssh のホスト鍵、PAM の状態、モデムの EFS の写し、SMS・通話履歴・アラーム、
     machine-id など。端末ごとのデータなので、イメージには入れない。
5. 照合：作り直した rootfs で同じ 4 つの一覧を取り、差を見る。版の違いは問題にしない。
   見るのは、パッケージの有無、`own` の節のファイル、`dpkg --verify` で出る書き換え。
