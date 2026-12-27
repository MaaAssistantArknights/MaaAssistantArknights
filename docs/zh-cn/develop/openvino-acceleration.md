---
order: 9
icon: mdi:expansion-card
---

# OpenVINO 加速后端（实验性）

MAA 支持 Intel OpenVINO 作为可选推理后端，可加速 ONNX 会话与 OCR。Windows x64 支持 CPU、NPU 和 Hybrid 模式。Linux x64 目前仅支持 CPU 模式。

## 模式

- CPU：OCR 与 ONNX 会话均使用 OpenVINO CPU
- NPU：OCR 与 ONNX 会话均使用 Intel NPU，需要可用的 NPU 驱动
- Hybrid（CPU+NPU）：OCR 使用 OpenVINO CPU，ONNX 会话使用 NPU。NPU 只加速 ONNX 会话，并非全链路加速

## 启用

在 ｢设置 - 性能设置｣ 中将推理后端选择为 OpenVINO，再选择设备。启动时会探测设备能力；所选后端不可用时回退到仍可用的推理后端。若未安装扩展包，下拉列表中仍会保留 OpenVINO 选项并显示为置灰不可用状态，同时提示缺少扩展包。扩展包存在但 `manifest.json` 缺失或损坏、ABI 不匹配或运行时组件加载失败时，同样视为不可用并自动回退，具体原因见日志。

## 依赖与扩展包

退出 MAA 后，安装与主程序版本和平台匹配的官方扩展包。扩展会在主程序进程内执行。

主发布包不包含 OpenVINO 运行时，`MaaCore` 与 `onnxruntime_maa` 也不带任何 OpenVINO 或 TBB 依赖。请从 GitHub Release 页面下载独立扩展包 `MAA-OpenVINO-<tag>-<platform>.zip`（Linux 为 `.tar.gz`）：

1. 将压缩包直接解压到 MAA 安装根目录，使 `extensions/openvino/` 与 `MaaCore.dll`（Linux 为 `libMaaCore.so`）处于同级目录
2. 重启 MAA

扩展包仅包含 `MaaOpenVino.dll`（`libMaaOpenVino.so`）、`manifest.json`、`plugins.xml`，以及裁剪后的 CPU/NPU + ONNX 运行时组件（`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`）。发布脚本会过滤 `*.pdb` 等调试文件。安装过程不会覆盖 `MaaCore.dll` 或 `onnxruntime_maa.dll`。主程序全量更新时会清理并替换受管的 `extensions/openvino` 目录，避免旧扩展与主程序版本不一致；`extensions/` 下的其他后端目录会保留。由于主包不包含 OpenVINO 扩展，全量更新后需要重新安装与当前主程序匹配的扩展包。OTA 更新不会改动 `extensions/`。

Linux 使用以下扩展和运行时共享库文件名：`libMaaOpenVino.so`、`libopenvino.so*`、`libopenvino_onnx_frontend.so*`、`libopenvino_intel_cpu_plugin.so*`、`libopenvino_intel_npu_plugin.so*`、`libopenvino_intel_npu_compiler.so*`、`libtbb.so*` 和 `libtbbbind*.so*`。Linux manifest 的 `preload` 为空数组。

`MaaOpenVino` 是独立的 `EXCLUDE_FROM_ALL` 构建目标，主包执行 `cmake --install` 时不会生成 `extensions/openvino`；扩展包由发布流水线显式构建并单独打包。

## 限制

- NPU 和 Hybrid 模式需要可用的 Intel NPU 驱动。暂不适配 WSL2 的预览版 NPU 功能。
- 实验性：部分模型或驱动版本可能不兼容，失败时自动回退 CPU
- 探针超时或已放弃的 NPU 对象达到阈值时，本进程自动禁用 NPU 并回退 CPU
- CPU 使用动态 batch，可一次推理多个候选；NPU 使用固定 batch=1，多个候选逐个推理
