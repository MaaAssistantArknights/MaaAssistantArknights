---
order: 11
icon: mdi:book-open-variant
---

# 推論バックエンド接続ガイド（実験的）

このガイドは、ネイティブ推論バックエンドを追加する開発者向けに、エンジン依存を MAA メインパッケージへ持ち込まずに `MaaBackendApi.h` の汎用 C ABI を実装し、拡張をパッケージ化してプロトコルチェックを通す方法を説明します。関数ごとの契約は[推論バックエンド ABI リファレンス](./inference-backend-abi-reference.md)、プロトコル概要は[推論バックエンドプロトコル](./inference-backend-protocol.md)を参照してください。

::: tip  
汎用 ABI は現在バージョン `1` で、実験的なインターフェースです。新しいバックエンドは `MaaBackendApi.h` で定義された汎用 C ABI を直接実装してください。OpenVINO 拡張は汎用シンボルのみをエクスポートします。  
:::

## 対象読者

- 独自のネイティブ推論ランタイムを MAA の独立した拡張として公開したい開発者。
- MAA メインパッケージを変更せず、エンジンの動的ライブラリ依存も追加せずに CPU / NPU / GPU 推論を差し替えたいプロジェクト。
- 現在のテスト対象は Windows x64 と Linux x64 です。ローダーは `arm64` も認識しますが、ARM64 は現在のサポート保証の対象外です。

ホストは拡張の読み込み、デバイス列挙、セッションのスケジュールだけを担当します。モデル形式、実行プロバイダー、デバイス選択、キャッシュ配置、ランタイム依存はバックエンドが所有します。

## 現在の接続点

汎用ローダー `BackendPlugin` は manifest に従って任意の準拠ネイティブライブラリを読み込めますが、現在のブランチで呼び出している宿主入口は OpenVINO の `OpenVinoPlugin` だけです。新しいバックエンドの ABI と拡張パッケージは独立して開発・検証できますが、GUI 設定やタスクチェーンで自動選択するには、宿主側のレジストリ、設定項目、構成移行も必要です。拡張ライブラリ単体では完結しません。

ディレクトリ名を `extensions/<backend_id>` にしただけで現在のホストが自動検出すると仮定しないでください。対応する宿主入口が既にあることを確認するか、宿主側の変更も同じコントリビューションに含めてください。

## 拡張ディレクトリ

推奨構成：

```text
extensions/
└── example/
    ├── manifest.json
    ├── MaaExampleBackend.dll
    ├── example_runtime.dll
    └── plugins.xml          # 任意、バックエンド専用設定
```

Linux では `.dll` を `.so` に置き換えます。`manifest.json`、メインライブラリ、`preload` に列挙したファイルはすべて同じディレクトリに置く必要があります。`library` と `preload` は裸のファイル名だけを書き、パス区切り、ドライブ文字、`..` を含めてはなりません。

## manifest v1

manifest はローダーがバックエンドを識別する唯一の入口です。最小例：

```json
{
  "backend_id": "example",
  "library": "MaaExampleBackend.dll",
  "backend_abi_version": 1,
  "arch": "x64",
  "runtime_version": "1.0.0",
  "capabilities": [
    "onnx",
    "device_info"
  ],
  "preload": [
    "example_runtime.dll"
  ]
}
```

フィールド規則：

| フィールド | 必須 | 説明 |
| --- | --- | --- |
| `backend_id` | はい | `[A-Za-z0-9_-]` の 1〜64 文字の安定 ID。`maa_backend_id()` と一致必須 |
| `library` | はい | メインライブラリの裸ファイル名。Windows は `.dll`、Linux は `.so` |
| `backend_abi_version` | はい | `MAA_BACKEND_ABI_VERSION` と一致。現在は `1` |
| `capabilities` | はい | 機能名配列。`maa_backend_capabilities()` と完全一致必須 |
| `schema_version` | いいえ | manifest スキーマ版。指定時は `1` 必須 |
| `arch` | いいえ | `x64` または `arm64`。指定時はホストと一致必須 |
| `runtime_version` | いいえ | ログ用のランタイム版文字列 |
| `preload` | いいえ | メインライブラリ前に順番に読み込む裸ファイル名 |

機能名とビット：

| 名前 | ビット | 意味 |
| --- | --- | --- |
| `onnx` | `1 << 0` | ONNX モデルセッション |
| `ocr_det` | `1 << 1` | OCR 検出 |
| `ocr_rec` | `1 << 2` | OCR 認識 |
| `dynamic_batch` | `1 << 3` | 動的 batch / 動的次元 |
| `device_info` | `1 << 4` | デバイス情報照会 |
| `exclusive_lock` | `1 << 5` | デバイス独占ロック |
| `model_introspection` | `1 << 6` | 入力形状の自動推定とモデルメタデータ取得（`maa_backend_session_input_shape` と `maa_backend_session_metadata` のエクスポートが必須） |

実際に実装した機能だけを宣言してください。manifest の機能とランタイム戻り値が一致しない場合、ローダーは読み込みを拒否します。実行時に機能を推測するより安全です。

## 16 個のエクスポート

すべてのバックエンドは次の 16 個の C シンボルをエクスポートする必要があります。シグネチャと引数は `MaaBackendApi.h` に従い、リファレンスで個別に説明します。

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

実装上の要点：

- `extern "C"` でエクスポートし、C++ の名前修飾を避ける。Linux ではデフォルト可視性を確保する。
- 失敗可能な関数は `MaaBackendStatus` を返す。`void` 関数は内部で例外を捕捉してから戻る。
- C++ 例外を ABI 境界の外へ出さない。`std::string`、`std::vector` などは実装内部だけで使う。
- `maa_backend_id()` はプロセス生存期間中有効な静的文字列を返す。呼び出しごとに一時 `std::string` を作らない。
- `maa_backend_abi_version()` はコンパイル時定数を返し、実行時設定に依存しない。
- デバイス ID、モデルパス、キャッシュディレクトリ、エラーテキストは UTF-8 C 文字列とする。

## ビルドとシンボル

独立した CMake ターゲットでビルドし、汎用ヘッダーディレクトリを include path に追加します：

```cmake
add_library(MaaExampleBackend SHARED
    MaaExampleBackend.cpp
)

target_compile_definitions(MaaExampleBackend PRIVATE MAA_BACKEND_EXPORTS)
target_include_directories(MaaExampleBackend PRIVATE
    ${CMAKE_SOURCE_DIR}/src/MaaBackendApi/include
)
```

`MAA_BACKEND_EXPORTS` により、Windows では `MaaBackendApi.h` が `__declspec(dllexport)` を使います。拡張に `MaaCore` をリンクしないでください。汎用 ABI は純粋な C 契約であり、拡張は標準 C/C++ ランタイムと独自の推論ランタイムだけを必要とします。

ビルド後にエクスポート表を確認します：

```powershell
dumpbin /exports build\bin\RelWithDebInfo\extensions\example\MaaExampleBackend.dll
```

Linux では：

```bash
nm -D --defined-only libMaaExampleBackend.so
```

16 個の `maa_backend_*` がすべて存在し、`extern "C"` の欠落による名前修飾がないことを確認します。

## ライフサイクルと呼び出し順

1. ローダーは manifest を読み、フィールド、パス、アーキテクチャ、preload を検証する。
2. `preload` を順番に読み込み、メインライブラリを読み込む。
3. 16 個のシンボルを解決し、ABI バージョン、`backend_id`、機能ビットを再確認する。
4. 読み込み成功後、ホストは `maa_backend_init()` を 1 回呼ぶ。拡張はここでランタイムを初期化し、`backend_config_utf8` を読み、デバイスを準備する。
5. デバイス列挙、デバイス情報、probe、ロック、セッション操作は `init` 成功後のみ呼ばれる。
6. バックエンド停止時、ホストは `maa_backend_shutdown()` を 1 回呼ぶ。拡張はセッション、ランタイム、キャッシュハンドルを解放する。

`init` の `cache_root_utf8` はホストが提供する書き込み可能なキャッシュルートで、ディスクキャッシュを使用しない場合は `NULL` または空にできます。`backend_config_utf8` は空でもよく、その場合はバックエンド既定設定を使います。キャッシュはバックエンド専用のサブディレクトリに置き、MAA インストールルートへ書き込まないでください。

汎用ローダー自身は `init` を呼びません。OpenVINO 参照実装では `OpenVinoPlugin` が読み込み成功後に呼びます。新しいバックエンドではホストのエントリポイントがこの工程を明示的に行う必要があり、怠ると後続のデバイス操作が失敗します。

## デバイスと probe

`maa_backend_devices()` は固定容量 `MaaBackendDeviceList` を埋め、最大 `MAA_BACKEND_MAX_DEVICES` 件を返します。各 ID は終端 `\0` を含む 64 バイトの容量を持ち、有効な文字数は最大 63 です。返した ID は `probe`、`device_info`、ロック関数、`session_create` で再び受け入れられる必要があります。

`maa_backend_probe()` は小さな実推論を実行し、デバイスが本当に動作することを確認します。ドライバーファイルの存在確認だけでは不十分です。失敗時は `MAA_BACKEND_ERR_PROBE_FAILED`、デバイス無効時は `MAA_BACKEND_ERR_DEVICE_DISABLED` を返します。ホストは CPU / NPU を並行 probe する可能性があるため、グローバルな直列ロックに依存してはなりません。

`maa_backend_device_info()` は `MaaBackendDeviceInfo` を埋めます。`name`、`driver_version`、`available` は診断用です。情報照会を実装しないバックエンドは `device_info` 機能を宣言しなくても構いませんが、関数自体はエクスポート必須です。

`maa_backend_mark_device_unavailable()` はプロセス内のサーキットブレーカーで、ディスクへ永続化してはなりません。ハードウェアまたはドライバー障害後、ホストまたはバックエンドがマークします。`maa_backend_device_unavailable()` が非ゼロを返す間、そのデバイスは本プロセスで使用しません。

## セッションとメモリ

`maa_backend_session_create()` はモデルパス、デバイス ID、任意のキャッシュサブディレクトリ、入力形状を受けます。`input_shape` の正数は固定次元、`0` は動的次元です。`model_introspection` をサポートする場合は `input_shape == NULL` かつ `rank == 0` でモデル本来の入力形状を推定します。失敗時は `*out_handle` を `0` にし、半初期化ハンドルを残してはなりません。

`maa_backend_session_infer()` の入力ビューは呼び出し側が所有し、バックエンドはその呼び出し中だけ読み取れます。`MaaBackendOutputBuffer` は呼び出し側がゼロ初期化します。出力 `data` はバックエンドが確保して所有し、呼び出し側は `maa_backend_output_free()` でのみ解放できます。

`maa_backend_output_free()` は null とゼロ初期化構造を受け入れ、繰り返し呼び出し可能でなければなりません。解放後は `data`、`element_count`、`capacity`、`rank` をクリアします。出力 rank が `MAA_BACKEND_MAX_OUTPUT_RANK` を超える場合は失敗を返し、`shape` の境界外へ書いてはなりません。

`maa_backend_session_infer()` の `caller_holds_lock` が非ゼロなら、呼び出し側が `lock_acquire` でデバイスロックを保持済みであり、バックエンドは内部ロックを省略します。独占デバイスでは acquire / release を同一スレッドで対にし、スレッド束縛ミューテックスを別スレッドで解放しないようにします。

`maa_backend_session_release()` の `abandon_if_exclusive` が非ゼロなら、デバイスがハングした可能性があるため、待機を放棄してセッションを解放します。通常経路では `0` を渡します。

## エラーとフォールバック

- 空引数、不正 ID、不正 shape：`MAA_BACKEND_ERR_INVALID_ARG`。
- デバイス無効：`MAA_BACKEND_ERR_DEVICE_DISABLED`。
- ロックタイムアウト：`MAA_BACKEND_ERR_LOCK_TIMEOUT`。
- モデルコンパイル/読み込み失敗：`MAA_BACKEND_ERR_COMPILE_FAILED`。
- 推論失敗：`MAA_BACKEND_ERR_INFER_FAILED`。
- 未対応デバイスまたは機能：`MAA_BACKEND_ERR_NOT_SUPPORTED`。
- 初期化失敗：`MAA_BACKEND_ERR_INIT_FAILED`。
- probe 失敗：`MAA_BACKEND_ERR_PROBE_FAILED`。

`err_buf` / `err_cap` は任意の UTF-8 診断バッファです。容量内に切り詰め、`\0` で終端し、秘密鍵、完全なモデルパス、その他の機密情報を書かないでください。エラーテキストはログ用であり、上位層が固定文言を API として解析してはなりません。

読み込み失敗、ABI 不一致、機能不一致、初期化失敗時、ホストは拡張を閉じて他の利用可能なバックエンドへフォールバックします。拡張は `exit`、`abort`、宿主プロセスの終了を呼んではなりません。

## パッケージとリリース

- 拡張パッケージには `manifest.json`、メインライブラリ、`preload` ファイル、必要なランタイムだけを含めます。PDB、テストキャッシュ、開発機の絶対パスを含めないでください。
- メインパッケージ更新時は `extensions/` を保持する必要があります。拡張パッケージは `MaaCore.dll` / `libMaaCore.so` を上書きしてはなりません。
- Windows と Linux は別々にパッケージ化し、ファイル名、`library`、`preload` を対象プラットフォームに合わせます。
- 拡張パッケージ版と `MAA_BACKEND_ABI_VERSION` は独立して記録します。プロトコル版の変更はパッケージ版の変更ではありません。
- リリース前にクリーンなディレクトリへ展開してテストし、開発ビルドツリーだけで検証しないでください。

## 検証手順

まずプロトコルチェックを実行します：

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir build\bin\RelWithDebInfo\extensions\example --device CPU
```

成功時の出力例：

```text
BACKEND_ABI_OK id=example abi=1 capabilities=0x11 devices=CPU selected=CPU
```

チェッカーは manifest、パス安全、16 個のエクスポート、機能ビット、init、デバイス列挙、任意の probe を対象とし、推論セッションは作成しません。セッション経路は別途テストします：

1. 固定 shape でセッションを作成し、`out_handle` が非ゼロであることを確認する。
2. 既知の入力で推論し、`element_count`、`rank`、`shape` がモデル出力と一致することを確認する。
3. `output_free` を繰り返し呼び、ポインター、容量、rank がクリアされることを確認する。
4. セッションを解放し、二重解放やクラッシュがないことを確認する。
5. 不正 manifest、欠落エクスポート、ABI 不一致、機能ビット不一致の負例を作り、ホストがクラッシュせず読み込みを拒否することを確認する。

最後に実際のタスクチェーンでデバイス probe、CPU フォールバック、GPU/NPU 切替、拡張欠落時の動作を確認します。プロトコルチェックの成功はゲームチェーンの合格ではありません。

## 接続チェックリスト

- [ ] `backend_id` が manifest と `maa_backend_id()` に一致する。ディレクトリ名に `backend_id` を使うのはパッケージ規約にすぎない。
- [ ] 16 個のエクスポートがすべて存在し、未修飾の C シンボルである。
- [ ] manifest の `capabilities` とランタイム戻り値が完全一致する。
- [ ] `init` / `shutdown` が部分初期化失敗を処理し、ホストを終了しない。
- [ ] すべてのデバイス ID がデバイス関数とセッション関数で受け入れられる。
- [ ] 入力ビューを呼び出し後に保持しない。
- [ ] 出力バッファがバックエンド所有で、`output_free` により解放され、ゼロ初期化が機能する。
- [ ] 例外が C ABI 境界を越えない。
- [ ] パッケージに PDB、絶対パス、メインパッケージファイルがない。
- [ ] プロトコル、セッション、負例、実タスクチェーンのテストが記録されている。
