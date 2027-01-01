# 復元とアンインストール手順

garaho2k を導入した KYF39 / KYF31 について、起動ファイルのロールバック、garaho2k 本体の削除、純正 Android への復元を行う手順です。

- 初回インストール手順: [初回インストール手順](install.md)
- ブートローダー（lk2nd）の復元: [ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）](bootloader-msm8909.md#純正-android-への復元)

コマンドはリポジトリのルートディレクトリで、対象機種とエイリアスを設定してから実行します。スクリプトの共通仕様や USB 接続時の注意事項は [初回インストール手順](install.md) と同じです。

```sh
export DEVICE=kyf39        # KYF31 の場合は kyf31
alias fi2k="scripts/first-install.py --device $DEVICE"
```

## 目的別の手順

| 目的 | 参照先 | garaho2k 内のデータ |
|---|---|---|
| 更新後に調子が悪いので直前のカーネルに戻したい | [カーネル・initramfs のロールバック](#カーネルinitramfs-のロールバック) | 保持 |
| garaho2k を削除して再インストールしたい | [garaho2k の削除](#garaho2k-の削除) → [初回インストール手順 3](install.md#3-本体のインストール) | **消去** |
| garaho2k をやめて純正 Android に戻したい | [純正 Android への復元](#純正-android-への復元) | 削除するか選択可能 |

---

## カーネル・initramfs のロールバック

通常更新に使用する `install-cache.sh` は、1 世代前の起動ファイルを保持しています。

```sh
boot/standalone/out/install-cache.sh status      # previous と current のファイル名が異なることを確認
boot/standalone/out/install-cache.sh rollback
```

通常起動できない場合は、端末を [fastboot 待機状態](#fastboot-待機状態にする) にし、正常なイメージを RAM 起動してから同じコマンドを実行します。詳細な手順や `previous` が使えない場合の対処は [ビルド・デプロイ・検証ガイド](../development/build-and-deploy.md#4-3-前世代へのロールバックと-ram-起動) を参照してください。初回インストール直後で一度も更新していない端末には前世代が存在しません。

**rootfs 本体を前の版へ戻す場合:** rootfs 専用のロールバック機能はありません。対象バージョンのソースからビルドし直し、[garaho2k の削除](#garaho2k-の削除) を行ったうえで [初回インストール手順 3](install.md#3-本体のインストール) を再実行してください。**写真、動画、メモ、SMS、連絡先、設定は消去されるため、事前にバックアップを取ってください。**

---

## garaho2k の削除

> **注意:** この操作を実行すると、garaho2k で作成した写真、動画、メモ、SMS、連絡先、設定もすべて消去され、元に戻せません。Android のアプリとデータ、および `boot` パーティションの lk2nd には触れません。

通常起動中の garaho2k 上からは削除できないため、端末を [fastboot 待機状態](#fastboot-待機状態にする) にしてインストール用イメージを RAM 起動します。

```sh
fastboot boot boot/out/boot-install-kyf39.img      # KYF31 の場合は boot-install.img
```

数秒待って PC 側に `172.16.42.2` が割り当てられたこと（`ip -4 addr`）を確認し、削除コマンドを実行します。

```sh
fi2k remove
```

機種を確認したうえで、端末側で実行するコマンドと削除対象を表示し、確認入力待ちで停止します。

```text
[phone] rm -rf /run/fi-cache/extlinux /run/fi-cache/extlinux.prev /run/fi-cache/.kyf31-update /run/fi-cache/pstore /run/fi-cache/kyf31-mainline.log
[phone] rm -rf /run/fi-data/local/trixie /run/fi-data/local/trixie.installing /run/fi-data/local/kyf31

This will delete garaho2k from the phone. It cannot be undone.
  userdata: /data/local/trixie and /data/local/kyf31, with garaho2k's photos, videos, notes,
            SMS, contacts and settings
  cache:    the boot files
Android's apps and data stay, and so does lk2nd in boot (restore-boot brings Android back).

Type KYF39 to continue, anything else to stop without changes:
```

- `/run/fi-cache` は端末の `/cache`、`/run/fi-data` は `/data` です。1 行目が起動ファイルとログ、2 行目が rootfs 本体とデータ領域です。
- 機種名を入力すると削除を実行します（それ以外の入力では何も変更せず終了します）。`fi2k --dry-run remove` でコマンドのみ事前確認できます。
- `garaho2k removed from userdata and cache` と表示されれば完了です。
- 手動更新時に残した退避ディレクトリ（`trixie.prev-…` など）や Android の `data/local/tmp` は削除せず、`still there:` に名前だけ表示します。
- 途中で中断した場合は `fi2k remove` を再実行してください。`DO NOT REBOOT` と表示された場合は電源を切らずに [初回インストール手順のトラブルシューティング](install.md#トラブルシューティング) を参照してください。

### 削除後の状態

電源を入れ直すと lk2nd が fastboot で待機します。続けて garaho2k を再インストールする場合は、再起動せずそのまま `fi2k install` を実行できます（[初回インストール手順 3.2](install.md#32-fi2k-install-の実行)）。純正 Android に戻す場合は次のセクションへ進んでください。

---

## 純正 Android への復元

1. （任意）上記の [garaho2k の削除](#garaho2k-の削除) を実行します。残したままでも Android の起動自体には干渉しませんが、`boot` を純正に戻した後は `fi2k remove` を実行できなくなるため、容量を空けたい場合は先に削除してください。
2. [ブートローダー（lk2nd）の準備と復元（KYF31 / KYF39）](bootloader-msm8909.md#純正-android-への復元) に従い、純正の `boot` パーティションを書き戻します。**導入前に取得したその端末のバックアップが必須です。**

---

## fastboot 待機状態にする

`/cache` に起動ファイルが存在する状態では、通常起動すると garaho2k が立ち上がります。lk2nd を fastboot で待機させる手順は [ブートローダー手順の fastboot 待機](bootloader-msm8909.md#fastboot-待機状態にする) を参照してください。`fastboot devices` に端末が表示されれば待機状態です。

---

## トラブルシューティング

端末に接続できない場合や `DO NOT REBOOT` が表示された場合は、[初回インストール手順のトラブルシューティング](install.md#トラブルシューティング) を参照してください。
