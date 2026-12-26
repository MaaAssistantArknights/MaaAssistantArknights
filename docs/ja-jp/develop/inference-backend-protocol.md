---
order: 10
icon: mdi:api
---

# 推論バックエンドプロトコル（実験的）

このページは、MAA ホストとネイティブ推論バックエンド拡張の間の最小プロトコルを定義します。現在の汎用 ABI バージョンは `1` で、`MaaBackendApi.h` を実装する Windows / Linux x64 拡張に適用されます。OpenVINO 拡張は現在の参照実装であり、プロトコルそのものではありません。

インストールとデバイスの選択は [OpenVINO アクセラレーション](./openvino-acceleration.md) を参照してください。

## 目的と境界

プロトコルは次の 4 点を扱います。

1. ホストがバックエンド拡張を発見、検証、ロードする方法；
2. 拡張がデバイス、機能、推論セッションを公開する方法；
3. 入力テンソル、出力バッファ、排他的デバイスロックの所有権；
4. バージョン不一致、デバイス利用不可、ロード失敗時の安全なフォールバック。

モデル形式、推論エンジン、GUI 文言、バックエンド固有の設定は規定しません。バックエンドは独自のランタイム、ドライバー、キャッシュディレクトリを使用できますが、エンジン固有の依存関係をメインパッケージへ持ち込んではなりません。

## manifest v1

拡張ディレクトリ直下の `manifest.json` が唯一の入口です。例：

```json
{
  "schema_version": 1,
  "backend_id": "openvino",
  "library": "MaaOpenVino.dll",
  "backend_abi_version": 1,
  "arch": "x64",
  "runtime_version": "2026.1.0",
  "capabilities": [
    "onnx",
    "ocr_det",
    "ocr_rec",
    "dynamic_batch",
    "device_info",
    "exclusive_lock",
    "model_introspection"
  ],
  "preload": [
    "tbb12.dll",
    "openvino.dll"
  ]
}
```

必須フィールド：

- `backend_id`：`[A-Za-z0-9_-]` から成る 1〜64 文字の安定した識別子。ホストは実行時の `maa_backend_id()` と一致することを要求します。
- `library`：拡張 DLL / SO の裸のファイル名。パス区切り文字やドライブ文字を含めてはなりません。

  プラットフォームに応じたライブラリ拡張子を使用します。Windows は `.dll`、Linux は `.so` です。ファイル名はパスを含まない裸の名前にしてください。  

  OpenVINO パッケージのプラットフォーム別ファイル名は次のとおりです。Windows は `MaaOpenVino.dll`、`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`、Linux は `libMaaOpenVino.so`、`libopenvino.so*`、`libopenvino_onnx_frontend.so*`、`libopenvino_intel_cpu_plugin.so*`、`libopenvino_intel_npu_plugin.so*`、`libopenvino_intel_npu_compiler.so*`、`libtbb.so*`、`libtbbbind*.so*` です。Linux の manifest では共有ライブラリを拡張ディレクトリから解決するため、`preload` は空配列にします。

Linux の manifest では、library と preload を次のように設定します。

```json
{
  "library": "libMaaOpenVino.so",
  "preload": []
}
```

- `backend_abi_version`：`MAA_BACKEND_ABI_VERSION` と等しく、現在は `1`。
- `capabilities`：機能名の配列。実行時の `maa_backend_capabilities()` と完全に一致する必要があります。ABI v1 の有効名は `onnx`、`ocr_det`、`ocr_rec`、`dynamic_batch`、`device_info`、`exclusive_lock`、`model_introspection` です。

任意フィールド：

- `schema_version`：manifest スキーマバージョン。指定時は `1` である必要があります。
- `arch`：`x64` または `arm64`。指定時はホストのアーキテクチャと一致する必要があります。

  今回の OpenVINO パッケージは x64 のみを対象とします。`arm64` は、対応する arm64 バイナリを実際に提供するバックエンドでのみ有効です。  
- `runtime_version`：ログ用のランタイムバージョン。
- `preload`：メインライブラリの前に順番にプリロードする裸のファイル名。ファイル欠落は警告として記録し、メインライブラリのロードを飛ばすべきではありません。

ローダーはパス traversal、必須フィールド欠落、未知の機能、ABI 不一致、アーキテクチャ不一致、実行時 ID 不一致、必須エクスポート欠落を拒否します。

## 必須エクスポート

すべての汎用バックエンドは次の 16 個の C シンボルをエクスポートする必要があります。

```text
maa_backend_abi_version
maa_backend_id
maa_backend_capabilities
maa_backend_init
maa_backend_shutdown
maa_backend_devices
maa_backend_probe
maa_backend_device_info
maa_backend_device_unavailable
maa_backend_mark_device_unavailable
maa_backend_lock_acquire
maa_backend_lock_release
maa_backend_session_create
maa_backend_session_infer
maa_backend_session_release
maa_backend_output_free
```

`model_introspection` を宣言する場合、`maa_backend_session_input_shape` と `maa_backend_session_metadata` もエクスポートする必要があります。

ホストは `MaaBackendApi.h` で宣言されたシグネチャのみで呼び出し、ファイル名、ディレクトリ名、バックエンド固有設定から動作を推測しません。

## ライフサイクル

1. ローダーは manifest を読み、フィールドとパスを検証し、`preload` をプリロードしてから `library` をロードします。
2. ローダーは 16 個のシンボルを解決し、`maa_backend_abi_version()` と `maa_backend_id()` で ID を再確認します。
3. ロード成功後、ホストは `maa_backend_init()` を 1 回呼び出します。拡張はこの間にランタイムを初期化します。
4. デバイス列挙、probe、デバイス情報、ロック、セッション操作は `init` 成功後のみ呼び出されます。
5. MAA はスレッド終了時に出力を解放できるようにライブラリを保持します。独自のホストでは、すべての呼び出しの終了後にバッファとセッションを解放し、`maa_backend_shutdown()` を呼び出します。
6. ロード失敗、ID 不一致、機能不一致の場合は、ホストがライブラリを閉じて他の利用可能なバックエンドへフォールバックします。拡張は失敗経路でホストを終了させてはなりません。

## メモリとスレッド

- `MaaBackendTensorView.data` は呼び出し側が所有し、拡張は該当の `session_infer` 呼び出し中のみ読み取れます。
- `MaaBackendOutputBuffer` は呼び出し側がゼロ初期化する必要があります。出力 `data` は拡張が確保して所有し、呼び出し側は `maa_backend_output_free()` でのみ解放できます。
- `maa_backend_output_free()` は null ポインターとゼロ初期化構造を受け入れ、繰り返し呼び出し可能でなければなりません。解放後は `data`、`element_count`、`capacity`、`rank` をクリアします。
- 同一セッションハンドルの `session_infer` は拡張が直列化します。異なるセッションは並行実行できます。デバイス単位の排他ロックはバックエンドが実装し、呼び出し側は `lock_acquire` / `lock_release` で所有を表現します。
- 別々のセッションは並行して作成、解放できます。拡張側で共有状態を同期してください。

## エラー意味論

- 失敗可能なエクスポートは `MaaBackendStatus` を返します。`MAA_BACKEND_OK` が成功で、その他の値はヘッダー定義に従います。
- `err_buf` / `err_cap` は任意の UTF-8 診断バッファです。実装は安全に切り詰め、`\0` で終端し、機密情報を書き込んではなりません。
- 例外は C ABI 境界を越えてはなりません。各エクスポートは関数内で例外を捕捉し、状態コードへ変換する必要があります。`void` エクスポートは捕捉後にそのまま返します。
- 失敗時に半初期化セッション、未解放の出力ポインター、未解放のデバイスロックを残してはなりません。

## バージョンと互換性

- `MAA_BACKEND_ABI_VERSION` はプロトコルバージョンであり、MAA パッケージのバージョンではありません。現在は `1` のみを固定しています。
- 構造体レイアウト、関数シグネチャ、必須エクスポート集合、呼び出し意味論の変更は非互換であり、ABI バージョンを上げてホストが明示的に受け入れる必要があります。
- 非互換バージョンはロードを拒否して理由を記録し、旧解釈へ暗黙に降格してはなりません。
- 拡張パッケージは汎用 `maa_backend_*` シンボルのみをエクスポートします。
- 拡張パッケージのバージョンはプロトコルバージョンと独立して記録します。

## 適合性チェック

リポジトリは `tools/BackendAbiCheck/backend_abi_check.py` を提供します。チェッカーは manifest を読み、必須フィールド、パス安全、機能名、エクスポート表を検証し、任意で機能、デバイス列挙、probe を呼び出します。

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <拡張ディレクトリ> --device CPU
```

終了コード `0` はプロトコルチェック成功、非ゼロは manifest、エクスポート、probe の失敗を意味します。チェッカーはゲーム内チェーン試験を置き換えず、ホストの本番フォールバック方針も変更しません。
