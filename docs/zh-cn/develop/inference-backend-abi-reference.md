---
order: 12
icon: mdi:code-braces
---

# 推理后端 ABI 接口参考（实验性）

本页是 `MaaBackendApi.h` 的规范性说明，面向实现通用推理后端扩展的开发者。代码中的头文件是最终事实来源；本页与头文件冲突时以头文件为准。接入步骤、manifest 和打包流程见[推理后端接入指南](./inference-backend-integration-guide.md)，协议摘要见[推理后端协议](./inference-backend-protocol.md)。

::: warning  
当前 ABI 版本为 `1`。结构体布局、函数签名、必需导出集合或调用语义发生不兼容变化时，必须提升 `MAA_BACKEND_ABI_VERSION`；不得让宿主按旧布局读取新库。  
:::

## 头文件与导出宏

扩展源文件先定义导出宏，再包含头文件：

```c
#define MAA_BACKEND_EXPORTS
#include "MaaBackendApi.h"
```

`MaaBackendApi.h` 在 Windows 下把 `MAA_BACKEND_API` 展开为 `__declspec(dllexport)`，在 Linux 下展开为 `__attribute__((visibility("default")))`。所有导出必须放在 `extern "C"` 块内；C++ 实现文件还需要包含自己的运行时头文件，但不能把 C++ 类型放进 ABI 签名。

## 常量

| 名称 | 值 | 说明 |
| --- | --- | --- |
| `MAA_BACKEND_ABI_VERSION` | `1u` | 通用 ABI 版本 |
| `MAA_BACKEND_DEVICE_NAME_CAP` | `128` | 设备名称字符容量 |
| `MAA_BACKEND_DEVICE_ID_CAP` | `64` | 设备 ID 字符容量 |
| `MAA_BACKEND_MAX_DEVICES` | `16` | 设备列表最大条目数 |
| `MAA_BACKEND_MAX_OUTPUT_RANK` | `8` | 输出 shape 最大 rank |

`MAA_BACKEND_DEVICE_NAME_CAP` 和 `MAA_BACKEND_DEVICE_ID_CAP` 都包含结尾 `\0`；写入时必须留出该字节。

## 基础类型

### `MaaBackendCapabilities`

`uint64_t` 位图，当前定义：

| 宏 | 位 | 含义 |
| --- | --- | --- |
| `MAA_BACKEND_CAP_ONNX` | `1 << 0` | ONNX 模型会话 |
| `MAA_BACKEND_CAP_OCR_DET` | `1 << 1` | OCR 检测 |
| `MAA_BACKEND_CAP_OCR_REC` | `1 << 2` | OCR 识别 |
| `MAA_BACKEND_CAP_DYNAMIC_BATCH` | `1 << 3` | 动态 batch / 动态维度 |
| `MAA_BACKEND_CAP_DEVICE_INFO` | `1 << 4` | 设备信息查询 |
| `MAA_BACKEND_CAP_EXCLUSIVE_LOCK` | `1 << 5` | 设备独占锁 |
| `MAA_BACKEND_CAP_MODEL_INTROSPECTION` | `1 << 6` | 模型输入形状自动推断与元数据查询 |

能力位必须与 manifest 的 `capabilities` 数组完全一致；不一致时加载器拒绝加载。

### `MaaBackendStatus`

| 值 | 名称 | 语义 |
| --- | --- | --- |
| `0` | `MAA_BACKEND_OK` | 成功 |
| `1` | `MAA_BACKEND_ERR_INVALID_ARG` | 参数为空、ID 非法、shape 非法等 |
| `2` | `MAA_BACKEND_ERR_LOCK_TIMEOUT` | 等待设备锁超时 |
| `3` | `MAA_BACKEND_ERR_COMPILE_FAILED` | 模型读取、编译或会话创建失败 |
| `4` | `MAA_BACKEND_ERR_INFER_FAILED` | 推理执行失败 |
| `5` | `MAA_BACKEND_ERR_DEVICE_DISABLED` | 设备已被熔断 |
| `6` | `MAA_BACKEND_ERR_NOT_SUPPORTED` | 不支持该设备或能力 |
| `7` | `MAA_BACKEND_ERR_INIT_FAILED` | 运行时初始化失败 |
| `8` | `MAA_BACKEND_ERR_BUFFER_TOO_SMALL` | 输出/诊断缓冲容量不足，保留状态 |
| `9` | `MAA_BACKEND_ERR_PROBE_FAILED` | 探针失败 |

状态码是跨语言契约，不要增加未定义数值。新增状态属于 ABI 变更，必须同步头文件和宿主映射。

### `MaaBackendSessionHandle`

`uint64_t` 不透明句柄。`0` 表示无效；后端可以自行分配非零句柄，但必须在 `session_release` 后失效。句柄不是指针，调用方不得解引用。

### `MaaBackendTensorView`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `data` | `const float*` | 输入数据，调用方拥有 |
| `element_count` | `size_t` | 元素总数 |
| `shape` | `const int64_t*` | 维度数组，调用方拥有 |
| `rank` | `size_t` | 维度数，必须大于 `0` |

后端只能在本次 `session_infer` 调用期间读取；不得保存指针供后续调用使用。

### `MaaBackendOutputBuffer`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `data` | `float*` | 输出数据，后端分配并拥有 |
| `element_count` | `size_t` | 实际输出元素数 |
| `capacity` | `size_t` | 已分配容量，元素数 |
| `shape` | `int64_t[8]` | 输出维度 |
| `rank` | `size_t` | 输出维度数，必须小于等于 `8` |

调用方必须先把整个结构置零。后端在 `capacity` 不足时重新分配，但必须先成功分配再释放旧指针；不得让 `bad_alloc` 留下悬空指针。调用方只通过 `maa_backend_output_free()` 释放。

### `MaaBackendDeviceInfo`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `name` | `char[128]` | 设备显示名，UTF-8，含结尾 `\0` |
| `driver_version` | `uint32_t` | 驱动版本数值，未知填 `0` |
| `available` | `int32_t` | 非零表示当前可用 |
| `reserved` | `int32_t` | 保留，填 `0` |

### `MaaBackendDeviceList`

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `device_ids` | `char[16][64]` | 设备 ID 数组，每个含结尾 `\0` |
| `count` | `size_t` | 有效条目数，不得超过 `16` |

## 导出函数签名

以下是 v1 的完整签名，必须逐字匹配；参数名仅用于说明。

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

/* 可选导出：仅在声明 MAA_BACKEND_CAP_MODEL_INTROSPECTION 时要求 */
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

## 身份函数

### `maa_backend_abi_version`

- 参数：无。
- 返回：编译时常量 `MAA_BACKEND_ABI_VERSION`。
- 调用时机：加载时、`init` 前后任意线程。
- 约束：不得读取配置或动态库状态。

### `maa_backend_id`

- 参数：无。
- 返回：静态字符串，进程生命周期内有效。
- 约束：必须与 manifest `backend_id` 和宿主期望 ID 完全一致；只允许 `[A-Za-z0-9_-]`，长度 1 到 64。
- 失败：无状态码；返回空指针或非法 ID 会被加载器拒绝。

### `maa_backend_capabilities`

- 参数：无。
- 返回：能力位图。
- 约束：必须与 manifest `capabilities` 完全一致；不能把未实现的能力声明为可用。
- 调用时机：加载时、`init` 前后任意线程。

## 生命周期函数

### `maa_backend_init`

参数：

- `cache_root_utf8`：宿主提供的可写缓存根目录，不能为空。后端可以在其下创建自己的子目录。
- `backend_config_utf8`：可选后端配置路径，UTF-8；为空时使用默认配置。
- `err_buf` / `err_cap`：可选诊断缓冲。

返回：`MAA_BACKEND_OK` 或 `MAA_BACKEND_ERR_INIT_FAILED` / `MAA_BACKEND_ERR_INVALID_ARG`。

约束：

- 宿主在加载成功后调用一次；扩展必须完成运行时初始化才能让后续设备/会话函数可用。
- 部分初始化失败时必须回滚已创建的运行时和线程，不得留下后台线程。
- `init` 失败后宿主可能调用 `shutdown`；`shutdown` 必须能安全处理部分初始化状态。

### `maa_backend_shutdown`

- 参数：无。
- 返回：无。
- 约束：释放所有会话、请求、模型、线程和运行时；可由宿主在 `init` 失败后调用；重复调用应安全。
- 不得在 `shutdown` 内调用宿主回调或等待宿主锁。

## 设备函数

### `maa_backend_devices`

- `out_devices`：调用方提供的结构，函数必须先清零再填充。
- `count`：有效条目数，`0` 到 `MAA_BACKEND_MAX_DEVICES`。
- 设备 ID 必须能再次传给 `probe`、`device_info`、`lock_*` 和 `session_create`。
- 返回 `MAA_BACKEND_OK` 或 `MAA_BACKEND_ERR_INVALID_ARG`；设备列表可以为空，但空列表应返回成功并由宿主决定回退。

### `maa_backend_probe`

- `device_id_utf8`：来自 `devices` 的 ID，不能为空。
- `model_path_utf8`：探针模型路径，不能为空；建议使用小模型，避免启动阻塞。
- 返回：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_PROBE_FAILED`、`MAA_BACKEND_ERR_DEVICE_DISABLED` 或 `MAA_BACKEND_ERR_INVALID_ARG`。
- 约束：必须真实创建/执行一次推理，不能只检查文件存在；可能被宿主并行调用，不能依赖全局串行状态。

### `maa_backend_device_info`

- `out_info`：调用方提供的结构，函数必须先清零。
- 必须填充 `name`、`driver_version`、`available`；`reserved` 置 `0`。
- 返回 `MAA_BACKEND_OK`、`MAA_BACKEND_ERR_NOT_SUPPORTED` 或 `MAA_BACKEND_ERR_INVALID_ARG`。
- 未声明 `device_info` 能力时宿主不应调用；但符号仍必须导出。

### `maa_backend_device_unavailable`

- 返回 `0` 表示可用，非零表示已熔断。
- 熔断标记是进程内状态，不得写入磁盘或跨进程共享；进程重启后重置。
- 该函数不得抛异常；无法判断时返回非零保守值。

### `maa_backend_mark_device_unavailable`

- `reason_utf8` 仅用于日志，可为空。
- 只标记当前进程内的设备；不要持久化。
- 不得终止进程或强制释放正在推理的会话；由宿主决定后续回退。

## 锁函数

### `maa_backend_lock_acquire`

- `timeout_ms`：`0` 表示后端默认超时；非零为毫秒。
- 返回 `MAA_BACKEND_OK`、`MAA_BACKEND_ERR_LOCK_TIMEOUT`、`MAA_BACKEND_ERR_DEVICE_DISABLED`、`MAA_BACKEND_ERR_NOT_SUPPORTED` 或 `MAA_BACKEND_ERR_INVALID_ARG`。
- 不需要独占的设备可以直接返回 `MAA_BACKEND_OK`。
- 锁必须与 `lock_release` 成对，并在同一线程调用；后端使用线程绑定锁时不得跨线程释放。

### `maa_backend_lock_release`

- 释放 `lock_acquire` 获取的设备锁。
- 未持有锁时应安全返回；不得抛出异常。
- 不支持独占锁的后端应为空实现。

## 会话函数

### `maa_backend_session_create`

参数：

- `model_path_utf8`：模型路径，不能为空；格式由后端解释。
- `device_id_utf8`：来自 `devices` 的设备 ID。
- `cache_subdir_utf8`：可选缓存子目录；后端必须拒绝绝对路径或路径穿越。
- `input_shape` / `rank`：输入形状；正数为固定维度，`0` 为动态维度，`rank` 必须大于 `0`。
- `out_handle`：输出句柄；失败时必须置 `0`。
- `exec_device_buf` / `exec_device_cap`：可选实际设备摘要缓冲，例如 `CPU`、`NPU`；容量不足时截断。
- `err_buf` / `err_cap`：可选错误缓冲。

返回：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_COMPILE_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`、`MAA_BACKEND_ERR_DEVICE_DISABLED` 或 `MAA_BACKEND_ERR_LOCK_TIMEOUT`。

约束：创建失败不得留下半初始化会话；动态 shape 能力必须与 `MAA_BACKEND_CAP_DYNAMIC_BATCH` 一致。

### `maa_backend_session_infer`

参数：

- `handle`：非零会话句柄。
- `input`：输入张量视图；`data`、`shape` 不能为空，`rank` 大于 `0`。
- `output`：调用方零初始化的输出缓冲；后端可以复用已有 `data` 或重新分配。
- `caller_holds_lock`：非零表示调用方已持有设备锁，后端跳过内部锁；零表示后端按自身策略获取锁。
- `err_buf` / `err_cap`：可选错误缓冲。

返回：`MAA_BACKEND_OK`、`MAA_BACKEND_ERR_INFER_FAILED`、`MAA_BACKEND_ERR_INVALID_ARG`、`MAA_BACKEND_ERR_DEVICE_DISABLED` 或 `MAA_BACKEND_ERR_LOCK_TIMEOUT`。

约束：

- 输入 `element_count` 必须与 `shape` 乘积一致；后端应校验，不匹配返回 `MAA_BACKEND_ERR_INVALID_ARG`。
- 输出 rank 超过 `8` 返回 `MAA_BACKEND_ERR_INFER_FAILED`，不得越界写 `shape`。
- 扩容必须先分配成功再释放旧 `data`；失败时旧缓冲仍可被调用方安全释放。
- 同一句柄的 infer 由后端串行化；不同句柄可以并行。输出缓冲不能跨并发调用共享。

### `maa_backend_output_free`

- 接受 `NULL` 或零初始化结构。
- 释放后端分配的 `data`，然后把 `data`、`element_count`、`capacity`、`rank` 清零。
- 可重复调用；不得释放调用方拥有的输入内存。
- 不得抛出异常。

### `maa_backend_session_release`

- `handle`：`0` 或已失效句柄应安全返回。
- `abandon_if_exclusive`：非零表示设备可能挂死，后端应放弃等待并释放会话；普通路径传 `0`。
- 释放后句柄失效；不得在 `shutdown` 后再次访问。
- 不得抛出异常。

### `maa_backend_session_input_shape` / `maa_backend_session_metadata`

仅当声明 `MAA_BACKEND_CAP_MODEL_INTROSPECTION` 时要求导出，分别返回会话解析后的输入形状（动态维度记为 `0`）与模型自定义元数据 UTF-8 JSON 对象（含结尾 `\0`）；传入空指针或缓冲不足时写回所需数量并返回 `MAA_BACKEND_ERR_BUFFER_TOO_SMALL`。

## 错误缓冲

`err_buf` / `err_cap` 是调用方提供的 UTF-8 缓冲：

- `err_buf == NULL` 或 `err_cap == 0` 时只返回状态码。
- 有容量时必须截断到 `err_cap - 1` 并写入结尾 `\0`。
- 不得写入密钥、token、完整用户路径或其他敏感信息。
- 错误文本只用于日志和诊断，调用方不得依赖固定措辞。

## 线程模型

| 操作 | 线程约束 |
| --- | --- |
| 身份函数 | 任意线程；不依赖 `init` |
| `init` / `shutdown` | 宿主串行调用；扩展不得并发执行 |
| `devices` / `probe` / `device_info` | `init` 后调用；可被不同线程并发调用 |
| `lock_acquire` / `lock_release` | 同一设备、同一线程成对调用 |
| `session_create` / `session_release` | 宿主串行调用；不得与同一句柄的 infer 并发 |
| `session_infer` | 同一句柄串行；不同句柄可并行 |
| `output_free` | 不与同一输出缓冲的 infer 并发 |

扩展内部若使用线程池，必须在 `shutdown` 中 join 或安全 detach；不得让后台线程在库卸载后访问全局状态。

## 版本与布局

- `MAA_BACKEND_ABI_VERSION` 是协议版本，不是扩展包版本。
- 结构体字段顺序、类型宽度、数组容量和函数签名都固定；不得使用 `#pragma pack` 改变布局。
- 不得在 ABI 结构中使用 `bool`、`std::string`、`std::vector`、引用或 C++ 对象。
- 必需导出集合固定为 16 个；缺少任一符号加载失败。新增导出不改变旧函数语义时，仍应评估是否需要新 ABI 版本。
- `library`、`preload` 和 manifest 字段规则由加载器校验；扩展不能依赖未写入 manifest 的隐式文件。

## OpenVINO 参考实现

`MaaOpenVino` 是当前参考实现，直接实现 `MaaBackendApi.h` 定义的通用 C ABI。扩展导出 16 个必需的 `maa_backend_*` 符号以及 `model_introspection` 对应的 2 个可选符号。宿主侧的设备枚举、NPU 探测、锁定与会话调用均按本页的通用契约执行。

## 一致性检查

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <扩展目录> --device CPU
```

检查器覆盖 manifest、路径安全、16 个导出、能力位、`init`、设备枚举、`device_info` 和可选 probe；不覆盖会话推理。会话推理需要按接入指南中的测试步骤单独验证。

## 实现检查清单

- [ ] 16 个函数签名与头文件逐字一致。
- [ ] 所有导出都在 `extern "C"` 内，Windows/Linux 符号可见。
- [ ] 身份、能力、manifest 三者一致。
- [ ] 所有失败路径返回正确状态码并写可选错误缓冲。
- [ ] 所有导出都有异常边界。
- [ ] 输入视图不被保存，输出缓冲所有权清晰。
- [ ] 输出 rank、shape、capacity 不越界。
- [ ] 锁与线程规则满足宿主并发调用。
- [ ] `shutdown` 后没有后台线程或悬空句柄。
- [ ] 通过协议检查、会话测试和负例测试。
