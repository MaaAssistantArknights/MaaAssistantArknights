---
order: 4
icon: mdi:plug
---

# 接続設定

## 自動検出

MAA は、現在**実行中の単一のエミュレータ**から ADB パス、接続アドレス、接続構成を自動的に検出して入力できます。

MAA v6.16.8 時点で自動検出に対応しているエミュレータと接続アドレスは以下の通りです。

- BlueStacks 5：`127.0.0.1:5555/5556/5565/5575/5585/5595/5554`
- MuMu エミュレータ：`127.0.0.1:16384/16416/16448/16480/16512/16544/16576`
- LDPlayer 9：`emulator-5554/5556/5558/5560`、`127.0.0.1:5555/5557/5559/5561`
- 夜神 (NoxPlayer)：`127.0.0.1:62001/59865`
- 逍遥 (MEmu)：`127.0.0.1:21503`
- テンセントアプリストア (5.10.56.xx 以降)：`127.0.0.1:5555`

検出に失敗した場合は、UAC 管理者権限で MAA を起動してもう一度検出を試してください。それでも失敗する場合は、下記の手動設定をご覧のうえ、上記のリストを参考にフィードバックをお寄せください。

## ADB パス

::: info 技術的詳細  
自動検出ではエミュレータの ADB を使用しますが、自動検出に問題が発生することがあります。その場合、手動で設定する必要があります。  
`ADB の強制置換`は、Google が提供する ADB をダウンロードして置換することで、一度設定すれば解決します。  
環境変数に利用可能な ADB が存在する場合は、`adb` と直接入力できます。  
:::

### エミュレータ提供の ADB を使用する

エミュレータのインストールパスに移動し、Windows ではタスクマネージャでプロセスを右クリックし、 ｢ファイルの場所を開く｣ を選択します。

最上位またはサブディレクトリに、`adb` を含む exe ファイルがあるはずです。検索機能を使用して選択します。

::: details いくつかの例  
`adb.exe` `HD-adb.exe` `adb_server.exe` `nox_adb.exe`  
:::

### Google 提供の ADB を使用する

[ここをクリックしてダウンロード](https://dl.google.com/android/repository/platform-tools-latest-windows.zip)し、解凍して、その中から `adb.exe` を選択します。

おすすめは、直接 `MAA` フォルダに解凍することです。そうすると、ADB パスに `.\platform-tools\adb.exe` を入力することができます。`MAA` フォルダと一緒に移動することもできます。

## 接続アドレス

::: tip  
ローカルで実行しているエミュレータの接続アドレスは `127.0.0.1:<ポート番号>` または `emulator-<四桁の数字>` です。  
:::

### ポート番号の取得

#### エミュレータ関連ドキュメントおよび参考ポート

- [Bluestacks 5](https://support.bluestacks.com/hc/ja/articles/360061342631-BlueStacks-5-BlueStacks-4%E3%81%8B%E3%82%89%E3%82%A2%E3%83%97%E3%83%AA%E3%82%92%E7%A7%BB%E8%A1%8C%E3%81%99%E3%82%8B%E6%96%B9%E6%B3%95) `5555`
- [MuMu](https://mumu.163.com/help/20240807/40912_1073151.html?maa) `16384`
- [MuMu Pro](https://mumu.163.com/mac/function/20240126/40028_1134600.html) `16384`
- [LDPlayer 9](https://help.ldmnq.com/docs/LD9adbserver#edc3863750608062bcb3feea256413dc) `emulator-5554`
- [逍遥](https://bbs.xyaz.cn/forum.php?mod=viewthread&tid=365537) `21503`
- [夜神](https://support.yeshen.com/zh-CN/qt/ml) `62001`
- [テンセントアプリストア](https://sj.qq.com/faq/3878) (5.10.56.xx 以降)：ADB ポートは `127.0.0.1:5555` 固定。ADB パス例：`C:\Program Files\Tencent\Androws\Application\バージョン番号\adb.exe`。

他のエミュレータについては[Zhaoqingqing's Blog](https://www.cnblogs.com/zhaoqingqing/p/15238464.html)を参照してください。

#### 多重起動について

- MuMu の多重起動マネージャーでは、実行中のポートを確認できます。
- Bluestacks 5 の設定内で現在の多重ポートを確認できます。
- _追加予定_

::: details 代替案

- オプション 1 : ADB コマンドを使用してエミュレータのポートを確認します
  1. **単一**のエミュレータを起動し、他に Android デバイスがこのコンピュータに接続されていないことを確認します。
  2. ADB 実行可能ファイルが格納されているフォルダでターミナルを起動します。
  3. 次のコマンドを実行します。

  ```sh
  # Windows コマンド プロンプト
  adb devices
  # Windows PowerShell
  .\adb devices
  ```

  以下は、出力例です

  ```text
  List of devices attached
  127.0.0.1:<ポート番号>   device
  emulator-<四桁の数字>  device
  ```

  使用 `127.0.0.1:<ポート>` または `emulator-<四桁の数字>` を接続アドレスとして使用します。

- 方法2：すでに確立されたADB接続を検索する
  1. 方法1を実行します。
  2. `Windowsキー+S` を押して検索バーを開き、 ｢リソースモニター｣ を入力して開きます。
  3. `ネットワーク` タブに切り替えて、モニターするポート名であるシミュレータープロセス名（例：`HD-Player.exe`）を検索します。
  4. シミュレータープロセスのすべてのリッスンポートを記録します。
  5. `TCP接続` タブの中で、`adb.exe` を探し、リモートポート列でシミュレーターリッスンポートに一致するポートを探します。

:::

### 自動的に複数のエミュレーターを起動する

複数のエミュレーターを同時に操作する場合、MAAフォルダを複数コピーし、**異なるMAA**、**同じadb.exe**、**異なる接続アドレス** を使用して接続します。
**[ブルースタックス国際版](./device/windows.md)を例に**、2つの多重起動エミュレーターの開始方法を紹介します。

#### エミュレーターexeにコマンドを添付して複数起動する

1. **単一**のエミュレーターを複数開始します。
2. タスクマネージャーを開き、該当するエミュレータープロセスを見つけます。詳細情報タブに移動し、列ヘッダーで右クリックし、 ｢列の選択｣ をクリックし、 ｢コマンドライン｣ を選択します。
3. 追加された ｢コマンドライン｣ 列で、 ｢...\Bluestacks_nxt\HD-Player.exe｣ の後にある内容を見つけます。
4. 見つけた `--instance Nougat32` のような内容を ｢起動設定｣ - ｢追加コマンド｣ に記入します。

::: tip  
操作が終了したら、 ｢ステップ2｣ で開いた ｢コマンドライン｣ 列を再度非表示にすることをお勧めします。これにより、パフォーマンスの低下を防ぎます。  
:::

::: details 例

```text
多開1:
エミュレーターパス: C:\Program Files\BlueStacks_nxt\HD-Player.exe
追加コマンド: --instance Nougat32 --cmd launchApp --package "com.hypergryph.arknights"
多開2:
エミュレーターパス: C:\Program Files\BlueStacks_nxt\HD-Player.exe
追加コマンド: --instance Nougat32_1 --cmd launchApp --package "com.hypergryph.arknights.bilibili"
```

`--cmd launchApp --package` の部分は起動後に指定のパッケージ名のアプリを自動で起動するためのものであり、必要に応じて変更してください。  
:::

#### シミュレーターやアプリを使用した複数起動の方法

1. マルチインスタンス管理ツールを開き、対応するシミュレーターのショートカットを追加します。
2. シミュレーターのショートカットのパスを ｢起動設定｣ - ｢シミュレーターのパス｣ に入力します。

::: tip  
一部のシミュレーターはアプリケーションのショートカットを作成することができ、それを使用してシミュレーターを直接起動し、明日方舟を開くことができます。  
:::

::: details 例

```text
多開1:
シミュレーターのパス: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\多開1.lnk
多開2:
シミュレーターのパス: C:\ProgramData\Microsoft\Windows\Start Menu\Programs\BlueStacks\多開2-明日方舟.lnk
```

:::

もし `シミュレータのパス` を使用して複数の起動操作を行う場合、`起動設定` - `追加コマンド` を空に設定することをお勧めします。

### BlueStacksシミュレータ Hyper-V 起動ごとにポート番号が異なります

`接続設定` で `接続構成` を `BlueStacksシミュレータ` に設定し、その後 `自動接続の検出` と `毎回再検出` をチェックします。

通常、これで接続できるはずです。接続できない場合、複数のシミュレータコアが存在するか、問題が発生している可能性がありますので、以下の追加設定をお読みください。

#### `ConfigKeyword` を指定

::: info 注意  
複数の起動機能が有効になっている場合や複数のシミュレータコアがインストールされている場合は、追加の設定が必要です。  
:::

`gui.new.json` 内で現在の設定名フィールド（設定-切り替え設定 で確認できます。デフォルトは `Default`）の下にある `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigKeyword` フィールドを検索し、内容を `"bst.instance.<シミュレータ番号>.status.adb_port"` に設定します。シミュレータ番号はシミュレータパスの `BlueStacks_nxt\Engine` 内で確認できます。

::: details 例  
Nougat64 コア：

```json
"ConfigKeyword": "bst.instance.Nougat64.status.adb_port"
```

Pie64_2 コア：（コア名の後の数字は複数の起動コアを示します）

```json
"ConfigKeyword": "bst.instance.Pie64_2.status.adb_port"
```

:::

#### `ConfigPath` を指定

::: info 注意  
MAA は現在 `bluestacks.conf` の保存場所をレジストリから読み取ろうとしますが、この機能が機能しない場合は、手動で設定ファイルのパスを指定する必要があります。  
:::

1. ブルースタックスシミュレータのデータディレクトリ内にある `bluestacks.conf` ファイルを見つけます。
   - 国際版のデフォルトパスは `C:\ProgramData\BlueStacks_nxt\bluestacks.conf` です。
   - 中国本土版のデフォルトパスは `C:\ProgramData\BlueStacks_nxt_cn\bluestacks.conf` です。

   注意：`C:\ProgramData`は隠しディレクトリです。必要に応じて、このアドレスをファイルエクスプローラのアドレスバーに直接貼り付けて、アクセスしてください。

2. 初めて使用する場合は、一度 MAA を実行して、MAA が設定ファイルを自動生成するようにします。

3. **MAA を閉じた後に**、`gui.new.json` を開き、現在の設定名フィールド（設定-切り替え設定 で確認できます。デフォルトは `Default`）の下にある `Gui.ConnectSettings.Extras.BluestacksExtra.ConfigPath` フィールドを検索して、`bluestacks.conf` の完全なパスを入力します。（スラッシュはエスケープ `\\` を使用してください）

::: details 例  
`C:\ProgramData\BlueStacks_nxt\bluestacks.conf` を使用しています。

```json
{
  "Configurations": {
    "Default": {
      "Gui": {
        "ConnectSettings": {
          "Extras": {
            "BluestacksExtra": {
              "ConfigPath": "C:\\ProgramData\\BlueStacks_nxt\\bluestacks.conf"
            }
          }
        }
      }
    }
  }
}
```

:::

#### MAA に戻ってテスト

`設定` - `接続設定` の `スクリーンショットテスト` 機能を使用して、接続先が意図したシミュレータコアであるかを確認できます。

## 接続設定

対応するエミュレーターの設定を選択してください。リストにない場合は一般モードを選択してください。一般モードが利用できない場合は他の利用可能な設定を試し、選択してください。

具体的な違いについては、[ソースコード](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/config.json#L57)をご覧ください。

### MuMu スクリーンショット強化モード

::: tip  
ここで説明するスクリーンショットとタッチの強化機能は、Windows x64 版 MuMu 向けです。  
:::

**バージョン要件**：公式版/Arknights Edition MuMu V4.1.26 以降、またはグローバル版 MuMu V5.21.3 以降。<!-- V3.8.13 -->

1. `設定` - `接続設定` で `MuMu のスクリーンショット拡張モードを有効にする` をチェックします。MAAは、スイッチをチェックすると、レジストリを通じてインストールパスを自動的に入力しようとします。

2. `MuMu エミュレータパス` には、MuMu インストールディレクトリのルート（`nx_device` または `shell` フォルダを含むディレクトリ）のパスを入力してください。例: `C:\Program Files\Netease\MuMuPlayer`。

3. MuMu ネットワークブリッジを使用している場合は、`MuMu ネットワークブリッジモード` を選択し、MuMu マルチインスタンスマネージャ内の対応するエミュレータのインスタンス番号を手動で入力する必要があります。例えば、メインインスタンスは `0` です。

**MuMu タッチ強化モード**：公式版 MuMu V6.3.2 以降が必要です。現在、Arknights Edition とグローバル版は未対応です。`MuMu のスクリーンショット拡張モードを有効にする` にチェックを入れた後、その下にある `MuMu タッチ強化を有効化` にチェックを入れると有効になります。

### MuMu のポップアップ広告を削除

`接続構成` で `MuMu Player` を選択し、`設定` - `接続設定` の `MuMu のポップアップ広告を削除` をクリックすると、MuMu がデスクトップの右下に表示する広告を削除できます。もう一度クリックすると元に戻せます。エミュレータ内と起動画面の広告は対象外です。

MAA はシステムに次のルールを追加します。エミュレータの動作、ADB 接続、MuMu の更新には影響しません。

- レジストリで MuMu の広告サービス（`MuMuNxService.exe`、旧バージョンでは `MuMuPlayerService.exe`）の起動を禁止します。
- Windows ファイアウォールで広告サービスの通信を禁止します。ファイアウォールが無効な場合や他のソフトウェアが管理している場合、このルールは機能しませんが、広告の削除には影響しません。

ルールの追加時に Windows が管理者権限を要求しますが、MAA 自体を管理者として実行する必要はありません。セキュリティソフトがレジストリの変更をブロックした場合は、許可してから再試行してください。

### LDPlayer スクリーンショット強化モード

LDPlayerの正式版9 V9.1.32 以降を使用する必要があります。<!-- V9.0.78 -->

1. `設定` - `接続設定` で `LD のスクリーンショット拡張モードを有効にする` にチェックします。MAAは、スイッチをチェックすると、レジストリを通じてインストールパスを自動的に入力しようとします。

2. `LD エミュレータパス` には `LDPlayer9` フォルダのパスを入力してください。例： `C:\leidian\LDPlayer9\`。

3. `インスタンス番号` には LD マルチインスタンス内でのエミュレーターの番号を入力してください。主インスタンスの場合は `0` です。

### ModAVD スクリーンショット強化モード

[ModAVD](https://github.com/ModAVD/ModAVD) エミュレーター向けです。MAA は ModAVD が提供する `modavd_extras` ライブラリを通じて、ADB を使わずにエミュレーターの画面を直接取得します。タッチは同じライブラリでエミュレーター側から直接操作する `ModAVD タッチ`、または MaaTouch を選択してください。

1. `設定` - `接続設定` - `接続構成` で `ModAVD` を選択します。`接続自動認識` で実行中の ModAVD インスタンスを検出することもできます。

2. `ModAVD ルートフォルダ` に ModAVD のルートフォルダ（`ModAVD.exe` があるフォルダ）を入力するか、`選択` から指定します。このフォルダに `extras\modavd_extras.dll` が必要です。ModAVD 0.39.0 以降のリリースパッケージには同梱されています。それより古いバージョンでは、まず ModAVD を更新するか、[ModAVDExtras の Release](https://github.com/ModAVD/ModAVDExtras/releases) から `modavd_extras.dll` をダウンロードし、その中の `extras` フォルダに置いてください。

3. `接続先アドレス` には対象インスタンスの `127.0.0.1:<ADB ポート>` を入力します（ADB ポート = コンソールポート + 1）。既定のポートでは 0 番のインスタンスが `127.0.0.1:20001` で、以降は 1 つごとに 10 ずつ増えます（`127.0.0.1:20011`、`127.0.0.1:20021`……）。`emulator-<コンソールポート>` でも構いません。インスタンス番号の入力は不要です。`ADBパス` には ModAVD ルートフォルダ内の `sdk\platform-tools\adb.exe` を指定できます。

4. `タッチモード` で `ModAVD タッチ` または `MaaTouch` を選択します。ModAVD は SELinux が `Enforcing` モードのため、標準の Minitouch は使用できません。

`ModAVD ルートフォルダ` が空欄の場合、MAA は ADB でのみスクリーンショットを取得します。

### WSA ウィンドウスクリーンショット強化モード

Windows Subsystem for Android（WSA）向けで、Root や外部ライブラリ不要のまま Android 11 / 12L / 13 / 16 の各 WSA に対応します。ADB スクリーンショットを経由せず Windows Graphics Capture（`FramePool`）でゲームウィンドウを直接取得し、複数サーバーのクライアントを別ウィンドウで同時起動できます。

1. `設定` - `接続設定` - `接続構成` で `WSA` を選択するか、`接続自動認識` で実行中の `WsaClient` と待ち受け ADB ポート（既定 `127.0.0.1:58526` やカスタムポート）を自動検出します。

2. `WSA ウィンドウスクリーンショット強化を有効にする` をオンにします（既定で有効）。通常 `WSA ウィンドウタイトル` は空欄のままでパッケージ名 / AUMID から自動一致します。

3. `タッチモード` で `WSA タッチ` を選択します。既定では専用の [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra)（通常エミュレーター向けの標準 `MaaTouch` とは分離、メインディスプレイでは利用不可時に `minitouch` へフォールバック、ADB Input にはフォールバックしません）を使用し、WSA フリーフォームウィンドウの Display とリアルタイムの `Task bounds` に座標を自動変換します。`WSA ホスト Win32 入力を有効にする` をオンにすると、`MaaTouch` / `minitouch` が利用できない場合のシングルタッチフォールバックとして PC 版と同様の `AnchoredTouch` 合成タッチ注入（Win10 1809+、カーソル非占有・ウィンドウ非移動）を使用します。

`WSA ウィンドウスクリーンショット強化` は `タッチモード` が `WSA タッチ` の場合にのみ有効です。接続時や操作時にゲームウィンドウが最大化されている場合、16:9 ではない場合、またはコンテンツ領域が `1280x720` 未満の場合は、MAA が最大化を解除して自動的に `1280x720` へ調整します（モニターの作業領域が `1280x720` 未満の場合は自動調整をスキップします）。すでに 16:9 かつ 720p 以上のウィンドウは元のサイズを維持します。WSA 2203 以前の場合は独立した `WSA (旧バージョン)` 接続構成を使用してください。

### ARPS スクリーンショットモード

::: warning  
この機能は実験的なもので、少数のデバイスでのみテストされています。  
:::

Android 12 以降の実機向けです。MAA は [ARPS](https://github.com/VisoTC/ARPS) のデバイス側プログラムを `/data/local/tmp` に転送し、shell 権限で実行します（アプリはインストールされません）。スクリーンショットごとに `adb reverse` 経由で LZ4 圧縮された生フレームを 1 枚取得するため、実機でのスクリーンショット時間を大きく短縮できます。

1. [物理的な Android デバイス](./device/android.md) を参考に ADB 接続を設定してください。有線接続を推奨します。

2. `設定` - `接続設定` - `接続構成` で `ARPS (実験的)` を選択します。

3. 必要に応じて以下のオプションを調整します：
   - `画面消灯時に点灯`：スクリーンショット開始時に画面が消灯していれば、電源キーで点灯します。
   - `画面を常に点灯`：スクリーンショット中はシステムによる自動消灯を防ぎ、5 秒間操作がないと解除します。
   - `切断後の画面状態`：MAA の切断後、接続前の状態に戻す・点灯したまま・消灯から選びます。

ARPS が有効にならない場合、MAA はタスクを停止して通知します。Android のバージョンと ADB 接続を確認するか、`一般モード` に戻してください。

## タッチモード

1. [Minitouch](https://github.com/DeviceFarmer/minitouch)：Android タッチイベントを操作するための C 言語で書かれたツールで、`evdev` デバイスを操作し、外部プログラムがタッチイベントとジェスチャーをトリガーできる Socket インターフェースを提供します。Android 10 以降、SELinux が `Enforcing` モードの場合、Minitouch は使用できなくなりました。<sup>[出典](https://github.com/DeviceFarmer/minitouch?tab=readme-ov-file#for-android-10-and-up)</sup>(標準)
2. [MaaTouch](https://github.com/MaaAssistantArknights/MaaTouch)：MAA による Java で Minitouch を再実装し、Android の `InputDevice` を使用し、追加の機能を付加しました。(実験機能)
3. ADB Input：直接 ADB を呼び出して、Android の `input` コマンドを使用してタッチ操作を行います。OS バージョンが古い物理デバイス専用で、他のモードが使える場合は選択しないでください。ADB Input のスワイプはズレやすいため、スワイプ速度が非常に遅く設定され、スワイプ距離も他のモードと異なります。正確な座標制御が必要な場面では使用できません。(非推奨)
4. MuMu タッチ強化：MuMu の外部レンダラープロセスのタッチインターフェースを呼び出します。`MuMu のスクリーンショット拡張モードを有効にする` をチェックした後にのみタッチモードのドロップダウンに表示され、利用できない場合は自動的に Minitouch にフォールバックします（実験機能）。公式版 MuMu V6.3.2 以降が必要で、Arknights Edition とグローバル版は未対応です。MuMu のバックグラウンド常駐（バックグラウンド放置）シーンでの操作に対応します。
5. ModAVD タッチ：ModAVD に同梱の `modavd_extras` ライブラリを使い、エミュレーターのコンソール経由でエミュレーター自身の仮想タッチスクリーンにタッチを送ります。ゲスト側で MaaTouch を動かす必要はありません。`ModAVD` 接続設定でのみ使え、ライブラリが対応していないか使えない場合は自動的に MaaTouch にフォールバックします（実験機能）。
6. WSA タッチ：`WSA` のフリーフォームウィンドウ向けに設計され、ゲームウィンドウ座標と WSA メイン/サブディスプレイのリアルタイム `Task bounds` 座標を自動変換します。既定では専用の [MaaTouch-WSA-extra](https://github.com/MaaAssistantArknights/MaaTouch-WSA-extra) を使用し（他接続設定の標準 `MaaTouch` には影響せず、メインディスプレイでは利用不可時に `minitouch` へフォールバック）、利用不可時はオプションで PC 版同様の `AnchoredTouch` ホスト入力にフォールバックします（ADB Input へはフォールバックしません・実験機能）。

## ADB Lite

MAA によって独自に実装された ADB クライアントで、オリジナルの ADB よりも多重の ADB プロセスを開始せずに済み、パフォーマンスの低下を抑えることができますが、一部のスクリーンショット方法は使用できません。

推奨されますが、具体的な利点と欠点はまだフィードバックを得ていません。~~テストを手伝ってください x3~~
