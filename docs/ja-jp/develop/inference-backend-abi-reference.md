---
order: 12
icon: mdi:code-braces
---

# 推論バックエンド ABI リファレンス（実験的）

このページは、汎用推論バックエンド拡張を実装する開発者向けの `MaaBackendApi.h` 規範説明です。リポジトリのヘッダーが最終的な正であり、本ページとヘッダーが矛盾する場合はヘッダーに従います。導入手順、manifest、パッケージングは[推論バックエンド接続ガイド](./inference-backend-integration-guide.md)、プロトコル概要は[推論バックエンドプロトコル](./inference-backend-protocol.md)を参照してください。

::: warning  
現在の ABI バージョンは `1` です。構造体レイアウト、関数シグネチャ、必須エクスポート集合、呼び出し意味論を非互換に変更する場合は `MAA_BACKEND_ABI_VERSION` を上げる必要があります。宿主が旧レイアウトで新ライブラリを読んではなりません。  
:::

## ヘッダーとエクスポートマクロ

拡張のソースファイルでエクスポートマクロを定義してからヘッダーをインクルードします：

```c
#define MAA_BACKEND_EXPORTS
#include "MaaBackendApi.h"
```

`MaaBackendApi.h` は Windows で `MAA_BACKEND_API` を `__declspec(dllexport)` に、Linux で `__attribute__((visibility("default")))` に展開します。すべてのエクスポートは `extern "C"` ブロック内に置きます。C++ 実装は独自のランタイムヘッダーを含められますが、ABI シグネチャに C++ 型を入れてはなりません。

## 定数

| 名前 | 値 | 説明 |
| --- | --- | --- |
| `MAA_BACKEND_ABI_VERSION` | `1u` | 汎用 ABI バージョン |
| `MAA_BACKEND_DEVICE_NAME_CAP` | `128` | デバイス名の文字容量 |
| `MAA_BACKEND_DEVICE_ID_CAP` | `64` | デバイス ID の文字容量 |
| `MAA_BACKEND_MAX_DEVICES` | `16` | デバイスリスト最大件数 |
| `MAA_BACKEND_MAX_OUTPUT_RANK` | `8` | 出力 shape の最大 rank |

`MAA_BACKEND_DEVICE_NAME_CAP` と `MAA_BACKEND_DEVICE_ID_CAP` は終端 `\0` を含みます。書き込み時はその 1 バイトを確保してください。

## 基本型

### `MaaBackendCapabilities`

`uint64_t` のビットセットです。現在の定義：

| マクロ | ビット | 意味 |
| --- | --- | --- |
| `MAA_BACKEND_CAP_ONNX` | `1 << 0` | ONNX モデルセッション |
| `MAA_BACKEND_CAP_OCR_DET` | `1 << 1` | OCR 検出 |
| `MAA_BACKEND_CAP_OCR_REC` | `1 << 2` | OCR 認識 |
| `MAA_BACKEND_CAP_DYNAMIC_BATCH` | `1 << 3` | 動的 batch / 動的次元 |
| `MAA_BACKEND_CAP_DEVICE_INFO` | `1 << 4` | デバイス情報 |
| `MAA_BACKEND_CAP_EXCLUSIVE_LOCK` | `1 << 5` | デバイス独占ロック |
| `MAA_BACKEND_CAP_MODEL_INTROSPECTION` | `1 << 6` | 入力形状の自動推定とモデルメタデータ取得 |

機能ビットは manifest の `capabilities` 配列と完全一致する必要があり、不一致ならローダーが拒否します。

### `MaaBackendStatus`

| 値 | 名前 | 意味 |
| --- | --- | --- |
| `0` | `MAA_BACKEND_OK` | 成功 |
| `1` | `MAA_BACKEND_ERR_INVALID_ARG` | null 引数、不正 ID、不正 shape など |
| `2` | `MAA_BACKEND_ERR_LOCK_TIMEOUT` | デバイスロックのタイムアウト |
| `3` | `MAA_BACKEND_ERR_COMPILE_FAILED` | モデル読込、コンパイル、セッション作成失敗 |
| `4` | `MAA_BACKEND_ERR_INFER_FAILED` | 推論失敗 |
| `5` | `MAA_BACKEND_ERR_DEVICE_DISABLED` | デバイス無効 |
| `6` | `MAA_BACKEND_ERR_NOT_SUPPORTED` | 未対応デバイスまたは機能 |
| `7` | `MAA_BACKEND_ERR_INIT_FAILED` | ランタイム初期化失敗 |
| `8` | `MAA_BACKEND_ERR_BUFFER_TOO_SMALL` | 出力/診断バッファ不足。予約値 |
| `9` | `MAA_BACKEND_ERR_PROBE_FAILED` | probe 失敗 |

状態値は言語間の契約です。未定義値を追加してはなりません。新しい状態は ABI 変更であり、ヘッダーと宿主マッピングを同期する必要があります。

### `MaaBackendSessionHandle`

不透明な `uint64_t` ハンドルです。`0` は無効です。バックエンドは任意の非ゼロ値を割り当てられますが、`session_release` 後は無効でなければなりません。ハンドルはポインターではなく、逆参照してはなりません。

### `MaaBackendTensorView`

| フィールド | 型 | 意味 |
| --- | --- | --- |
| `data` | `const float*` | 呼び出し側が所有する入力データ |
| `element_count` | `size_t` | 総要素数 |
| `shape` | `const int64_t*` | 呼び出し側が所有する次元配列 |
| `rank` | `size_t` | 次元数。`0` より大きい必要あり |

バックエンドはその `session_infer` 呼び出し中だけ読み取れます。後続呼び出しのためにポインターを保持してはなりません。

### `MaaBackendOutputBuffer`

| フィールド | 型 | 意味 |
| --- | --- | --- |
| `data` | `float*` | バックエンドが確保して所有する出力データ |
| `element_count` | `size_t` | 実際の出力要素数 |
| `capacity` | `size_t` | 確保済み容量（要素数） |
| `shape` | `int64_t[8]` | 出力次元 |
| `rank` | `size_t` | 出力 rank。`8` 以下 |

呼び出し側は構造体全体をゼロ初期化する必要があります。`capacity` が不足する場合、新しいバッファの確保に成功してから旧ポインターを解放します。`bad_alloc` で dangling pointer を残してはなりません。呼び出し側は `maa_backend_output_free()` でのみ解放できます。

### `MaaBackendDeviceInfo`

| フィールド | 型 | 意味 |
| --- | --- | --- |
| `name` | `char[128]` | UTF-8 表示名。終端 `\0` を含む |
| `driver_version` | `uint32_t` | 数値ドライバーバージョン。不明なら `0` |
| `available` | `int32_t` | 非ゼロで現在利用可能 |
| `reserved` | `int32_t` | 予約。`0` を書く |

### `MaaBackendDeviceList`

| フィールド | 型 | 意味 |
| --- | --- | --- |
| `device_ids` | `char[16][64]` | デバイス ID 配列。各要素は終端 `\0` を含む |
| `count` | `size_t` | 有効件数。最大 `16` |

## エクスポートシグネチャ

以下の v1 シグネチャは逐語的に一致する必要があります。引数名は説明用です。

```c
uint32_t maa_backend_abi_version(void);
const char* maa_backend_id(void);
MaaBackendCapabilities maa_backend_capabilities(void);

MaaBackendStatus maa_backend_init(
    const char* cache_root_utf8,
    const char* backend_config_utf8,
    char* err_buf,
    size_t err_cap);

void maa_backend_shutdown(void);

MaaBackendStatus maa_backend_devices(
    MaaBackendDeviceList* out_devices,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_probe(
    const char* device_id_utf8,
    const char* model_path_utf8,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_device_info(
    const char* device_id_utf8,
    MaaBackendDeviceInfo* out_info,
    char* err_buf,
    size_t err_cap);

int32_t maa_backend_device_unavailable(const char* device_id_utf8);
void maa_backend_mark_device_unavailable(
    const char* device_id_utf8,
    const char* reason_utf8);

MaaBackendStatus maa_backend_lock_acquire(
    const char* device_id_utf8,
    uint32_t timeout_ms,
    char* err_buf,
    size_t err_cap);

void maa_backend_lock_release(const char* device_id_utf8);

MaaBackendStatus maa_backend_session_create(
    const char* model_path_utf8,
    const char* device_id_utf8,
    const char* cache_subdir_utf8,
    const int64_t* input_shape,
    size_t rank,
    MaaBackendSessionHandle* out_handle,
    char* exec_device_buf,
    size_t exec_device_cap,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_session_infer(
    MaaBackendSessionHandle handle,
    const MaaBackendTensorView* input,
    MaaBackendOutputBuffer* output,
    int32_t caller_holds_lock,
    char* err_buf,
    size_t err_cap);

void maa_backend_output_free(MaaBackendOutputBuffer* output);
void maa_backend_session_release(
    MaaBackendSessionHandle handle,
    int32_t abandon_if_exclusive);

/* オプションエクスポート：MAA_BACKEND_CAP_MODEL_INTROSPECTION 宣言時のみ必須 */
MaaBackendStatus maa_backend_session_input_shape(
    MaaBackendSessionHandle handle,
    int64_t* out_shape,
    size_t* in_out_rank,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus maa_backend_session_metadata(
    MaaBackendSessionHandle handle,
    char* out_json_utf8,
    size_t* in_out_size,
    char* err_buf,
    size_t err_cap);
```

## アイデンティティ関数

### `maa_backend_abi_version`

- 引数：なし。
- 戻り値：コンパイル時定数 `MAA_BACKEND_ABI_VERSION`。
- 呼び出し時期：ロード時、`init` 前後の任意スレッド。
- 制約：設定やランタイム状態を読んではなりません。

### `maa_backend_id`

- 引数：なし。
- 戻り値：プロセス生存期間中有効な静的文字列。
- 制約：manifest の `backend_id` と宿主の期待 ID に完全一致。`[A-Za-z0-9_-]` の 1〜64 文字のみ。
- 失敗：状態コードなし。null または不正 ID はローダーが拒否します。

### `maa_backend_capabilities`

- 引数：なし。
- 戻り値：機能ビットセット。
- 制約：manifest の `capabilities` と完全一致。未実装機能を宣言してはなりません。
- 呼び出し時期：ロード時、`init` 前後の任意スレッド。

## ライフサイクル関数

### `maa_backend_init`

引数：

- `cache_root_utf8`：宿主が提供する書き込み可能なキャッシュルート。空不可。バックエンドは配下に独自サブディレクトリを作れます。
- `backend_config_utf8`：任意のバックエンド設定パス（UTF-8）。空なら既定設定。
- `err_buf` / `err_cap`：任意の診断バッファ。

戻り値：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_INIT_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`。

制約：

- 宿主はロード成功後に 1 回呼びます。バックエンドはデバイス/セッション関数が使える前にランタイム初期化を完了する必要があります。
- 部分失敗時は作成済みランタイムとスレッドをロールバックし、バックグラウンドスレッドを残してはなりません。
- `init` 失敗後に宿主が `shutdown` を呼ぶ可能性があります。`shutdown` は部分初期化状態を安全に処理する必要があります。

### `maa_backend_shutdown`

- 引数：なし。
- 戻り値：なし。
- すべてのセッション、リクエスト、モデル、スレッド、ランタイムを解放します。`init` 失敗後にも呼べる必要があり、重複呼び出しも安全でなければなりません。
- `shutdown` 内で宿主コールバックを呼んだり、宿主ロックを待ったりしてはなりません。

## デバイス関数

### `maa_backend_devices`

- `out_devices`：呼び出し側提供の構造体。関数はまずゼロ化してから埋めます。
- `count`：有効件数。`0`〜`MAA_BACKEND_MAX_DEVICES`。
- 各デバイス ID は `probe`、`device_info`、`lock_*`、`session_create` で再び受け入れられる必要があります。
- 戻り値：`MAA_BACKEND_OK` または `MAA_BACKEND_ERR_INVALID_ARG`。空リストは成功を返せますが、フォールバックは宿主が決定します。

### `maa_backend_probe`

- `device_id_utf8`：`devices` の ID。空不可。
- `model_path_utf8`：probe モデルパス。空不可。起動を妨げないよう小さなモデルを推奨。
- 戻り値：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_PROBE_FAILED`、`MAA_BACKEND_ERR_DEVICE_DISABLED`、`MAA_BACKEND_ERR_INVALID_ARG`。
- 実際にコンパイル/推論を 1 回実行する必要があり、ファイル存在確認だけでは不十分です。宿主は CPU と NPU を並行 probe する可能性があるため、グローバルな直列ロックに依存してはなりません。

### `maa_backend_device_info`

- `out_info`：呼び出し側提供の構造体。まずゼロ化。
- `name`、`driver_version`、`available` を埋め、`reserved` は `0`。
- 戻り値：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_NOT_SUPPORTED`、`MAA_BACKEND_ERR_INVALID_ARG`。
- `device_info` 機能を宣言しない場合、宿主は呼ぶべきではありませんが、シンボルは必須です。

### `maa_backend_device_unavailable`

- `0` は利用可能、非ゼロは無効。
- ブレーカーはプロセス内状態で、ディスクへ永続化したりプロセス間共有してはなりません。プロセス再起動でリセットされます。
- 例外を投げてはなりません。判断できない場合は保守的に非ゼロを返します。

### `maa_backend_mark_device_unavailable`

- `reason_utf8` はログ用で空でも構いません。
- 現在のプロセスのデバイスだけをマークし、永続化してはなりません。
- プロセスを終了したり、実行中のセッションを強制解放したりしてはなりません。フォールバックは宿主が決定します。

## ロック関数

### `maa_backend_lock_acquire`

- `timeout_ms`：`0` はバックエンド既定、非ゼロはミリ秒。
- 戻り値：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_LOCK_TIMEOUT`、`MAA_BACKEND_ERR_DEVICE_DISABLED`、`MAA_BACKEND_ERR_NOT_SUPPORTED`、`MAA_BACKEND_ERR_INVALID_ARG`。
- 独占不要のバックエンドは直ちに `MAA_BACKEND_OK` を返せます。
- acquire と release は同一スレッドで対にします。スレッド束縛ミューテックスを別スレッドで解放してはなりません。

### `maa_backend_lock_release`

- `lock_acquire` で取得したデバイスロックを解放します。
- 未保持時も安全に戻り、例外を投げてはなりません。
- 独占ロック非対応のバックエンドは no-op にします。

## セッション関数

### `maa_backend_session_create`

引数：

- `model_path_utf8`：モデルパス。空不可。形式はバックエンドが解釈します。
- `device_id_utf8`：`devices` のデバイス ID。
- `cache_subdir_utf8`：任意のキャッシュサブディレクトリ。絶対パスと traversal を拒否する必要があります。
- `input_shape` / `rank`：入力形状。正数は固定次元、`0` は動的次元、`rank` は `0` より大きい必要があります。
- `out_handle`：出力ハンドル。失敗時は `0`。
- `exec_device_buf` / `exec_device_cap`：任意の実デバイス概要バッファ（`CPU`、`NPU` など）。容量不足なら切り詰め。
- `err_buf` / `err_cap`：任意のエラーバッファ。

戻り値：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_COMPILE_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`、`MAA_BACKEND_ERR_DEVICE_DISABLED`、`MAA_BACKEND_ERR_LOCK_TIMEOUT`。

作成失敗時に半初期化セッションを残してはなりません。動的 shape 対応は `MAA_BACKEND_CAP_DYNAMIC_BATCH` と一致する必要があります。

### `maa_backend_session_infer`

引数：

- `handle`：非ゼロのセッションハンドル。
- `input`：入力テンソルビュー。`data` と `shape` は null 不可、`rank` は `0` より大きい必要があります。
- `output`：呼び出し側がゼロ初期化した出力バッファ。バックエンドは既存 `data` を再利用しても再確保しても構いません。
- `caller_holds_lock`：非ゼロなら呼び出し側がデバイスロックを保持済みで、バックエンドは内部ロックを省略。ゼロならバックエンドが自身の戦略で取得。
- `err_buf` / `err_cap`：任意のエラーバッファ。

戻り値：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_INFER_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`、`MAA_BACKEND_ERR_DEVICE_DISABLED`、`MAA_BACKEND_ERR_LOCK_TIMEOUT`。

制約：

- `element_count` は `shape` の積と一致する必要があります。検証して不一致なら `MAA_BACKEND_ERR_INVALID_ARG`。
- 出力 rank が `8` を超える場合は `MAA_BACKEND_ERR_INFER_FAILED` を返し、`shape` の境界外へ書いてはなりません。
- 再確保は新バッファの確保成功後に旧 `data` を解放します。失敗時も旧バッファを安全に解放できる必要があります。
- 同一ハンドルの infer はバックエンドが直列化します。異なるハンドルは並行可能です。出力バッファを並行呼び出し間で共有してはなりません。

### `maa_backend_output_free`

- `NULL` とゼロ初期化構造を受け入れます。
- バックエンド所有の `data` を解放し、`data`、`element_count`、`capacity`、`rank` をクリアします。
- 繰り返し呼び出し可能。呼び出し側所有の入力メモリを解放してはなりません。
- 例外を投げてはなりません。

### `maa_backend_session_release`

- `handle`：`0` または既に無効なハンドルは安全に戻ります。
- `abandon_if_exclusive`：非ゼロはデバイスハングの可能性があり、待機を放棄してセッションを解放します。通常は `0`。
- 解放後ハンドルは無効です。`shutdown` 後にアクセスしてはなりません。
- 例外を投げてはなりません。

### `maa_backend_session_input_shape` / `maa_backend_session_metadata`

`MAA_BACKEND_CAP_MODEL_INTROSPECTION` を宣言する場合に必須のオプションエクスポートです。解決済みの入力形状（動的次元は `0`）とモデルのカスタムメタデータ UTF-8 JSON 文字列（終端 `\0` を含む）を取得します。出力ポインタが `NULL` または容量不足の場合は必要数を書き戻し `MAA_BACKEND_ERR_BUFFER_TOO_SMALL` を返します。

## エラーバッファ

`err_buf` / `err_cap` は呼び出し側提供の UTF-8 バッファです：

- `err_buf == NULL` または `err_cap == 0` なら状態コードだけ返します。
- 容量がある場合は `err_cap - 1` に切り詰め、終端 `\0` を書きます。
- 秘密鍵、token、完全なユーザーパス、その他の機密情報を書いてはなりません。
- エラーテキストはログと診断用であり、呼び出し側は固定文言を解析してはなりません。

## スレッドモデル

| 操作 | スレッド制約 |
| --- | --- |
| アイデンティティ関数 | 任意スレッド。`init` に依存しない |
| `init` / `shutdown` | 宿主が直列化。拡張は並行実行しない |
| `devices` / `probe` / `device_info` | `init` 後。異なるスレッドから並行呼び出し可能 |
| `lock_acquire` / `lock_release` | 同一デバイス、同一スレッドで対 |
| `session_create` / `session_release` | 宿主が直列化。同一ハンドルの infer と重ならない |
| `session_infer` | ハンドル単位で直列。異なるハンドルは並行可能 |
| `output_free` | 同一出力バッファの infer と重ならない |

拡張がスレッドプールを使う場合、`shutdown` で join するか安全に detach してください。ライブラリのアンロード後にバックグラウンドスレッドがグローバル状態へアクセスしてはなりません。

## バージョンとレイアウト

- `MAA_BACKEND_ABI_VERSION` はプロトコルバージョンであり、拡張パッケージのバージョンではありません。
- 構造体のフィールド順、型幅、配列容量、関数シグネチャは固定です。`#pragma pack` でレイアウトを変えてはなりません。
- ABI 構造体に `bool`、`std::string`、`std::vector`、参照、C++ オブジェクトを使ってはなりません。
- 必須エクスポート集合は 16 個で固定です。1 つでも欠けるとロード失敗します。旧関数の意味を変えないエクスポート追加でも ABI バージョンの検討が必要です。
- `library`、`preload`、manifest フィールドはローダーが検証します。manifest にない暗黙ファイルへ依存してはなりません。

## OpenVINO 参照実装

`MaaOpenVino` は現在の参照実装で、`MaaBackendApi.h` で定義された汎用 C ABI を直接実装します。拡張は 16 個の必須 `maa_backend_*` シンボルに加え、`model_introspection` 用の 2 個のシンボルをエクスポートします。ホスト側のデバイス列挙、NPU probe、ロック、セッション呼び出しは本ページの汎用契約に従います。

## 適合性チェック

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <拡張ディレクトリ> --device CPU
```

チェッカーは manifest、パス安全、16 個のエクスポート、機能ビット、`init`、デバイス列挙、`device_info`、任意の probe を対象とし、セッション推論は対象外です。セッション推論は接続ガイドのテスト手順で別途検証してください。

## 実装チェックリスト

- [ ] 16 個のシグネチャがヘッダーと逐語一致する。
- [ ] すべてのエクスポートが `extern "C"` 内で、Windows/Linux の可視性がある。
- [ ] アイデンティティ、機能、manifest が一致する。
- [ ] すべての失敗経路が正しい状態コードを返し、任意のエラーバッファを書く。
- [ ] すべてのエクスポートに例外境界がある。
- [ ] 入力ビューを保持せず、出力所有権が明確である。
- [ ] 出力 rank、shape、capacity が境界内である。
- [ ] ロックとスレッド規則が宿主の並行呼び出しを満たす。
- [ ] `shutdown` 後にバックグラウンドスレッドや dangling ハンドルがない。
- [ ] プロトコル、セッション、負例テストに合格する。
