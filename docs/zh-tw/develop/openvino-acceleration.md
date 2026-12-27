---
order: 9
icon: mdi:expansion-card
---

# OpenVINO 加速後端（實驗性）

MAA 支援 Intel OpenVINO 作為可選推理後端，可加速 ONNX 工作階段與 OCR。Windows x64 支援 CPU、NPU 和 Hybrid 模式。Linux x64 目前僅支援 CPU 模式。

## 模式

- CPU：OCR 與 ONNX 工作階段均使用 OpenVINO CPU
- NPU：OCR 與 ONNX 工作階段均使用 Intel NPU，需要可用的 NPU 驅動
- Hybrid（CPU+NPU）：OCR 使用 OpenVINO CPU，ONNX 工作階段使用 NPU。NPU 僅加速 ONNX 工作階段，並非全鏈路加速

## 啟用

在 ｢設定 - 效能設定｣ 中將推理後端選擇為 OpenVINO，再選擇裝置。啟動時會偵測裝置能力；所選後端不可用時回退到仍可用的推理後端。若尚未安裝擴充套件包，下拉選單仍會顯示 OpenVINO 選項並處於停用（灰階）狀態，同時顯示缺少擴充套件包的提示。擴充套件包存在但 `manifest.json` 缺失或損毀、ABI 不符或執行階段元件載入失敗時，同樣視為不可用並自動回退，具體原因見日誌。

## 依賴與擴充套件包

結束 MAA 後，安裝與主程式版本和平台相符的官方擴充套件。擴充會在主程式的處理程序內執行。

主發行包不包含 OpenVINO 執行階段，`MaaCore` 與 `onnxruntime_maa` 也不帶有任何 OpenVINO 或 TBB 依賴。請從 GitHub Release 頁面下載獨立擴充套件包 `MAA-OpenVINO-<tag>-<platform>.zip`（Linux 為 `.tar.gz`）：

1. 將壓縮檔直接解壓縮至 MAA 根目錄，使 `extensions/openvino/` 與 `MaaCore.dll`（Linux 為 `libMaaCore.so`）位於同一層級
2. 重啟 MAA

擴充套件包僅包含 `MaaOpenVino.dll`（`libMaaOpenVino.so`）、`manifest.json`、`plugins.xml`，以及精簡後的 CPU/NPU + ONNX 執行階段元件（`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`）。發佈腳本會過濾 `*.pdb` 等除錯檔案。安裝過程不會覆蓋 `MaaCore.dll` 或 `onnxruntime_maa.dll`。主程式進行完整包更新時會清理並替換受管的 `extensions/openvino` 目錄，避免舊擴充與主程式版本不一致；`extensions/` 下的其他後端目錄會保留。由於主包不包含 OpenVINO 擴充，完整包更新後需要重新安裝與目前主程式相符的擴充套件包。OTA 更新不會更動 `extensions/`。

Linux 使用以下擴充套件和執行時共用函式庫檔名：`libMaaOpenVino.so`、`libopenvino.so*`、`libopenvino_onnx_frontend.so*`、`libopenvino_intel_cpu_plugin.so*`、`libopenvino_intel_npu_plugin.so*`、`libopenvino_intel_npu_compiler.so*`、`libtbb.so*` 和 `libtbbbind*.so*`。Linux manifest 的 `preload` 為空陣列。

`MaaOpenVino` 是獨立的 `EXCLUDE_FROM_ALL` 建置目標，主包執行 `cmake --install` 時不會產生 `extensions/openvino`；擴充套件包由發佈流水線顯式建置並單獨打包。

## 限制

- NPU 和 Hybrid 模式需要可用的 Intel NPU 驅動程式。目前未支援 WSL2 的 NPU 預覽功能。
- 實驗性：部分模型或驅動版本可能不相容，失敗時自動回退 CPU
- 探針逾時或已放棄的 NPU 物件達到閾值時，本程序自動停用 NPU 並回退 CPU
- CPU 使用動態 batch，可一次推理多個候選；NPU 使用固定 batch=1，多個候選逐個推理
