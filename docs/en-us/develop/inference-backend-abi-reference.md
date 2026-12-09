---
order: 12
icon: mdi:code-braces
---

# Inference Backend ABI Reference (Experimental)

This page is the normative description of `MaaBackendApi.h` for developers implementing a generic inference backend extension. The header in the repository is the final source of truth; if this page and the header disagree, follow the header. For setup, manifest, and packaging, see the [Inference Backend Integration Guide](./inference-backend-integration-guide.md); for the protocol summary, see [Inference Backend Protocol](./inference-backend-protocol.md).

::: warning  
The current ABI version is `1`. Changing structure layout, function signatures, the required export set, or call semantics incompatibly requires a new `MAA_BACKEND_ABI_VERSION`; the host must never read a new library using an old layout.  
:::

## Header and export macro

Define the export macro before including the header:

```c
#define MAA_BACKEND_EXPORTS
#include "MaaBackendApi.h"
```

`MaaBackendApi.h` expands `MAA_BACKEND_API` to `__declspec(dllexport)` on Windows and `__attribute__((visibility("default")))` on Linux. Every export must be inside an `extern "C"` block. A C++ implementation may include its own runtime headers, but must not put C++ types in ABI signatures.

## Constants

| Name | Value | Meaning |
| --- | --- | --- |
| `MAA_BACKEND_ABI_VERSION` | `1u` | Generic ABI version |
| `MAA_BACKEND_DEVICE_NAME_CAP` | `128` | Device name character capacity |
| `MAA_BACKEND_DEVICE_ID_CAP` | `64` | Device ID character capacity |
| `MAA_BACKEND_MAX_DEVICES` | `16` | Maximum device-list entries |
| `MAA_BACKEND_MAX_OUTPUT_RANK` | `8` | Maximum output shape rank |

`MAA_BACKEND_DEVICE_NAME_CAP` and `MAA_BACKEND_DEVICE_ID_CAP` include the terminating `\0`; writes must reserve that byte.

## Base types

### `MaaBackendCapabilities`

A `uint64_t` bitset. Current definitions:

| Macro | Bit | Meaning |
| --- | --- | --- |
| `MAA_BACKEND_CAP_ONNX` | `1 << 0` | ONNX model sessions |
| `MAA_BACKEND_CAP_OCR_DET` | `1 << 1` | OCR detection |
| `MAA_BACKEND_CAP_OCR_REC` | `1 << 2` | OCR recognition |
| `MAA_BACKEND_CAP_DYNAMIC_BATCH` | `1 << 3` | Dynamic batch / dynamic dimensions |
| `MAA_BACKEND_CAP_DEVICE_INFO` | `1 << 4` | Device information |
| `MAA_BACKEND_CAP_EXCLUSIVE_LOCK` | `1 << 5` | Device exclusive locking |
| `MAA_BACKEND_CAP_MODEL_INTROSPECTION` | `1 << 6` | Native input-shape introspection and model metadata queries |

Capability bits must exactly match the manifest `capabilities` array; the loader rejects a mismatch.

### `MaaBackendStatus`

| Value | Name | Meaning |
| --- | --- | --- |
| `0` | `MAA_BACKEND_OK` | Success |
| `1` | `MAA_BACKEND_ERR_INVALID_ARG` | Null argument, invalid ID, invalid shape, etc. |
| `2` | `MAA_BACKEND_ERR_LOCK_TIMEOUT` | Device lock timeout |
| `3` | `MAA_BACKEND_ERR_COMPILE_FAILED` | Model read, compile, or session creation failure |
| `4` | `MAA_BACKEND_ERR_INFER_FAILED` | Inference failure |
| `5` | `MAA_BACKEND_ERR_DEVICE_DISABLED` | Device is disabled |
| `6` | `MAA_BACKEND_ERR_NOT_SUPPORTED` | Unsupported device or capability |
| `7` | `MAA_BACKEND_ERR_INIT_FAILED` | Runtime initialization failure |
| `8` | `MAA_BACKEND_ERR_BUFFER_TOO_SMALL` | Output/diagnostic buffer too small; reserved |
| `9` | `MAA_BACKEND_ERR_PROBE_FAILED` | Probe failure |

Status values are a cross-language contract. Do not add undefined values. A new status is an ABI change and must be reflected in the header and host mapping.

### `MaaBackendSessionHandle`

An opaque `uint64_t` handle. `0` is invalid. A backend may allocate any non-zero handle, but it must become invalid after `session_release`. Handles are not pointers and must not be dereferenced.

### `MaaBackendTensorView`

| Field | Type | Meaning |
| --- | --- | --- |
| `data` | `const float*` | Input data owned by the caller |
| `element_count` | `size_t` | Total element count |
| `shape` | `const int64_t*` | Dimension array owned by the caller |
| `rank` | `size_t` | Dimension count; must be greater than `0` |

The backend may read the view only during that `session_infer` call. Do not retain the pointers for later calls.

### `MaaBackendOutputBuffer`

| Field | Type | Meaning |
| --- | --- | --- |
| `data` | `float*` | Output data allocated and owned by the backend |
| `element_count` | `size_t` | Actual output element count |
| `capacity` | `size_t` | Allocated capacity in elements |
| `shape` | `int64_t[8]` | Output dimensions |
| `rank` | `size_t` | Output rank; must be at most `8` |

The caller must zero the entire structure first. If `capacity` is too small, allocate a new buffer successfully before freeing the old pointer; a `bad_alloc` must not leave a dangling pointer. The caller releases the buffer only through `maa_backend_output_free()`.

### `MaaBackendDeviceInfo`

| Field | Type | Meaning |
| --- | --- | --- |
| `name` | `char[128]` | UTF-8 display name, including terminating `\0` |
| `driver_version` | `uint32_t` | Numeric driver version; `0` when unknown |
| `available` | `int32_t` | Non-zero when currently available |
| `reserved` | `int32_t` | Reserved; write `0` |

### `MaaBackendDeviceList`

| Field | Type | Meaning |
| --- | --- | --- |
| `device_ids` | `char[16][64]` | Device IDs, each including terminating `\0` |
| `count` | `size_t` | Valid entry count, at most `16` |

## Export signatures

These v1 signatures must match exactly; parameter names are descriptive only.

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

/* Optional exports gated by MAA_BACKEND_CAP_MODEL_INTROSPECTION */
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

## Identity functions

### `maa_backend_abi_version`

- Arguments: none.
- Returns: the compile-time constant `MAA_BACKEND_ABI_VERSION`.
- Called during load and from any thread before or after `init`.
- Must not read configuration or runtime state.

### `maa_backend_id`

- Arguments: none.
- Returns: a static string valid for the process lifetime.
- Must exactly match manifest `backend_id` and the host's expected ID; only `[A-Za-z0-9_-]`, 1 to 64 characters.
- No status code: a null or invalid ID makes the loader reject the extension.

### `maa_backend_capabilities`

- Arguments: none.
- Returns: the capability bitset.
- Must exactly match manifest `capabilities`; never advertise an unimplemented capability.
- Called during load and from any thread before or after `init`.

## Lifecycle functions

### `maa_backend_init`

Arguments:

- `cache_root_utf8`: writable cache root supplied by the host; must not be empty. The backend may create its own subdirectory.
- `backend_config_utf8`: optional backend configuration path in UTF-8; empty means defaults.
- `err_buf` / `err_cap`: optional diagnostic buffer.

Returns: `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_INIT_FAILED`, or `MAA_BACKEND_ERR_INVALID_ARG`.

Rules:

- The host calls it once after a successful load; the backend must finish runtime initialization before device and session calls work.
- On partial failure, roll back created runtime objects and threads; do not leave background threads.
- The host may call `shutdown` after a failed `init`; `shutdown` must handle partial initialization safely.

### `maa_backend_shutdown`

- Arguments: none.
- Returns: nothing.
- Releases all sessions, requests, models, threads, and runtime state. It may be called after a failed `init`; repeated calls must be safe.
- Must not call host callbacks or wait on host locks.

## Device functions

### `maa_backend_devices`

- `out_devices`: caller-provided structure; the function must clear it before filling.
- `count`: valid entries, `0` to `MAA_BACKEND_MAX_DEVICES`.
- Every device ID must be accepted by `probe`, `device_info`, `lock_*`, and `session_create`.
- Returns `MAA_BACKEND_OK` or `MAA_BACKEND_ERR_INVALID_ARG`. An empty list may return success; the host decides fallback.

### `maa_backend_probe`

- `device_id_utf8`: an ID from `devices`; must not be empty.
- `model_path_utf8`: probe model path; must not be empty. Use a small model to avoid blocking startup.
- Returns `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_PROBE_FAILED`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, or `MAA_BACKEND_ERR_INVALID_ARG`.
- Must perform a real compile/inference, not just check file existence. The host may call it concurrently for CPU and NPU; do not depend on a global serial lock.

### `maa_backend_device_info`

- `out_info`: caller-provided structure; clear it before filling.
- Fill `name`, `driver_version`, and `available`; write `0` to `reserved`.
- Returns `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_NOT_SUPPORTED`, or `MAA_BACKEND_ERR_INVALID_ARG`.
- If the backend does not advertise `device_info`, the host should not call it; the symbol is still required.

### `maa_backend_device_unavailable`

- Returns `0` when available, non-zero when disabled.
- The breaker is process-local; do not persist it or share it across processes. It resets on process restart.
- Must not throw; when unsure, return non-zero conservatively.

### `maa_backend_mark_device_unavailable`

- `reason_utf8` is for logging and may be empty.
- Marks only the current process; never persist.
- Must not terminate the process or force-release a running session; the host decides fallback.

## Lock functions

### `maa_backend_lock_acquire`

- `timeout_ms`: `0` means backend default; otherwise milliseconds.
- Returns `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_LOCK_TIMEOUT`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, `MAA_BACKEND_ERR_NOT_SUPPORTED`, or `MAA_BACKEND_ERR_INVALID_ARG`.
- A backend without exclusive locking may return `MAA_BACKEND_OK` immediately.
- Acquire and release must be paired on the same thread; do not release a thread-bound mutex from another thread.

### `maa_backend_lock_release`

- Releases a lock acquired by `lock_acquire`.
- Must return safely when no lock is held; must not throw.
- A backend without exclusive locking implements it as a no-op.

## Session functions

### `maa_backend_session_create`

Arguments:

- `model_path_utf8`: model path; must not be empty. The backend defines the format.
- `device_id_utf8`: a device ID from `devices`.
- `cache_subdir_utf8`: optional cache subdirectory; reject absolute paths and traversal.
- `input_shape` / `rank`: positive entries are fixed dimensions, `0` is dynamic, and `rank` must be greater than `0`.
- `out_handle`: output handle; set to `0` on failure.
- `exec_device_buf` / `exec_device_cap`: optional actual-device summary such as `CPU` or `NPU`; truncate if capacity is insufficient.
- `err_buf` / `err_cap`: optional error buffer.

Returns `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_COMPILE_FAILED`, `MAA_BACKEND_ERR_INVALID_ARG`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, or `MAA_BACKEND_ERR_LOCK_TIMEOUT`.

Creation failure must not leave a half-initialized session. Dynamic-shape support must match `MAA_BACKEND_CAP_DYNAMIC_BATCH`.

### `maa_backend_session_infer`

Arguments:

- `handle`: non-zero session handle.
- `input`: tensor view; `data` and `shape` must not be null, and `rank` must be greater than `0`.
- `output`: caller-zero-initialized output buffer; the backend may reuse existing `data` or reallocate.
- `caller_holds_lock`: non-zero means the caller already holds the device lock and the backend should skip its internal lock; zero lets the backend acquire it.
- `err_buf` / `err_cap`: optional error buffer.

Returns `MAA_BACKEND_OK`, `MAA_BACKEND_ERR_INFER_FAILED`, `MAA_BACKEND_ERR_INVALID_ARG`, `MAA_BACKEND_ERR_DEVICE_DISABLED`, or `MAA_BACKEND_ERR_LOCK_TIMEOUT`.

Rules:

- `element_count` must equal the product of `shape`; validate it and return `MAA_BACKEND_ERR_INVALID_ARG` on mismatch.
- If output rank exceeds `8`, return `MAA_BACKEND_ERR_INFER_FAILED`; never write past `shape`.
- Reallocation must allocate successfully before freeing the old `data`; on failure the old buffer must remain safe to free.
- Infer on one handle is serialized by the backend; different handles may run concurrently. Output buffers must not be shared across concurrent calls.

### `maa_backend_output_free`

- Accepts `NULL` and zero-initialized structures.
- Frees backend-owned `data`, then clears `data`, `element_count`, `capacity`, and `rank`.
- Repeatable. Must not free caller-owned input memory.
- Must not throw.

### `maa_backend_session_release`

- `handle`: `0` or an already invalid handle returns safely.
- `abandon_if_exclusive`: non-zero means the device may be hung; abandon waiting and release the session. Use `0` normally.
- The handle becomes invalid after release; do not access it after `shutdown`.
- Must not throw.

### `maa_backend_session_input_shape` / `maa_backend_session_metadata`

Optional exports required when `MAA_BACKEND_CAP_MODEL_INTROSPECTION` is declared. They query the resolved model input shape (`0` for dynamic dims) and the custom model metadata UTF-8 JSON object string (including the trailing `\0`). When the output pointer is null or capacity is insufficient, they write the required size and return `MAA_BACKEND_ERR_BUFFER_TOO_SMALL`.

## Error buffer

`err_buf` / `err_cap` is a caller-provided UTF-8 buffer:

- With `err_buf == NULL` or `err_cap == 0`, return only a status code.
- With capacity, truncate to `err_cap - 1` and terminate with `\0`.
- Never write secrets, tokens, full user paths, or other sensitive data.
- Error text is for logs and diagnostics; callers must not parse fixed wording.

## Threading model

| Operation | Thread constraint |
| --- | --- |
| Identity functions | Any thread; do not depend on `init` |
| `init` / `shutdown` | Host serializes; extension must not run concurrently |
| `devices` / `probe` / `device_info` | After `init`; may be called concurrently from different threads |
| `lock_acquire` / `lock_release` | Same device and same thread, paired |
| `session_create` / `session_release` | Host serializes; must not overlap infer on the same handle |
| `session_infer` | Serialized per handle; different handles may run concurrently |
| `output_free` | Must not overlap infer on the same output buffer |

If the extension uses a thread pool, join or safely detach it in `shutdown`; background threads must not touch global state after the library is unloaded.

## Version and layout

- `MAA_BACKEND_ABI_VERSION` is a protocol version, not an extension package version.
- Structure field order, type widths, array capacities, and function signatures are fixed; do not use `#pragma pack` to change layout.
- Do not use `bool`, `std::string`, `std::vector`, references, or C++ objects in ABI structures.
- The required export set is fixed at 16 symbols; any missing symbol fails loading. Adding exports without changing old semantics still requires an ABI-version review.
- `library`, `preload`, and manifest fields are validated by the loader; never depend on implicit files not listed in the manifest.

## OpenVINO reference implementation

`MaaOpenVino` is the current reference implementation and implements the generic C ABI declared in `MaaBackendApi.h` directly. The extension exports the 16 required `maa_backend_*` symbols plus the 2 `model_introspection` symbols. Host-side device enumeration, NPU probing, locking, and session calls follow the generic contract in this document.

## Conformance check

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <extension-dir> --device CPU
```

The checker covers the manifest, path safety, 16 exports, capability bits, `init`, device enumeration, `device_info`, and optional probe; it does not cover session inference. Test session inference separately using the steps in the integration guide.

## Implementation checklist

- [ ] All 16 signatures match the header exactly.
- [ ] All exports are inside `extern "C"` and have Windows/Linux visibility.
- [ ] Identity, capabilities, and manifest agree.
- [ ] Every failure path returns the correct status and writes the optional error buffer.
- [ ] Every export has an exception boundary.
- [ ] Input views are not retained; output ownership is clear.
- [ ] Output rank, shape, and capacity stay in bounds.
- [ ] Locking and threading satisfy host concurrency.
- [ ] No background threads or dangling handles remain after `shutdown`.
- [ ] Protocol, session, and negative tests pass.
