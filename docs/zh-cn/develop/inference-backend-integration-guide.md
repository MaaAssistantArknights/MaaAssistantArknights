---
order: 11
icon: mdi:book-open-variant
---

# 推理后端接入指南（实验性）

本指南面向要新增原生推理后端的开发者，说明如何在不把引擎依赖带进 MAA 主包的前提下，实现 `MaaBackendApi.h` 定义的通用 C ABI、打包扩展并通过协议检查。接口逐项说明见[推理后端 ABI 接口参考](./inference-backend-abi-reference.md)，协议约束见[推理后端协议](./inference-backend-protocol.md)。

::: tip  
通用 ABI 当前版本为 `1`，仍属实验性接口。新增后端应直接实现 `MaaBackendApi.h` 定义的通用 C ABI；OpenVINO 扩展只导出通用符号。  
:::

## 适用对象

- 已有原生推理运行时，希望以独立扩展形式接入 MAA 的开发者。
- 需要在不修改 MAA 主包、不引入引擎动态库依赖的情况下替换 CPU / NPU / GPU 推理实现。
- 当前测试目标为 Windows x64 与 Linux x64；加载器也识别 `arm64`，但 ARM64 不在当前支持承诺范围内。

主程序只负责加载扩展、枚举设备和调度会话；模型格式、执行提供器、设备选择、缓存目录和运行时依赖都由后端自己决定。

## 当前接入点

通用 loader `BackendPlugin` 已按 manifest 加载任意符合 ABI 的原生库，但当前分支只有 OpenVINO 的宿主入口 `OpenVinoPlugin` 调用它。新增后端的 ABI 和扩展包可以先独立开发和验证；要让主程序在设置页或任务链中自动选择新后端，还需要宿主侧注册表、GUI 枚举和配置迁移的配套改动，这些不属于单独一个扩展库能完成的工作。

不要假设把目录命名为 `extensions/<backend_id>` 就会被当前主程序自动发现。接入前先确认宿主侧已经存在对应的入口，或把宿主改动一并提交。

## 扩展目录

推荐的扩展目录结构：

```text
extensions/
└── example/
    ├── manifest.json
    ├── MaaExampleBackend.dll
    ├── example_runtime.dll
    └── plugins.xml          # 可选，后端私有配置
```

Linux 对应把 `.dll` 换成 `.so`。`manifest.json`、主库和 `preload` 中列出的文件都必须位于同一目录；`library` 与 `preload` 只写裸文件名，不允许路径分隔符、盘符或 `..`。

## manifest v1

manifest 是加载器识别后端的唯一入口。最小示例：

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

字段规则：

| 字段 | 必填 | 说明 |
| --- | --- | --- |
| `backend_id` | 是 | `[A-Za-z0-9_-]` 组成的 1 到 64 字符稳定标识；必须与 `maa_backend_id()` 一致 |
| `library` | 是 | 主库裸文件名，Windows 为 `.dll`，Linux 为 `.so` |
| `backend_abi_version` | 是 | 必须等于 `MAA_BACKEND_ABI_VERSION`，当前为 `1` |
| `capabilities` | 是 | 能力名数组，必须与 `maa_backend_capabilities()` 完全一致 |
| `schema_version` | 否 | 清单架构版本；填写时必须为 `1` |
| `arch` | 否 | `x64` 或 `arm64`；填写时必须与宿主一致 |
| `runtime_version` | 否 | 运行时版本文本，仅用于日志 |
| `preload` | 否 | 主库加载前按顺序预加载的裸文件名 |

能力名与位值：

| 名称 | 位值 | 含义 |
| --- | --- | --- |
| `onnx` | `1 << 0` | 支持 ONNX 模型会话 |
| `ocr_det` | `1 << 1` | 支持 OCR 检测模型 |
| `ocr_rec` | `1 << 2` | 支持 OCR 识别模型 |
| `dynamic_batch` | `1 << 3` | 支持动态 batch 或动态输入维度 |
| `device_info` | `1 << 4` | 支持设备信息查询 |
| `exclusive_lock` | `1 << 5` | 设备需要独占锁 |
| `model_introspection` | `1 << 6` | 支持自动推断输入形状与读取模型元数据（需同时导出 `maa_backend_session_input_shape` 与 `maa_backend_session_metadata`） |

只声明真实具备的能力。manifest 中的能力与运行时返回值不一致时，加载器会拒绝加载；这比在运行时猜测能力更安全。

## 实现 16 个导出

所有后端必须导出以下 16 个 C 符号。函数签名、参数和返回值以 `MaaBackendApi.h` 为准，参考文档逐项展开。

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

实现要点：

- 用 `extern "C"` 导出，避免 C++ 名称修饰；Linux 下确保符号可见性为默认。
- 每个可能失败的函数返回 `MaaBackendStatus`；`void` 函数在内部捕获异常后直接返回。
- 任何 C++ 异常都不得穿过 ABI 边界；`std::string`、`std::vector` 等只能作为实现内部类型。
- `maa_backend_id()` 返回进程生命周期内有效的静态字符串；不要在每次调用时构造临时 `std::string`。
- `maa_backend_abi_version()` 返回编译时常量，不能依赖运行时配置。
- 所有设备 ID、模型路径、缓存目录和错误文本均为 UTF-8 C 字符串。

## 构建与符号

推荐在独立的 CMake target 中构建，并把通用头文件目录加入 include path：

```cmake
add_library(MaaExampleBackend SHARED
    MaaExampleBackend.cpp
)

target_compile_definitions(MaaExampleBackend PRIVATE MAA_BACKEND_EXPORTS)
target_include_directories(MaaExampleBackend PRIVATE
    ${CMAKE_SOURCE_DIR}/src/MaaBackendApi/include
)
```

`MAA_BACKEND_EXPORTS` 会让 `MaaBackendApi.h` 在 Windows 下使用 `__declspec(dllexport)`。不要在扩展内链接 `MaaCore`；通用 ABI 是纯 C 契约，扩展只需要标准 C/C++ 运行时和它自己的推理运行时。

构建后至少检查一次导出表：

```powershell
dumpbin /exports build\bin\RelWithDebInfo\extensions\example\MaaExampleBackend.dll
```

Linux 可用：

```bash
nm -D --defined-only libMaaExampleBackend.so
```

确认 16 个 `maa_backend_*` 都存在，且没有因为 `extern "C"` 缺失而被名称修饰。

## 生命周期与调用顺序

1. 加载器读取 manifest，校验字段、路径、架构和 preload 列表。
2. 加载器按顺序预加载 `preload`，再加载主库。
3. 加载器解析全部 16 个符号，并复核 ABI 版本、`backend_id` 和能力位。
4. 宿主在加载成功后调用一次 `maa_backend_init()`；扩展在这里初始化运行时、读取 `backend_config_utf8`、准备设备列表。
5. 设备枚举、设备信息、probe、锁和会话操作只在 `init` 成功后调用。
6. 宿主停止后端时调用一次 `maa_backend_shutdown()`；扩展释放会话、运行时和缓存句柄。

`init` 的 `cache_root_utf8` 为宿主提供的可写缓存根目录，不使用磁盘缓存时可为 `NULL` 或空；`backend_config_utf8` 可为空，表示使用后端默认配置。扩展应在自己的子目录下组织缓存，不要写到主程序安装根目录。

当前通用 loader 本身不调用 `init`；OpenVINO 参考实现由 `OpenVinoPlugin` 在加载成功后调用。接入新后端时，宿主入口必须明确完成这一步，否则后续设备操作会失败。

## 设备与探针

`maa_backend_devices()` 返回固定容量 `MaaBackendDeviceList`，最多 `MAA_BACKEND_MAX_DEVICES` 个设备；每个 ID 占 64 字节容量（含结尾 `\0`），有效字符最多 63 个。返回的设备 ID 必须能再次传给 `probe`、`device_info`、锁操作和 `session_create`。

`maa_backend_probe()` 用一个小模型验证设备是否真的可推理；不要只检查驱动文件存在。探针失败返回 `MAA_BACKEND_ERR_PROBE_FAILED`，设备被熔断时返回 `MAA_BACKEND_ERR_DEVICE_DISABLED`。宿主可能并行探测 CPU / NPU，因此 probe 不应持有全局串行锁。

`maa_backend_device_info()` 填充 `MaaBackendDeviceInfo`，其中 `name`、`driver_version` 和 `available` 用于诊断；不支持信息查询的后端可以不声明 `device_info` 能力，但函数仍必须导出。

`maa_backend_mark_device_unavailable()` 是进程内熔断标记，不得持久化到磁盘。硬件或驱动故障后由宿主或后端标记；`maa_backend_device_unavailable()` 返回非零表示该设备在本进程内不再使用。

## 会话与内存

`maa_backend_session_create()` 接收模型路径、设备 ID、可选缓存子目录和输入形状。`input_shape` 中正数表示固定维度，`0` 表示动态维度；若后端支持 `model_introspection`，传入 `input_shape == NULL` 且 `rank == 0` 时应自动推断模型原生输入形状。创建失败时把 `*out_handle` 置为 `0`，不要留下半初始化句柄。

`maa_backend_session_infer()` 的输入视图由调用方拥有，后端只在该次调用期间读取。`MaaBackendOutputBuffer` 必须由调用方零初始化；输出 `data` 由后端分配并拥有，调用方只能通过 `maa_backend_output_free()` 释放。

`maa_backend_output_free()` 必须接受空指针和零初始化结构，可重复调用；释放后把 `data`、`element_count`、`capacity`、`rank` 清零。输出 rank 超过 `MAA_BACKEND_MAX_OUTPUT_RANK` 时返回失败，不要越界写 `shape`。

`maa_backend_session_infer()` 的 `caller_holds_lock` 非零表示调用方已经通过 `lock_acquire` 持有设备锁；后端应跳过内部锁。独占设备上的锁必须由同一线程成对 acquire / release，避免线程绑定锁在错误线程释放。

`maa_backend_session_release()` 的 `abandon_if_exclusive` 非零表示设备可能已经挂死，后端应放弃等待并释放会话；普通路径传 `0`。

## 错误与回退

- 参数为空、ID 非法、shape 非法：`MAA_BACKEND_ERR_INVALID_ARG`。
- 设备被熔断：`MAA_BACKEND_ERR_DEVICE_DISABLED`。
- 锁等待超时：`MAA_BACKEND_ERR_LOCK_TIMEOUT`。
- 模型编译/加载失败：`MAA_BACKEND_ERR_COMPILE_FAILED`。
- 推理执行失败：`MAA_BACKEND_ERR_INFER_FAILED`。
- 不支持的设备或能力：`MAA_BACKEND_ERR_NOT_SUPPORTED`。
- 初始化失败：`MAA_BACKEND_ERR_INIT_FAILED`。
- 探针失败：`MAA_BACKEND_ERR_PROBE_FAILED`。

`err_buf` / `err_cap` 是可选的 UTF-8 诊断缓冲。实现应截断到容量内并以 `\0` 结尾，不写入密钥、完整模型路径或其他敏感信息。错误文本面向日志，不应被上层当作稳定 API 解析。

加载失败、ABI 不匹配、能力不匹配或初始化失败时，宿主应关闭扩展并回退到其他可用后端；扩展不得调用 `exit`、`abort` 或终止宿主进程。

## 打包与发布

- 扩展包只包含 `manifest.json`、主库、`preload` 文件和必要的运行时组件；不要包含 PDB、测试缓存或开发机绝对路径。
- 主包更新时应保留 `extensions/` 目录；扩展包不应覆盖 `MaaCore.dll` / `libMaaCore.so`。
- Windows 和 Linux 分别打包；文件名、manifest `library` 和 `preload` 必须与目标平台一致。
- 扩展版本与 `MAA_BACKEND_ABI_VERSION` 独立记录；协议版本变化不等同于扩展包版本变化。
- 发布前在干净目录解压测试，不要只在开发构建树内验证。

## 验证流程

先跑协议检查：

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir build\bin\RelWithDebInfo\extensions\example --device CPU
```

成功输出应类似：

```text
BACKEND_ABI_OK id=example abi=1 capabilities=0x11 devices=CPU selected=CPU
```

检查器覆盖 manifest、路径安全、16 个导出、能力位、init、设备枚举和可选 probe；它不创建推理会话。会话路径还需要自己的测试：

1. 用固定 shape 创建会话，确认 `out_handle` 非零。
2. 用已知输入推理，确认 `element_count`、`rank`、`shape` 与模型输出一致。
3. 重复调用 `output_free`，确认指针、容量和 rank 归零。
4. 释放会话，确认不会二次释放或崩溃。
5. 用坏 manifest、缺失导出、ABI 不匹配和能力位不匹配各做一次负例，确认宿主拒绝加载而不是崩溃。

最后在真实任务链中验证设备探测、CPU 回退、GPU/NPU 切换和扩展缺失场景。协议检查通过不等于游戏链路通过。

## 接入检查清单

- [ ] `backend_id` 与 manifest、`maa_backend_id()` 一致；目录名沿用 `backend_id` 仅作为打包约定。
- [ ] 16 个导出全部存在，且为未修饰的 C 符号。
- [ ] manifest 的 `capabilities` 与运行时返回值完全一致。
- [ ] `init` / `shutdown` 可处理部分初始化失败，且不终止宿主。
- [ ] 设备 ID 可被所有设备函数和会话函数接受。
- [ ] 输入视图不在调用返回后被保存。
- [ ] 输出缓冲由后端分配、由 `output_free` 释放，零初始化可用。
- [ ] 异常不穿过 C ABI 边界。
- [ ] 扩展包无 PDB、无绝对路径、无主包文件。
- [ ] 协议检查、会话测试、负例测试和真实任务链测试都有记录。
