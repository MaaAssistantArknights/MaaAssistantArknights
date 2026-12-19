---
order: 2
icon: basil:apple-solid
---

# Mac でのエミューレータ

::: tip  
問題が発生した場合は、まず [よくある質問](../faq.md) を参照してください  
:::

## Apple Silicon チップ

### Mac App Store 中国大陸公式サーバー版（実験的機能）

macOS 14 以降では、[Mac App Store](https://apps.apple.com/cn/app/id1454663939) からインストールした中国大陸公式サーバー向けの iOS 版を、方舟直连で操作できます。方舟直连は MAA の `MacPlayTools` プロトコルを使う別途ビルドが必要なツールです。

1. Xcode コマンドラインツールをインストールし、MAA のソースリポジトリのルートで `bash tools/ArknightsBridge/build.sh` を実行して、`build/ArknightsBridge/方舟直连.app` を開きます。
2. ゲームを手動で起動します。方舟直连に画面収録とアクセシビリティの権限を付与し、｢获取预览｣ を押します。ゲーム画面全体が 16:9 に近い比率で収まるように余白を調整し、｢启动连接｣ を押します。
3. MAA の接続設定でタッチモードに `MacPlayTools`、接続先に `127.0.0.1:17179`、スクリーンショットモードに ｢优化加速模式｣ を指定します。起動タスクのクライアント自動起動と、ゲームを終了するタスクを無効にします。
4. ツールの ｢分辨率指南｣ で ｢测试｣ を押し、現在のゲーム画面が 1280 × 720 で表示されることを確認します。テスト終了後、方舟直连は MAA の再接続を待ちます。

使用中は方舟直连を起動したまま、ゲームウィンドウを現在のデスクトップに置いてください。サイズ変更や別のディスプレイへの移動後は、プレビューを更新して再接続してください。対応する操作はシングルタッチのみです。自動戦闘でのオペレーターの配置位置と向きは未検証です。

### ✅ [PlayCover](https://playcover.io)（ネイティブに動作、最も流暢である 🚀）

実験的なサポート、問題が発生した場合は問題を開き、タイトルに `macOS` と明記してください。

注： `macOS` の仕組みにより、ゲームウィンドウを最小化したり、ステージマネージャーで別のウィンドウに切り替えたり、ウィンドウを別のデスクトップ/画面に移動したりすると、スクリーンショットに問題が発生し、正しく実行されなくなります。 👉🏻️ [issue](https://github.com/MaaAssistantArknights/MaaAssistantArknights/issues/4371#issuecomment-1527977512) を参照

::: steps

0. 要件: MAA バージョン v4.13.0-rc.1 以降

1. [PlayCover のフォークバージョン](https://github.com/hguandl/PlayCover/releases) をダウンロードしてインストールします。

2. [殻を剥がしたアークナイツ クライアント インストーラー](https://decrypt.day/app/id1454663939)をダウンロードし、 PlayCover にインストールします。

3. PlayCover で アークナイツを右クリックし、 `設定` - `バイパス` を選択し、 `PlayChainを有効にする` 、 `脱獄検出バイパスを有効にする` 、 `イントロスペクションの挿入` 、 `MaaTools` にチェックを入れ、 `OK` をクリックします。

4. この時、アークナイツを再び起動すれば、正常に動作できるようになります。タイトルバーの最後に `[localhost:port number]` と表示され、正常に有効になったことを示します。

5. MAAで、`設定` - `接続設定` 、 `タッチモード` の順にクリックし、 `MacPlayTools` を選択します。 `接続アドレス` は、上のタイトルバーの `[]` セクションにいたコンテンツを入力します。

6. セットアップが完了すると、MAA は接続する準備が整います。 画像認識でエラーが発生した場合は、PlayCover で解像度を 1080p に設定してみてください。

7. ステップ 3-5 は一度だけ行う必要があり、その後はアークナイツをアクティブにするだけで済みます。アークナイツのクライアントを更新するたびに、手順2を再度実行する必要があります。

:::

### ✅ [MuMu エミューレータ Pro](https://mumu.163.com/mac/)

サポートされています、ただしテストは少なく、 `MacPlayTools` 以外のタッチモードが必要です。 関連する問題 [#8098](https://github.com/MaaAssistantArknights/MaaAssistantArknights/issues/8098)

### ✅ [AVD](https://developer.android.com/studio/run/managing-avds)

サポートされています。[スクリーンショット強化モード](../connection.md#avd-スクリーンショット強化モード)の追加サポートもあります。

Android 10 以降、SELinux が `Enforcing` モードの場合、Minitouch は使用できません、別のタッチモードに切り替えてください。または SELinux を **一時的に** `Permissive` モードに切り替え。

### ✅ [BlueStacks Air](https://www.bluestacks.com/mac) （無料、Apple Mシリーズチップ向けに最適化されたバージョン）

サポート済み、テスト済みで、maatouch経由で`127.0.0.1:5555`に接続できます。

エミュレータの **`設定`** - **`詳細`** で **`Androidデバッグ（ADB）`** を有効にする必要があります。

## Intel チップ

::: tip  
Mac 版の開発は人手不足のため、更新速度が比較的遅いです。Mac に搭載されているマルチシステム機能を使って Windows をインストールし、Windows 版の MAA を使用することをお勧めします。  
:::

### ✅ [Bluestacks-CN](https://www.bluestacks.cn/)

サポートされています。エミュレータ `設定` - `エンジン設定` で `ADB接続を許可する` をオンにする必要があります。

### ✅ [Bluestacks](https://www.bluestacks.com/tw/index.html)

サポートされています。エミュレータ `設定` - `詳細` で `Androidデバッグブリッジ` をオンにする必要があります。

### ✅ [NOX](https://www.yeshen.com/)

サポートされています。

補足：mac の NOX の adb バイナリファイルの場所は `/Applications/NoxAppPlayer.app/Contents/MacOS/adb` 、親ディレクトリ `MacOS` の下で `adb devices` コマンドを使用してadbポートを表示できます。

### ✅ [AVD](https://developer.android.com/studio/run/managing-avds)

サポートされています。[スクリーンショット強化モード](../connection.md#avd-スクリーンショット強化モード)の追加サポートもあります。

Android 10 以降、SELinux が `Enforcing` モードの場合、Minitouch は使用できません、別のタッチモードに切り替えてください。または SELinux を **一時的に** `Permissive` モードに切り替え。
