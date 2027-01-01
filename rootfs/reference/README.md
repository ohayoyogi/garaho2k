# rootfs 照合用ベースラインデータ

`rootfs/compare-rootfs.sh` および `scripts/compare-deployed.sh` が、再構築した rootfs やビルド成果物を参照・照合するために使用するベースライン一覧です（KYF31 実機の `/data/local/trixie` から採取）。

## 収録ファイル

| ファイル | 内容 |
|---|---|
| `packages-20261207.tsv` | 導入済み全パッケージ一覧（`dpkg-query -W` 出力） |
| `manual-20261207.txt` | 明示的に導入したパッケージ一覧（`apt-mark showmanual` 出力） |
| `dpkg-verify-20261207.txt` | `dpkg --verify` の結果（missing 行はディレクトリ別件数に集約） |
| `unowned-20261207.txt` | パッケージ管理外のファイル一覧（由来別に分類） |
| `deployed-manifest-20261207.txt` | 実機配置ファイルの MD5 照合マニフェスト |

## 使い方とバージョンの扱い

- 収録されているパッケージバージョンは参考記録であり、必須要件ではありません。rootfs の再構築には最新版の Debian `trixie` を使用できます（使い方は [`../README.md`](../README.md) を参照）。
- 特定時点の `trixie` で再現して問題を切り分ける場合のみ、`SNAPSHOT` 環境変数で `snapshot.debian.org` を指定します。
- `rootfs/compare-rootfs.sh TREE` はパッケージ名と未所有ファイルを照合します（バージョン番号の差は比較しません）。

### `unowned-20261207.txt` の分類

- `state`: 端末固有データ（イメージには含めない）
- `udev`: 旧環境で手動展開されていた udev（再構築時は通常パッケージとして導入）
- `boot`: 起動時に initramfs が生成するファイル
- `own`: garaho2k 独自の設定・プログラム
- `firmware`: 起動時に `modem` パーティションを `/usr/lib/firmware` へマウントした内容
- `generated`: パッケージのスクリプト等により自動生成されたファイル
