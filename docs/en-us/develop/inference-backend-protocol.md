---
order: 10
icon: mdi:api
---

# Inference Backend Protocol (Experimental)

This page defines the minimum protocol between the MAA host and a native inference backend extension. The current generic ABI version is `1` and applies to Windows / Linux x64 extensions that implement `MaaBackendApi.h`. The OpenVINO extension is the current reference implementation, not the protocol itself.

See [OpenVINO acceleration](./openvino-acceleration.md) for installation and device selection.

## Goals and boundaries

The protocol covers four concerns:

1. how the host discovers, validates, and loads a backend extension;
2. how the extension exposes devices, capabilities, and inference sessions;
3. who owns input tensors, output buffers, and exclusive device locks;
4. how the host falls back safely on version mismatch, unavailable devices, or load failure.

The protocol does not prescribe model formats, inference engines, UI text, or backend-specific configuration. A backend may use its own runtime, drivers, and cache directory, but must not introduce engine-specific dependencies into the main package.

## manifest v1

`manifest.json` at the extension root is the only entry point. Example:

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

Required fields:

- `backend_id`: a stable identifier of 1 to 64 characters from `[A-Za-z0-9_-]`; the host requires it to match runtime `maa_backend_id()`.
- `library`: the bare DLL / SO filename, without path separators or drive prefixes.

  Use the platform library suffix: `.dll` on Windows and `.so` on Linux. The filename must remain a bare name without a path.  

  The OpenVINO package uses these platform names: Windows `MaaOpenVino.dll`, `openvino.dll`, `openvino_onnx_frontend.dll`, `openvino_intel_cpu_plugin.dll`, `openvino_intel_npu_plugin.dll`, `openvino_intel_npu_compiler.dll`, `tbb12.dll`, `tbbbind_2_5.dll`; Linux `libMaaOpenVino.so`, `libopenvino.so*`, `libopenvino_onnx_frontend.so*`, `libopenvino_intel_cpu_plugin.so*`, `libopenvino_intel_npu_plugin.so*`, `libopenvino_intel_npu_compiler.so*`, `libtbb.so*`, and `libtbbbind*.so*`. Linux uses an empty `preload` array because the shared libraries are resolved from the extension directory.

For a Linux manifest, set the library and preload fields as follows:

```json
{
  "library": "libMaaOpenVino.so",
  "preload": []
}
```

- `backend_abi_version`: must equal `MAA_BACKEND_ABI_VERSION`, currently `1`.
- `capabilities`: capability names; must match runtime `maa_backend_capabilities()` exactly. Valid names are `onnx`, `ocr_det`, `ocr_rec`, `dynamic_batch`, `device_info`, `exclusive_lock`, and `model_introspection` in ABI v1.

Optional fields:

- `schema_version`: manifest schema version; must be `1` when present.
- `arch`: `x64` or `arm64`; if present, it must match the host.

  The current OpenVINO packages in this change target x64 only. `arm64` is valid for a backend only when that backend actually ships matching arm64 binaries.  
- `runtime_version`: runtime version for logging only.
- `preload`: bare filenames loaded in order before the main library; a missing file is logged as a warning rather than skipping the main library.

The loader rejects path traversal, missing required fields, unknown capabilities, ABI mismatch, architecture mismatch, runtime identity mismatch, or any missing required export.

## Required exports

Every generic backend must export these 16 C symbols:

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

When `model_introspection` is declared, the backend must also export `maa_backend_session_input_shape` and `maa_backend_session_metadata`.

The host calls them only with the signatures declared in `MaaBackendApi.h`; it does not guess behavior from filenames, directory names, or backend-specific configuration.

## Lifecycle

1. The loader reads the manifest, validates fields and paths, preloads `preload` entries, and then loads `library`.
2. The loader resolves all 16 symbols and rechecks identity with `maa_backend_abi_version()` and `maa_backend_id()`.
3. After a successful load, the host calls `maa_backend_init()` once; the extension initializes its runtime during that call.
4. Device enumeration, probing, device information, locking, and session operations are called only after a successful `init`.
5. MAA keeps the library loaded so thread-local buffers can be freed at thread exit. Standalone hosts should call `maa_backend_shutdown()` after all calls finish and all buffers and sessions have been released.
6. On load failure, identity mismatch, or capability mismatch, the host closes the library and falls back to another available backend; the extension must not terminate the host during a failure path.

## Memory and threading

- `MaaBackendTensorView.data` is owned by the caller; the extension may read it only during that `session_infer` call.
- `MaaBackendOutputBuffer` must be zero-initialized by the caller. The output `data` is allocated and owned by the extension; the caller may release it only through `maa_backend_output_free()`.
- `maa_backend_output_free()` must accept a null pointer and a zero-initialized structure and must be repeatable; it clears `data`, `element_count`, `capacity`, and `rank`.
- `session_infer` on one session handle is serialized by the extension; different sessions may run concurrently. Device-level exclusive locking is implemented by the backend; the caller expresses ownership through `lock_acquire` / `lock_release`.
- Different sessions can be created and released concurrently. The extension must synchronize shared state.

## Error semantics

- Fallible exports return `MaaBackendStatus`; `MAA_BACKEND_OK` means success and other values follow the header.
- `err_buf` / `err_cap` is an optional UTF-8 diagnostic buffer; implementations must truncate safely, terminate with `\0`, and avoid sensitive data.
- No exception may cross the C ABI boundary. Each export must catch exceptions internally and convert them to a status; `void` exports catch and return.
- Failure must not leave a half-initialized session, a dangling output pointer, or an unreleased device lock.

## Versioning and compatibility

- `MAA_BACKEND_ABI_VERSION` is a protocol version, not the MAA package version; only `1` is frozen today.
- Changing structure layout, function signatures, the required export set, or call semantics is incompatible and requires a new ABI version accepted explicitly by the host.
- Incompatible versions must be rejected and logged; they must not be silently interpreted as an older version.
- Extension packages export only the generic `maa_backend_*` symbols.
- Extension package versions are independent of the protocol version and must be recorded separately.

## Conformance check

The repository provides `tools/BackendAbiCheck/backend_abi_check.py`. It reads the manifest, validates required fields, path safety, capability names, and the export table, and can optionally call capabilities, device enumeration, and probe:

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir <extension-dir> --device CPU
```

Exit code `0` means the protocol check passed; a non-zero code means a manifest, export, or probe failure. The checker does not replace in-game chain testing and does not change the host's production fallback policy.
