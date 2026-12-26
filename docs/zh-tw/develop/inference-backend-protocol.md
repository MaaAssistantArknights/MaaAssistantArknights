---
order: 10
icon: mdi:api
---

# 推理後端協定（實驗性）

本頁定義 MAA 主程式與原生推理後端擴充之間的最小協定。目前通用 ABI 版本為 `1`，適用於實作 `MaaBackendApi.h` 的 Windows / Linux x64 擴充。OpenVINO 擴充是目前參考實作，不是協定本身。

安裝和裝置選擇請見 [OpenVINO 加速後端](./openvino-acceleration.md)。

## 目標與邊界

協定處理四件事：

1. 主程式如何發現、驗證並載入後端擴充；
2. 擴充如何暴露裝置、探測能力並建立推理工作階段；
3. 輸入張量、輸出緩衝與獨佔裝置鎖由誰擁有；
4. 版本不符、裝置不可用或擴充載入失敗時如何安全回退。

協定不規定模型格式、具體推理引擎、GUI 文案或其他後端專用設定。後端可以使用自己的執行環境、驅動程式與快取目錄，但不得把專用相依帶進主套件。

## manifest v1

擴充目錄根部的 `manifest.json` 是唯一入口。範例：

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

必填欄位：

- `backend_id`：由 `[A-Za-z0-9_-]` 組成、長度 1 到 64 的穩定識別碼；主程式要求它與執行時 `maa_backend_id()` 一致。
- `library`：擴充 DLL / SO 的裸檔名，不得包含路徑分隔符或磁碟機代號。

  請使用平台對應的函式庫副檔名：Windows 為 `.dll`，Linux 為 `.so`。檔名必須是不含路徑的裸檔名。  

  OpenVINO 擴充套件使用以下平台檔名：Windows 為 `MaaOpenVino.dll`、`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`；Linux 為 `libMaaOpenVino.so`、`libopenvino.so*`、`libopenvino_onnx_frontend.so*`、`libopenvino_intel_cpu_plugin.so*`、`libopenvino_intel_npu_plugin.so*`、`libopenvino_intel_npu_compiler.so*`、`libtbb.so*`、`libtbbbind*.so*`。Linux manifest 的 `preload` 為空陣列，共用函式庫從擴充套件目錄解析。

Linux manifest 中，library 和 preload 欄位設定如下：

```json
{
  "library": "libMaaOpenVino.so",
  "preload": []
}
```

- `backend_abi_version`：必須等於 `MAA_BACKEND_ABI_VERSION`，目前為 `1`。
- `capabilities`：能力名稱陣列，必須與執行時 `maa_backend_capabilities()` 完全一致；ABI v1 的合法名稱為 `onnx`、`ocr_det`、`ocr_rec`、`dynamic_batch`、`device_info`、`exclusive_lock`、`model_introspection`。

選填欄位：

- `schema_version`：清單結構版本；填寫時必須為 `1`。
- `arch`：`x64` 或 `arm64`；填寫時必須與主機架構一致。

  本次 OpenVINO 擴充套件僅面向 x64。只有實際提供匹配 arm64 二進位檔的後端才能宣告 `arm64`。  
- `runtime_version`：執行環境版本，僅供記錄。
- `preload`：主函式庫載入前依序預載的裸檔名；缺少檔案只記錄警告，不應略過主函式庫。

載入器會拒絕路徑穿越、缺少必填欄位、未知能力、ABI 不符、架構不符、執行時識別不符，或缺少任一必要匯出。

## 必要匯出

每個通用後端必須匯出下列 16 個 C 符號：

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

若宣告了 `model_introspection` 能力，還必須同時匯出 `maa_backend_session_input_shape` 與 `maa_backend_session_metadata`。

主程式只依 `MaaBackendApi.h` 宣告的簽章呼叫，不從檔名、目錄名或後端專用設定猜測行為。

## 生命週期

1. 載入器讀取 manifest、驗證欄位與路徑、預載 `preload`，再載入 `library`。
2. 載入器解析全部 16 個符號，並以 `maa_backend_abi_version()`、`maa_backend_id()` 重新核對識別。
3. 載入成功後，主程式呼叫一次 `maa_backend_init()`；擴充在此期間完成執行環境初始化。
4. 裝置列舉、探測、資訊查詢、鎖定與工作階段操作只在 `init` 成功後呼叫。
5. MAA 在處理程序內保留已載入的擴充，供執行緒結束時釋放輸出。獨立主程式應在所有呼叫結束、緩衝區和工作階段釋放後呼叫 `maa_backend_shutdown()`。
6. 載入失敗、識別不符或能力不符時，主程式關閉函式庫並回退到其他可用後端；擴充不得在失敗路徑上終止主程式。

## 記憶體與執行緒

- `MaaBackendTensorView.data` 由呼叫方擁有，擴充只可在該次 `session_infer` 呼叫期間讀取。
- `MaaBackendOutputBuffer` 必須由呼叫方初始化為零。輸出 `data` 由擴充配置並擁有；呼叫方只能透過 `maa_backend_output_free()` 釋放。
- `maa_backend_output_free()` 必須接受空指標與零初始化結構，並可重複呼叫；釋放後將 `data`、`element_count`、`capacity` 與 `rank` 清零。
- 同一工作階段控制代碼上的 `session_infer` 由擴充序列化；不同工作階段可平行執行。裝置層獨佔鎖由後端實作，呼叫方透過 `lock_acquire` / `lock_release` 表達持有關係。
- 不同工作階段可並行建立和釋放。擴充應自行同步共用狀態。

## 錯誤語意

- 可能失敗的匯出回傳 `MaaBackendStatus`；`MAA_BACKEND_OK` 表示成功，其他值依標頭定義。
- `err_buf` / `err_cap` 是選用的 UTF-8 診斷緩衝；實作應安全截斷、以 `\0` 結尾，且不得寫入敏感資訊。
- 任何例外都不得穿過 C ABI 邊界。每個匯出都必須在函式內捕捉例外並轉為狀態碼；`void` 匯出捕捉後直接返回。
- 失敗時不得留下半初始化的工作階段、懸空的輸出指標或未釋放的裝置鎖。

## 版本與相容

- `MAA_BACKEND_ABI_VERSION` 是協定版本，不是 MAA 套件版本；目前只凍結 `1`。
- 變更結構布局、函式簽章、必要匯出集合或呼叫語意屬於不相容變更，必須提升 ABI 版本並由主程式明確接受。
- 不相容版本必須拒絕載入並記錄原因，不得默默降級為舊解釋。
- 擴充套件只匯出通用 `maa_backend_*` 符號。
- 擴充套件版本與協定版本各自獨立記錄。

## 一致性檢查

儲存庫提供 `tools/BackendAbiCheck/backend_abi_check.py`。檢查器讀取 manifest，驗證必填欄位、路徑安全、能力名稱與匯出表，並可選擇呼叫能力、裝置列舉與 probe：

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <擴充目錄> --device CPU
```

退出碼 `0` 表示協定檢查通過；非零表示 manifest、匯出或探測失敗。檢查器不取代遊戲內鏈路測試，也不改變主程式的生產回退策略。
