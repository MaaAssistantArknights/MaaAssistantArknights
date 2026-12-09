---
order: 12
icon: mdi:code-braces
---

# 推理後端 ABI 介面參考（實驗性）

本頁是 `MaaBackendApi.h` 的規範性說明，面向實作通用推理後端擴充的開發者。程式碼中的標頭是最終事實來源；本頁與標頭衝突時以標頭為準。接入步驟、manifest 與封裝流程見[推理後端接入指南](./inference-backend-integration-guide.md)，協定摘要見[推理後端協定](./inference-backend-protocol.md)。

::: warning  
目前 ABI 版本為 `1`。結構體佈局、函式簽章、必要匯出集合或呼叫語意發生不相容變化時，必須提升 `MAA_BACKEND_ABI_VERSION`；不得讓宿主按舊佈局讀取新函式庫。  
:::

## 標頭與匯出巨集

擴充原始檔先定義匯出巨集，再包含標頭：

```c
#define MAA_BACKEND_EXPORTS
#include "MaaBackendApi.h"
```

`MaaBackendApi.h` 在 Windows 下把 `MAA_BACKEND_API` 展開為 `__declspec(dllexport)`，在 Linux 下展開為 `__attribute__((visibility("default")))`。所有匯出必須放在 `extern "C"` 區塊內；C++ 實作檔還需要包含自己的執行環境標頭，但不能把 C++ 型別放進 ABI 簽章。

## 常數

| 名稱 | 值 | 說明 |
| --- | --- | --- |
| `MAA_BACKEND_ABI_VERSION` | `1u` | 通用 ABI 版本 |
| `MAA_BACKEND_DEVICE_NAME_CAP` | `128` | 裝置名稱字元容量 |
| `MAA_BACKEND_DEVICE_ID_CAP` | `64` | 裝置 ID 字元容量 |
| `MAA_BACKEND_MAX_DEVICES` | `16` | 裝置清單最大條目數 |
| `MAA_BACKEND_MAX_OUTPUT_RANK` | `8` | 輸出 shape 最大 rank |

`MAA_BACKEND_DEVICE_NAME_CAP` 與 `MAA_BACKEND_DEVICE_ID_CAP` 都包含結尾 `\0`；寫入時必須留出該位元組。

## 基礎型別

### `MaaBackendCapabilities`

`uint64_t` 位圖，目前定義：

| 巨集 | 位 | 含義 |
| --- | --- | --- |
| `MAA_BACKEND_CAP_ONNX` | `1 << 0` | ONNX 模型工作階段 |
| `MAA_BACKEND_CAP_OCR_DET` | `1 << 1` | OCR 偵測 |
| `MAA_BACKEND_CAP_OCR_REC` | `1 << 2` | OCR 辨識 |
| `MAA_BACKEND_CAP_DYNAMIC_BATCH` | `1 << 3` | 動態 batch / 動態維度 |
| `MAA_BACKEND_CAP_DEVICE_INFO` | `1 << 4` | 裝置資訊查詢 |
| `MAA_BACKEND_CAP_EXCLUSIVE_LOCK` | `1 << 5` | 裝置獨佔鎖 |
| `MAA_BACKEND_CAP_MODEL_INTROSPECTION` | `1 << 6` | 模型輸入形狀自動推斷與中繼資料查詢 |

能力位必須與 manifest 的 `capabilities` 陣列完全一致；不一致時載入器拒絕載入。

### `MaaBackendStatus`

| 值 | 名稱 | 語意 |
| --- | --- | --- |
| `0` | `MAA_BACKEND_OK` | 成功 |
| `1` | `MAA_BACKEND_ERR_INVALID_ARG` | 參數為空、ID 非法、shape 非法等 |
| `2` | `MAA_BACKEND_ERR_LOCK_TIMEOUT` | 等待裝置鎖逾時 |
| `3` | `MAA_BACKEND_ERR_COMPILE_FAILED` | 模型讀取、編譯或工作階段建立失敗 |
| `4` | `MAA_BACKEND_ERR_INFER_FAILED` | 推理執行失敗 |
| `5` | `MAA_BACKEND_ERR_DEVICE_DISABLED` | 裝置已被熔斷 |
| `6` | `MAA_BACKEND_ERR_NOT_SUPPORTED` | 不支援該裝置或能力 |
| `7` | `MAA_BACKEND_ERR_INIT_FAILED` | 執行環境初始化失敗 |
| `8` | `MAA_BACKEND_ERR_BUFFER_TOO_SMALL` | 輸出/診斷緩衝容量不足，保留狀態 |
| `9` | `MAA_BACKEND_ERR_PROBE_FAILED` | 探測失敗 |

狀態碼是跨語言契約，不要增加未定義數值。新增狀態屬於 ABI 變更，必須同步標頭與宿主映射。

### `MaaBackendSessionHandle`

`uint64_t` 不透明句柄。`0` 表示無效；後端可以自行分配非零句柄，但必須在 `session_release` 後失效。句柄不是指標，呼叫方不得解引用。

### `MaaBackendTensorView`

| 欄位 | 型別 | 說明 |
| --- | --- | --- |
| `data` | `const float*` | 輸入資料，呼叫方擁有 |
| `element_count` | `size_t` | 元素總數 |
| `shape` | `const int64_t*` | 維度陣列，呼叫方擁有 |
| `rank` | `size_t` | 維度數，必須大於 `0` |

後端只能在本次 `session_infer` 呼叫期間讀取；不得保存指標供後續呼叫使用。

### `MaaBackendOutputBuffer`

| 欄位 | 型別 | 說明 |
| --- | --- | --- |
| `data` | `float*` | 輸出資料，後端配置並擁有 |
| `element_count` | `size_t` | 實際輸出元素數 |
| `capacity` | `size_t` | 已配置容量，元素數 |
| `shape` | `int64_t[8]` | 輸出維度 |
| `rank` | `size_t` | 輸出維度數，必須小於等於 `8` |

呼叫方必須先把整個結構歸零。後端在 `capacity` 不足時重新配置，但必須先成功配置再釋放舊指標；不得讓 `bad_alloc` 留下懸空指標。呼叫方只透過 `maa_backend_output_free()` 釋放。

### `MaaBackendDeviceInfo`

| 欄位 | 型別 | 說明 |
| --- | --- | --- |
| `name` | `char[128]` | 裝置顯示名稱，UTF-8，含結尾 `\0` |
| `driver_version` | `uint32_t` | 驅動版本數值，未知填 `0` |
| `available` | `int32_t` | 非零表示目前可用 |
| `reserved` | `int32_t` | 保留，填 `0` |

### `MaaBackendDeviceList`

| 欄位 | 型別 | 說明 |
| --- | --- | --- |
| `device_ids` | `char[16][64]` | 裝置 ID 陣列，每個含結尾 `\0` |
| `count` | `size_t` | 有效條目數，不得超過 `16` |

## 匯出函式簽章

以下是 v1 的完整簽章，必須逐字匹配；參數名僅用於說明。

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

/* 選用匯出：僅於宣告 MAA_BACKEND_CAP_MODEL_INTROSPECTION 時要求 */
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

## 身分函式

### `maa_backend_abi_version`

- 參數：無。
- 回傳：編譯期常數 `MAA_BACKEND_ABI_VERSION`。
- 呼叫時機：載入時、`init` 前後任意執行緒。
- 限制：不得讀取設定或動態函式庫狀態。

### `maa_backend_id`

- 參數：無。
- 回傳：靜態字串，行程生命週期內有效。
- 限制：必須與 manifest `backend_id` 和宿主期望 ID 完全一致；只允許 `[A-Za-z0-9_-]`，長度 1 到 64。
- 失敗：無狀態碼；回傳空指標或非法 ID 會被載入器拒絕。

### `maa_backend_capabilities`

- 參數：無。
- 回傳：能力位圖。
- 限制：必須與 manifest `capabilities` 完全一致；不能把未實作的能力宣告為可用。
- 呼叫時機：載入時、`init` 前後任意執行緒。

## 生命週期函式

### `maa_backend_init`

參數：

- `cache_root_utf8`：宿主提供的可寫快取根目錄，不能為空。後端可以在其下建立自己的子目錄。
- `backend_config_utf8`：選用後端設定路徑，UTF-8；為空時使用預設設定。
- `err_buf` / `err_cap`：選用診斷緩衝。

回傳：`MAA_BACKEND_OK` 或 `MAA_BACKEND_ERR_INIT_FAILED` / `MAA_BACKEND_ERR_INVALID_ARG`。

限制：

- 宿主在載入成功後呼叫一次；擴充必須完成執行環境初始化才能讓後續裝置/工作階段函式可用。
- 部分初始化失敗時必須回滾已建立的執行環境與執行緒，不得留下背景執行緒。
- `init` 失敗後宿主可能呼叫 `shutdown`；`shutdown` 必須能安全處理部分初始化狀態。

### `maa_backend_shutdown`

- 參數：無。
- 回傳：無。
- 限制：釋放所有工作階段、請求、模型、執行緒與執行環境；可由宿主在 `init` 失敗後呼叫；重複呼叫應安全。
- 不得在 `shutdown` 內呼叫宿主回呼或等待宿主鎖。

## 裝置函式

### `maa_backend_devices`

- `out_devices`：呼叫方提供的結構，函式必須先歸零再填充。
- `count`：有效條目數，`0` 到 `MAA_BACKEND_MAX_DEVICES`。
- 裝置 ID 必須能再次傳給 `probe`、`device_info`、`lock_*` 與 `session_create`。
- 回傳 `MAA_BACKEND_OK` 或 `MAA_BACKEND_ERR_INVALID_ARG`；裝置清單可以為空，但空清單應回傳成功並由宿主決定回退。

### `maa_backend_probe`

- `device_id_utf8`：來自 `devices` 的 ID，不能為空。
- `model_path_utf8`：探測模型路徑，不能為空；建議使用小模型，避免啟動阻塞。
- 回傳：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_PROBE_FAILED`、`MAA_BACKEND_ERR_DEVICE_DISABLED` 或 `MAA_BACKEND_ERR_INVALID_ARG`。
- 限制：必須真實建立/執行一次推理，不能只檢查檔案存在；可能被宿主平行呼叫，不能依賴全域序列狀態。

### `maa_backend_device_info`

- `out_info`：呼叫方提供的結構，函式必須先歸零。
- 必須填充 `name`、`driver_version`、`available`；`reserved` 置 `0`。
- 回傳 `MAA_BACKEND_OK`、`MAA_BACKEND_ERR_NOT_SUPPORTED` 或 `MAA_BACKEND_ERR_INVALID_ARG`。
- 未宣告 `device_info` 能力時宿主不應呼叫；但符號仍必須匯出。

### `maa_backend_device_unavailable`

- 回傳 `0` 表示可用，非零表示已熔斷。
- 熔斷標記是行程內狀態，不得寫入磁碟或跨行程共享；行程重啟後重置。
- 該函式不得拋例外；無法判斷時回傳非零保守值。

### `maa_backend_mark_device_unavailable`

- `reason_utf8` 僅用於記錄，可為空。
- 只標記目前行程內的裝置；不要持久化。
- 不得終止行程或強制釋放正在推理的工作階段；由宿主決定後續回退。

## 鎖函式

### `maa_backend_lock_acquire`

- `timeout_ms`：`0` 表示後端預設逾時；非零為毫秒。
- 回傳 `MAA_BACKEND_OK`、`MAA_BACKEND_ERR_LOCK_TIMEOUT`、`MAA_BACKEND_ERR_DEVICE_DISABLED`、`MAA_BACKEND_ERR_NOT_SUPPORTED` 或 `MAA_BACKEND_ERR_INVALID_ARG`。
- 不需要獨佔的裝置可以直接回傳 `MAA_BACKEND_OK`。
- 鎖必須與 `lock_release` 成對，並在同一執行緒呼叫；後端使用執行緒綁定鎖時不得跨執行緒釋放。

### `maa_backend_lock_release`

- 釋放 `lock_acquire` 取得的裝置鎖。
- 未持有鎖時應安全返回；不得拋出例外。
- 不支援獨佔鎖的後端應為空實作。

## 工作階段函式

### `maa_backend_session_create`

參數：

- `model_path_utf8`：模型路徑，不能為空；格式由後端解釋。
- `device_id_utf8`：來自 `devices` 的裝置 ID。
- `cache_subdir_utf8`：選用快取子目錄；後端必須拒絕絕對路徑或路徑穿越。
- `input_shape` / `rank`：輸入形狀；正數為固定維度，`0` 為動態維度，`rank` 必須大於 `0`。
- `out_handle`：輸出句柄；失敗時必須置 `0`。
- `exec_device_buf` / `exec_device_cap`：選用實際裝置摘要緩衝，例如 `CPU`、`NPU`；容量不足時截斷。
- `err_buf` / `err_cap`：選用錯誤緩衝。

回傳：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_COMPILE_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`、`MAA_BACKEND_ERR_DEVICE_DISABLED` 或 `MAA_BACKEND_ERR_LOCK_TIMEOUT`。

限制：建立失敗不得留下半初始化工作階段；動態 shape 能力必須與 `MAA_BACKEND_CAP_DYNAMIC_BATCH` 一致。

### `maa_backend_session_infer`

參數：

- `handle`：非零工作階段句柄。
- `input`：輸入張量視圖；`data`、`shape` 不能為空，`rank` 大於 `0`。
- `output`：呼叫方零初始化的輸出緩衝；後端可以重用既有 `data` 或重新配置。
- `caller_holds_lock`：非零表示呼叫方已持有裝置鎖，後端跳過內部鎖；零表示後端按自身策略取得鎖。
- `err_buf` / `err_cap`：選用錯誤緩衝。

回傳：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_INFER_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`、`MAA_BACKEND_ERR_DEVICE_DISABLED` 或 `MAA_BACKEND_ERR_LOCK_TIMEOUT`。

限制：

- 輸入 `element_count` 必須與 `shape` 乘積一致；後端應驗證，不一致回傳 `MAA_BACKEND_ERR_INVALID_ARG`。
- 輸出 rank 超過 `8` 回傳 `MAA_BACKEND_ERR_INFER_FAILED`，不得越界寫 `shape`。
- 擴容必須先成功配置再釋放舊 `data`；失敗時舊緩衝仍可被呼叫方安全釋放。
- 同一句柄的 infer 由後端序列化；不同句柄可以平行。輸出緩衝不能跨並行呼叫共享。

### `maa_backend_output_free`

- 接受 `NULL` 或零初始化結構。
- 釋放後端配置的 `data`，然後把 `data`、`element_count`、`capacity`、`rank` 歸零。
- 可重複呼叫；不得釋放呼叫方擁有的輸入記憶體。
- 不得拋出例外。

### `maa_backend_session_release`

- `handle`：`0` 或已失效句柄應安全返回。
- `abandon_if_exclusive`：非零表示裝置可能掛死，後端應放棄等待並釋放工作階段；一般路徑傳 `0`。
- 釋放後句柄失效；不得在 `shutdown` 後再次存取。
- 不得拋出例外。

### `maa_backend_session_input_shape` / `maa_backend_session_metadata`

僅於宣告 `MAA_BACKEND_CAP_MODEL_INTROSPECTION` 時要求匯出，分別回傳工作階段解析後的輸入形狀（動態維度記為 `0`）與模型自訂中繼資料 UTF-8 JSON 物件（含結尾 `\0`）；傳入空指標或緩衝區不足時寫回所需大小並回傳 `MAA_BACKEND_ERR_BUFFER_TOO_SMALL`。

## 錯誤緩衝

`err_buf` / `err_cap` 是呼叫方提供的 UTF-8 緩衝：

- `err_buf == NULL` 或 `err_cap == 0` 時只回傳狀態碼。
- 有容量時必須截斷到 `err_cap - 1` 並寫入結尾 `\0`。
- 不得寫入密鑰、token、完整使用者路徑或其他敏感資訊。
- 錯誤文字只用於記錄與診斷，呼叫方不得依賴固定措辭。

## 執行緒模型

| 操作 | 執行緒限制 |
| --- | --- |
| 身分函式 | 任意執行緒；不依賴 `init` |
| `init` / `shutdown` | 宿主序列呼叫；擴充不得並行執行 |
| `devices` / `probe` / `device_info` | `init` 後呼叫；可被不同執行緒並行呼叫 |
| `lock_acquire` / `lock_release` | 同一裝置、同一執行緒成對呼叫 |
| `session_create` / `session_release` | 宿主序列呼叫；不得與同一句柄的 infer 並行 |
| `session_infer` | 同一句柄序列；不同句柄可並行 |
| `output_free` | 不與同一輸出緩衝的 infer 並行 |

擴充內部若使用執行緒池，必須在 `shutdown` 中 join 或安全 detach；不得讓背景執行緒在函式庫卸載後存取全域狀態。

## 版本與佈局

- `MAA_BACKEND_ABI_VERSION` 是協定版本，不是擴充包版本。
- 結構體欄位順序、型別寬度、陣列容量與函式簽章都固定；不得使用 `#pragma pack` 改變佈局。
- 不得在 ABI 結構中使用 `bool`、`std::string`、`std::vector`、參考或 C++ 物件。
- 必要匯出集合固定為 16 個；缺少任一符號載入失敗。新增匯出不改變舊函式語意時，仍應評估是否需要新 ABI 版本。
- `library`、`preload` 與 manifest 欄位規則由載入器驗證；擴充不能依賴未寫入 manifest 的隱含檔案。

## OpenVINO 參考實作

`MaaOpenVino` 是目前參考實作，直接實作 `MaaBackendApi.h` 定義的通用 C ABI。擴充匯出 16 個必要 `maa_backend_*` 符號以及 `model_introspection` 對應的 2 個選用符號。宿主側的裝置列舉、NPU 探測、鎖定與工作階段呼叫皆依本頁的通用契約。

## 一致性檢查

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <擴充目錄> --device CPU
```

檢查器覆蓋 manifest、路徑安全、16 個匯出、能力位、`init`、裝置列舉、`device_info` 與選用 probe；不覆蓋工作階段推理。工作階段推理需要按接入指南中的測試步驟單獨驗證。

## 實作檢查清單

- [ ] 16 個函式簽章與標頭逐字一致。
- [ ] 所有匯出都在 `extern "C"` 內，Windows/Linux 符號可見。
- [ ] 身分、能力、manifest 三者一致。
- [ ] 所有失敗路徑回傳正確狀態碼並寫入選用錯誤緩衝。
- [ ] 所有匯出都有例外邊界。
- [ ] 輸入視圖不被保存，輸出緩衝所有權清晰。
- [ ] 輸出 rank、shape、capacity 不越界。
- [ ] 鎖與執行緒規則滿足宿主並行呼叫。
- [ ] `shutdown` 後沒有背景執行緒或懸空句柄。
- [ ] 通過協定檢查、工作階段測試與負例測試。
