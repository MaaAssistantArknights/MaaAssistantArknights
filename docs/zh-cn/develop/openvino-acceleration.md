---
order: 9
icon: mdi:expansion-card
---

# OpenVINO 加速后端（实验性）

MAA 支持 Intel OpenVINO 作为可选推理后端，可加速 ONNX 会话与 OCR。仅支持 Windows / Linux x64。

## 模式

- CPU：OCR 与 ONNX 会话均使用 OpenVINO CPU
- NPU：OCR 与 ONNX 会话均使用 Intel NPU，需要可用的 NPU 驱动
- Hybrid（CPU+NPU）：OCR 使用 OpenVINO CPU，ONNX 会话使用 NPU。NPU 只加速 ONNX 会话，并非全链路加速

## 启用

在 ｢设置 - 性能设置｣ 中将推理后端选择为 OpenVINO，再选择设备。启动时会探测设备能力；所选后端不可用时回退到仍可用的推理后端。若未安装扩展包，下拉列表中仍会保留 OpenVINO 选项并显示为置灰不可用状态，同时提示缺少扩展包。扩展包存在但 `manifest.json` 缺失或损坏、ABI 不匹配或运行时组件加载失败时，同样视为不可用并自动回退，具体原因见日志。

## 依赖与扩展包

主发布包不包含 OpenVINO 运行时，`MaaCore` 与 `onnxruntime_maa` 也不带任何 OpenVINO 或 TBB 依赖。请从 GitHub Release 页面下载独立扩展包 `MAA-OpenVINO-<tag>-<platform>.zip`（Linux 为 `.tar.gz`）：

1. 将压缩包直接解压到 MAA 安装根目录，使 `extensions/openvino/` 与 `MaaCore.dll`（Linux 为 `libMaaCore.so`）处于同级目录
2. 重启 MAA

扩展包仅包含 `MaaOpenVino.dll`（`libMaaOpenVino.so`）、`manifest.json`、`plugins.xml`，以及裁剪后的 CPU/NPU + ONNX 运行时组件（`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`）。发布脚本会过滤 `*.pdb` 等调试文件。安装过程不会覆盖 `MaaCore.dll` 或 `onnxruntime_maa.dll`。主程序全量更新时会清理并替换受管的 `extensions/openvino` 目录，避免旧扩展与主程序版本不一致；`extensions/` 下的其他后端目录会保留。由于主包不包含 OpenVINO 扩展，全量更新后需要重新安装与当前主程序匹配的扩展包。OTA 更新不会改动 `extensions/`。

`MaaOpenVino` 是独立的 `EXCLUDE_FROM_ALL` 构建目标，主包执行 `cmake --install` 时不会生成 `extensions/openvino`；扩展包由发布流水线显式构建并单独打包。

## 限制

- 仅 Windows / Linux x64，NPU 需要可用的 Intel NPU 驱动
- 实验性：部分模型或驱动版本可能不兼容，失败时自动回退 CPU
- 探针超时或已放弃的 NPU 对象达到阈值时，本进程自动禁用 NPU 并回退 CPU
- CPU 使用动态 batch，可一次推理多个候选；NPU 使用固定 batch=1，多个候选逐个推理
- 扩展包体积约 148 MB（未压缩；已移除 GPU 插件及无关前端）

## 已知问题

OpenVINO 的 xbyak JIT 哈希内核在 vcpkg 提供的 xbyak 版本下会崩溃，因此该路径改用标量实现；哈希结果一致，对性能影响可忽略。
