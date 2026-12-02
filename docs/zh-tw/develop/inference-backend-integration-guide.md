---
order: 11
icon: mdi:book-open-variant
---

# 推理後端接入指南（實驗性）

本指南面向要新增原生推理後端的開發者，說明如何在不把引擎相依帶進 MAA 主套件的前提下，實作 `MaaBackendApi.h` 定義的通用 C ABI、封裝擴充並通過協定檢查。介面逐項說明見[推理後端 ABI 介面參考](./inference-backend-abi-reference.md)，協定約束見[推理後端協定](./inference-backend-protocol.md)。

::: tip  
通用 ABI 目前版本為 `1`，仍屬實驗性介面。新增後端應直接實作 `MaaBackendApi.h` 定義的通用 C ABI；OpenVINO 擴充只匯出通用符號。  
:::

## 適用對象

- 已有原生推理執行環境，希望以獨立擴充形式接入 MAA 的開發者。
- 需要在不修改 MAA 主套件、不引入引擎動態函式庫相依的情況下替換 CPU / NPU / GPU 推理實作。
- 目前測試目標為 Windows x64 與 Linux x64；載入器也辨識 `arm64`，但 ARM64 不在目前支援承諾範圍內。

主程式只負責載入擴充、列舉裝置與排程工作階段；模型格式、執行提供者、裝置選擇、快取目錄與執行環境相依都由後端自行決定。

## 目前接入點

通用載入器 `BackendPlugin` 已能依 manifest 載入任何符合 ABI 的原生函式庫，但目前分支只有 OpenVINO 的宿主入口 `OpenVinoPlugin` 呼叫它。新增後端的 ABI 與擴充包可以先獨立開發與驗證；若要讓主程式在設定頁或任務鏈中自動選擇新後端，還需要宿主側註冊表、GUI 列舉與設定遷移的配套改動，這些不是單一擴充函式庫能完成的工作。

不要假設把目錄命名為 `extensions/<backend_id>` 就會被目前主程式自動發現。接入前先確認宿主側已有對應入口，或把宿主改動一併提交。

## 擴充目錄

建議的擴充目錄結構：

```text
extensions/
└── example/
    ├── manifest.json
    ├── MaaExampleBackend.dll
    ├── example_runtime.dll
    └── plugins.xml          # 選用，後端私有設定
```

Linux 對應把 `.dll` 換成 `.so`。`manifest.json`、主函式庫與 `preload` 中列出的檔案都必須位於同一目錄；`library` 與 `preload` 只寫裸檔名，不允許路徑分隔符、磁碟機代號或 `..`。

## manifest v1

manifest 是載入器識別後端的唯一入口。最小範例：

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

欄位規則：

| 欄位 | 必填 | 說明 |
| --- | --- | --- |
| `backend_id` | 是 | `[A-Za-z0-9_-]` 組成、長度 1 到 64 的穩定識別碼；必須與 `maa_backend_id()` 一致 |
| `library` | 是 | 主函式庫裸檔名，Windows 為 `.dll`，Linux 為 `.so` |
| `backend_abi_version` | 是 | 必須等於 `MAA_BACKEND_ABI_VERSION`，目前為 `1` |
| `capabilities` | 是 | 能力名稱陣列，必須與 `maa_backend_capabilities()` 完全一致 |
| `schema_version` | 否 | 清單結構版本；填寫時必須為 `1` |
| `arch` | 否 | `x64` 或 `arm64`；填寫時必須與宿主一致 |
| `runtime_version` | 否 | 執行環境版本文字，僅供記錄 |
| `preload` | 否 | 主函式庫載入前依序預載的裸檔名 |

能力名稱與位值：

| 名稱 | 位值 | 含義 |
| --- | --- | --- |
| `onnx` | `1 << 0` | 支援 ONNX 模型工作階段 |
| `ocr_det` | `1 << 1` | 支援 OCR 偵測模型 |
| `ocr_rec` | `1 << 2` | 支援 OCR 辨識模型 |
| `dynamic_batch` | `1 << 3` | 支援動態 batch 或動態輸入維度 |
| `device_info` | `1 << 4` | 支援裝置資訊查詢 |
| `exclusive_lock` | `1 << 5` | 裝置需要獨佔鎖 |
| `model_introspection` | `1 << 6` | 支援自動推斷輸入形狀與讀取模型中繼資料（需同時匯出 `maa_backend_session_input_shape` 與 `maa_backend_session_metadata`） |

只宣告真實具備的能力。manifest 中的能力與執行環境回傳值不一致時，載入器會拒絕載入；這比在執行環境中猜測能力更安全。

## 實作 16 個匯出

所有後端都必須匯出以下 16 個 C 符號。函式簽章、參數與回傳值以 `MaaBackendApi.h` 為準，參考文件逐項展開。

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

實作要點：

- 用 `extern "C"` 匯出，避免 C++ 名稱修飾；Linux 下確保符號可見性為預設。
- 每個可能失敗的函式回傳 `MaaBackendStatus`；`void` 函式在內部捕捉例外後直接返回。
- 任何 C++ 例外都不得穿過 ABI 邊界；`std::string`、`std::vector` 等只能作為實作內部型別。
- `maa_backend_id()` 回傳行程生命週期內有效的靜態字串；不要在每次呼叫時建構臨時 `std::string`。
- `maa_backend_abi_version()` 回傳編譯期常數，不能依賴執行環境設定。
- 所有裝置 ID、模型路徑、快取目錄與錯誤文字均為 UTF-8 C 字串。

## 建置與符號

建議在獨立的 CMake target 中建置，並把通用標頭目錄加入 include path：

```cmake
add_library(MaaExampleBackend SHARED
    MaaExampleBackend.cpp
)

target_compile_definitions(MaaExampleBackend PRIVATE MAA_BACKEND_EXPORTS)
target_include_directories(MaaExampleBackend PRIVATE
    ${CMAKE_SOURCE_DIR}/src/MaaBackendApi/include
)
```

`MAA_BACKEND_EXPORTS` 會讓 `MaaBackendApi.h` 在 Windows 下使用 `__declspec(dllexport)`。不要在擴充內連結 `MaaCore`；通用 ABI 是純 C 契約，擴充只需要標準 C/C++ 執行環境與它自己的推理執行環境。

建置後至少檢查一次匯出表：

```powershell
dumpbin /exports build\bin\RelWithDebInfo\extensions\example\MaaExampleBackend.dll
```

Linux 可用：

```bash
nm -D --defined-only libMaaExampleBackend.so
```

確認 16 個 `maa_backend_*` 都存在，且沒有因為缺少 `extern "C"` 而被名稱修飾。

## 生命週期與呼叫順序

1. 載入器讀取 manifest，驗證欄位、路徑、架構與 preload 清單。
2. 載入器依序預載 `preload`，再載入主函式庫。
3. 載入器解析全部 16 個符號，並複核 ABI 版本、`backend_id` 與能力位。
4. 宿主在載入成功後呼叫一次 `maa_backend_init()`；擴充在這裡初始化執行環境、讀取 `backend_config_utf8`、準備裝置清單。
5. 裝置列舉、裝置資訊、probe、鎖與工作階段操作只在 `init` 成功後呼叫。
6. 宿主停止後端時呼叫一次 `maa_backend_shutdown()`；擴充釋放工作階段、執行環境與快取句柄。

`init` 的 `cache_root_utf8` 為宿主提供的可寫快取根目錄，不使用磁碟快取時可為 `NULL` 或空；`backend_config_utf8` 可為空，表示使用後端預設設定。擴充應在自己的子目錄下組織快取，不要寫到主程式安裝根目錄。

目前通用載入器本身不呼叫 `init`；OpenVINO 參考實作由 `OpenVinoPlugin` 在載入成功後呼叫。接入新後端時，宿主入口必須明確完成這一步，否則後續裝置操作會失敗。

## 裝置與探測

`maa_backend_devices()` 回傳固定容量 `MaaBackendDeviceList`，最多 `MAA_BACKEND_MAX_DEVICES` 個裝置；每個 ID 佔 64 位元組容量（含結尾 `\0`），有效字元最多 63 個。回傳的裝置 ID 必須能再次傳給 `probe`、`device_info`、鎖操作與 `session_create`。

`maa_backend_probe()` 用小模型驗證裝置是否真的可推理；不要只檢查驅動檔案存在。探測失敗回傳 `MAA_BACKEND_ERR_PROBE_FAILED`，裝置被熔斷時回傳 `MAA_BACKEND_ERR_DEVICE_DISABLED`。宿主可能平行探測 CPU / NPU，因此 probe 不應持有全域序列鎖。

`maa_backend_device_info()` 填充 `MaaBackendDeviceInfo`，其中 `name`、`driver_version` 與 `available` 用於診斷；不支援資訊查詢的後端可以不宣告 `device_info` 能力，但函式仍必須匯出。

`maa_backend_mark_device_unavailable()` 是行程內熔斷標記，不得持久化到磁碟。硬體或驅動故障後由宿主或後端標記；`maa_backend_device_unavailable()` 回傳非零表示該裝置在本行程內不再使用。

## 工作階段與記憶體

`maa_backend_session_create()` 接收模型路徑、裝置 ID、選用快取子目錄與輸入形狀。`input_shape` 中正數表示固定維度，`0` 表示動態維度；若後端支援 `model_introspection`，傳入 `input_shape == NULL` 且 `rank == 0` 時應自動推斷模型原生輸入形狀。建立失敗時把 `*out_handle` 置為 `0`，不要留下半初始化句柄。

`maa_backend_session_infer()` 的輸入視圖由呼叫方擁有，後端只在該次呼叫期間讀取。`MaaBackendOutputBuffer` 必須由呼叫方零初始化；輸出 `data` 由後端配置並擁有，呼叫方只能透過 `maa_backend_output_free()` 釋放。

`maa_backend_output_free()` 必須接受空指標與零初始化結構，可重複呼叫；釋放後把 `data`、`element_count`、`capacity`、`rank` 清零。輸出 rank 超過 `MAA_BACKEND_MAX_OUTPUT_RANK` 時回傳失敗，不要越界寫 `shape`。

`maa_backend_session_infer()` 的 `caller_holds_lock` 非零表示呼叫方已經透過 `lock_acquire` 持有裝置鎖；後端應跳過內部鎖。獨佔裝置上的鎖必須由同一執行緒成對 acquire / release，避免執行緒綁定鎖在錯誤執行緒釋放。

`maa_backend_session_release()` 的 `abandon_if_exclusive` 非零表示裝置可能已經掛死，後端應放棄等待並釋放工作階段；一般路徑傳 `0`。

## 錯誤與回退

- 參數為空、ID 非法、shape 非法：`MAA_BACKEND_ERR_INVALID_ARG`。
- 裝置被熔斷：`MAA_BACKEND_ERR_DEVICE_DISABLED`。
- 鎖等待逾時：`MAA_BACKEND_ERR_LOCK_TIMEOUT`。
- 模型編譯/載入失敗：`MAA_BACKEND_ERR_COMPILE_FAILED`。
- 推理執行失敗：`MAA_BACKEND_ERR_INFER_FAILED`。
- 不支援的裝置或能力：`MAA_BACKEND_ERR_NOT_SUPPORTED`。
- 初始化失敗：`MAA_BACKEND_ERR_INIT_FAILED`。
- 探測失敗：`MAA_BACKEND_ERR_PROBE_FAILED`。

`err_buf` / `err_cap` 是選用的 UTF-8 診斷緩衝。實作應截斷到容量內並以 `\0` 結尾，不寫入密鑰、完整模型路徑或其他敏感資訊。錯誤文字面向記錄，不應被上層當作穩定 API 解析。

載入失敗、ABI 不符、能力不符或初始化失敗時，宿主應關閉擴充並回退到其他可用後端；擴充不得呼叫 `exit`、`abort` 或終止宿主行程。

## 封裝與發布

- 擴充包只包含 `manifest.json`、主函式庫、`preload` 檔案與必要的執行環境元件；不要包含 PDB、測試快取或開發機絕對路徑。
- 主套件更新時應保留 `extensions/` 目錄；擴充包不應覆蓋 `MaaCore.dll` / `libMaaCore.so`。
- Windows 與 Linux 分別封裝；檔案名稱、manifest `library` 與 `preload` 必須與目標平台一致。
- 擴充版本與 `MAA_BACKEND_ABI_VERSION` 獨立記錄；協定版本變化不等同於擴充包版本變化。
- 發布前在乾淨目錄解壓測試，不要只在開發建置樹內驗證。

## 驗證流程

先跑協定檢查：

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir build\bin\RelWithDebInfo\extensions\example --device CPU
```

成功輸出應類似：

```text
BACKEND_ABI_OK id=example abi=1 capabilities=0x11 devices=CPU selected=CPU
```

檢查器覆蓋 manifest、路徑安全、16 個匯出、能力位、init、裝置列舉與選用 probe；它不建立推理工作階段。工作階段路徑還需要自己的測試：

1. 用固定 shape 建立工作階段，確認 `out_handle` 非零。
2. 用已知輸入推理，確認 `element_count`、`rank`、`shape` 與模型輸出一致。
3. 重複呼叫 `output_free`，確認指標、容量與 rank 歸零。
4. 釋放工作階段，確認不會二次釋放或崩潰。
5. 用壞 manifest、缺少匯出、ABI 不符與能力位不符各做一次負例，確認宿主拒絕載入而不是崩潰。

最後在真實任務鏈中驗證裝置探測、CPU 回退、GPU/NPU 切換與擴充缺失情境。協定檢查通過不等於遊戲鏈路通過。

## 接入檢查清單

- [ ] `backend_id` 與 manifest、`maa_backend_id()` 一致；目錄名沿用 `backend_id` 僅作為封裝約定。
- [ ] 16 個匯出全部存在，且為未修飾的 C 符號。
- [ ] manifest 的 `capabilities` 與執行環境回傳值完全一致。
- [ ] `init` / `shutdown` 可處理部分初始化失敗，且不終止宿主。
- [ ] 裝置 ID 可被所有裝置函式與工作階段函式接受。
- [ ] 輸入視圖不在呼叫返回後被保存。
- [ ] 輸出緩衝由後端配置、由 `output_free` 釋放，零初始化可用。
- [ ] 例外不穿過 C ABI 邊界。
- [ ] 擴充包無 PDB、無絕對路徑、無主套件檔案。
- [ ] 協定檢查、工作階段測試、負例測試與真實任務鏈測試都有記錄。
