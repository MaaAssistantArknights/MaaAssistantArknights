---
order: 9
icon: mdi:expansion-card
---

# OpenVINO Acceleration Backend (Experimental)

MAA supports Intel OpenVINO as an optional inference backend for ONNX sessions and OCR. Windows x64 supports CPU, NPU and Hybrid modes. Linux x64 currently supports CPU mode only.

## Modes

- CPU: both OCR and ONNX sessions run on OpenVINO CPU
- NPU: both run on the Intel NPU; a working NPU driver is required
- Hybrid (CPU+NPU): OCR runs on OpenVINO CPU while ONNX sessions run on the NPU. Only ONNX sessions are accelerated by the NPU, not the whole pipeline

## Enabling

Select OpenVINO as the inference backend in ｢Settings - Performance｣, then choose the device. Device capability is probed at startup; an unavailable selection falls back to an available inference backend. When the extension pack is not installed, OpenVINO remains visible in the dropdown as disabled (grayed out) with an installation hint. The extension is also treated as unavailable and the selected backend falls back automatically when `manifest.json` is missing or invalid, the ABI does not match, or runtime components fail to load; the reason is recorded in the log.

## Dependencies and extension pack

Exit MAA before installing the official package for your version and platform. Extensions run inside the MAA process.

The main release does not ship the OpenVINO runtime, and both `MaaCore` and `onnxruntime_maa` have no OpenVINO or TBB dependencies. Install the standalone extension pack `MAA-OpenVINO-<tag>-<platform>.zip` (or `.tar.gz` on Linux) from the GitHub Release page:

1. Extract the archive into the MAA installation directory so `extensions/openvino/` is placed alongside `MaaCore.dll` (or `libMaaCore.so` on Linux)
2. Restart MAA

The extension pack contains only `MaaOpenVino.dll` (`libMaaOpenVino.so`), `manifest.json`, `plugins.xml`, and the trimmed OpenVINO CPU/NPU + ONNX runtime libraries (`openvino.dll`, `openvino_onnx_frontend.dll`, `openvino_intel_cpu_plugin.dll`, `openvino_intel_npu_plugin.dll`, `openvino_intel_npu_compiler.dll`, `tbb12.dll`, `tbbbind_2_5.dll`). The release script filters `*.pdb` and other debug files. It does **not** overwrite `MaaCore.dll` or `onnxruntime_maa.dll`. A full-package update replaces the managed `extensions/openvino` directory so an outdated extension cannot remain active; other backend directories under `extensions/` are preserved. Because the main package does not contain the OpenVINO extension, reinstall the extension pack matching the updated main program after a full update. OTA updates do not modify `extensions/`.

On Linux, the corresponding extension and runtime files use shared-library names: `libMaaOpenVino.so`, `libopenvino.so*`, `libopenvino_onnx_frontend.so*`, `libopenvino_intel_cpu_plugin.so*`, `libopenvino_intel_npu_plugin.so*`, `libopenvino_intel_npu_compiler.so*`, `libtbb.so*`, and `libtbbbind*.so*`. The Linux manifest leaves `preload` empty.

`MaaOpenVino` is a separate `EXCLUDE_FROM_ALL` build target, so running `cmake --install` for the main package does not create `extensions/openvino`; the release pipeline builds and packages the extension explicitly.

## Limitations

- NPU and Hybrid modes require a working Intel NPU driver. The WSL2 NPU preview is currently unsupported.
- Experimental: some models or driver versions may be incompatible and fall back to CPU
- If the probe times out or abandoned NPU objects reach the threshold, the process disables the NPU and falls back to CPU
- CPU uses a dynamic batch so multiple candidates can be inferred in one request; NPU uses a fixed batch of 1 and processes candidates one by one
