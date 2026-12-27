---
order: 10
icon: mdi:api
---

# 推理后端协议（实验性）

本页定义 MAA 主程序与原生推理后端扩展之间的最小协议。当前通用 ABI 版本为 `1`，适用于实现 `MaaBackendApi.h` 的 Windows / Linux x64 扩展。OpenVINO 扩展是当前参考实现，但不是协议本身。

安装和设备选择见 [OpenVINO 加速后端](./openvino-acceleration.md)。

## 目标与边界

协议解决四件事：

1. 主程序如何发现、校验并加载一个后端扩展；
2. 扩展如何暴露设备、探测能力和创建推理会话；
3. 输入张量、输出缓冲和独占设备锁由谁拥有；
4. 版本不匹配、设备不可用或扩展加载失败时如何安全回退。

协议不规定模型格式、具体推理引擎、GUI 文案或其他后端专用配置。后端可以使用自己的运行时、驱动和缓存目录，但不得把专用依赖带进主包。

## manifest v1

扩展目录根部的 `manifest.json` 是唯一入口。示例：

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

必填字段：

- `backend_id`：`[A-Za-z0-9_-]` 组成的 1 到 64 字符稳定标识；主程序必须与运行时 `maa_backend_id()` 一致。
- `library`：扩展 DLL / SO 的裸文件名，不得包含路径分隔符或盘符。

  请使用平台对应的库文件后缀：Windows 为 `.dll`，Linux 为 `.so`。文件名必须是不含路径的裸文件名。  

  OpenVINO 扩展包使用以下平台文件名：Windows 为 `MaaOpenVino.dll`、`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`；Linux 为 `libMaaOpenVino.so`、`libopenvino.so*`、`libopenvino_onnx_frontend.so*`、`libopenvino_intel_cpu_plugin.so*`、`libopenvino_intel_npu_plugin.so*`、`libopenvino_intel_npu_compiler.so*`、`libtbb.so*`、`libtbbbind*.so*`。Linux manifest 的 `preload` 为空数组，共享库从扩展目录解析。

Linux manifest 中，library 和 preload 字段设置如下：

```json
{
  "library": "libMaaOpenVino.so",
  "preload": []
}
```

- `backend_abi_version`：必须等于 `MAA_BACKEND_ABI_VERSION`，当前为 `1`。
- `capabilities`：能力名数组，必须与运行时 `maa_backend_capabilities()` 完全一致；当前合法名为 `onnx`、`ocr_det`、`ocr_rec`、`dynamic_batch`、`device_info`、`exclusive_lock`、`model_introspection`。

可选字段：

- `schema_version`：清单架构版本；填写时必须为 `1`。
- `arch`：`x64` 或 `arm64`；填写时必须与主机架构一致。

  本次 OpenVINO 扩展包仅面向 x64。只有实际提供匹配 arm64 二进制文件的后端才能声明 `arm64`。  
- `runtime_version`：运行时版本，仅用于日志。
- `preload`：主库加载前按顺序预加载的裸文件名；缺失文件记录警告，不应导致主库被跳过。

加载器拒绝路径穿越、缺少必填字段、未知能力、ABI 不匹配、架构不匹配、运行时身份不一致或缺少任一必需导出的 manifest。

## 必需导出

每个通用后端必须导出以下 16 个 C 符号：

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

若声明了 `model_introspection` 能力，还必须同时导出 `maa_backend_session_input_shape` 与 `maa_backend_session_metadata`。

主程序只按 `MaaBackendApi.h` 中声明的签名调用，不根据文件名、目录名或后端专用配置猜测行为。

## 生命周期

1. 加载器读取 manifest，校验字段和路径，预加载 `preload`，再加载 `library`。
2. 加载器解析全部 16 个符号，并调用 `maa_backend_abi_version()` 和 `maa_backend_id()` 复核身份。
3. 主程序在加载成功后调用一次 `maa_backend_init()`；扩展在此期间完成运行时初始化。
4. 设备枚举、探测、信息查询、锁操作和会话操作只在 `init` 成功后调用。
5. MAA 在进程内保留已加载的扩展，供线程退出时释放输出。独立宿主应在所有调用结束、缓冲区和会话释放后调用 `maa_backend_shutdown()`。
6. 加载失败、身份不匹配或能力不匹配时，主程序关闭库并回退到其他可用后端；扩展不得在失败路径上终止主进程。

## 内存与线程

- `MaaBackendTensorView.data` 由调用方拥有，扩展只在该次 `session_infer` 调用期间读取。
- `MaaBackendOutputBuffer` 必须由调用方零初始化。输出 `data` 由扩展分配并拥有；调用方只能通过 `maa_backend_output_free()` 释放。
- `maa_backend_output_free()` 必须接受空指针和零初始化结构，并可重复调用；释放后把 `data`、`element_count`、`capacity` 和 `rank` 清零。
- 同一会话句柄上的 `session_infer` 由扩展串行化；不同会话可以并行。设备级独占锁由后端实现，调用方通过 `lock_acquire` / `lock_release` 表达持有关系。
- 不同会话可并发创建和释放。扩展应自行同步共享状态。

## 错误语义

- 可能失败的导出返回 `MaaBackendStatus`；`MAA_BACKEND_OK` 为成功，其他值按头文件定义。
- `err_buf` / `err_cap` 是可选的 UTF-8 诊断缓冲；实现应截断并保证以 `\0` 结尾，不写入敏感信息。
- 任何异常都不得穿过 C ABI 边界。扩展必须在每个导出函数内部捕获异常并转换为状态码；`void` 导出捕获后直接返回。
- 失败时不得留下半初始化会话、悬空输出指针或未释放的设备锁。

## 版本与兼容

- `MAA_BACKEND_ABI_VERSION` 是协议版本，不是 MAA 包版本；当前只冻结 `1`。
- 改变结构体布局、函数签名、必需导出集合或调用语义属于不兼容变更，必须提升 ABI 版本并由主程序明确接受新版本。
- 不兼容版本必须拒绝加载并记录原因，不得静默降级到旧解释。
- 扩展包只导出通用 `maa_backend_*` 符号。
- 扩展包版本使用自身发布版本；协议版本与扩展包版本独立记录。

## 一致性检查

仓库提供 `tools/BackendAbiCheck/backend_abi_check.py`。检查器读取 manifest，校验必填字段、文件路径、能力名和导出表，并可选择调用能力、设备枚举和 probe：

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <扩展目录> --device CPU
```

退出码 `0` 表示协议检查通过；非零表示 manifest、导出或探测失败。检查器不替代游戏内链路测试，也不改变主程序的生产回退策略。
