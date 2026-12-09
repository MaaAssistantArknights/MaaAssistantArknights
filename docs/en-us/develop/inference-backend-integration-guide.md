---
order: 11
icon: mdi:book-open-variant
---

# Inference Backend Integration Guide (Experimental)

This guide is for developers adding a native inference backend. It explains how to implement the generic C ABI declared in `MaaBackendApi.h`, package the extension without pulling engine dependencies into the MAA main package, and validate it with the protocol checker. For the per-function contract, see the [Inference Backend ABI Reference](./inference-backend-abi-reference.md); for the protocol summary, see [Inference Backend Protocol](./inference-backend-protocol.md).

::: tip  
The generic ABI is currently version `1` and remains experimental. New backends should implement the generic C ABI declared in `MaaBackendApi.h` directly; the OpenVINO extension exports only the generic symbols.  
:::

## Audience

- Developers who already have a native inference runtime and want to expose it as a separate MAA extension.
- Projects replacing CPU / NPU / GPU inference without modifying the MAA main package or adding engine libraries to it.
- The currently tested targets are Windows x64 and Linux x64. The loader also recognizes `arm64`, but ARM64 is outside the current support commitment.

The host loads the extension, enumerates devices, and schedules sessions. The backend owns model formats, execution providers, device selection, cache layout, and runtime dependencies.

## Current integration point

The generic `BackendPlugin` loader can load any native library that follows the manifest and ABI. In the current branch, however, only the OpenVINO host entry point `OpenVinoPlugin` calls it. A new backend can be developed and validated independently, but automatic selection in the GUI and task chain also needs host-side registry, settings, and configuration migration work. A single extension library cannot provide that by itself.

Do not assume that naming a directory `extensions/<backend_id>` makes the current host discover it automatically. Confirm that the host entry point exists, or include the host-side change in the same contribution.

## Extension layout

Recommended layout:

```text
extensions/
└── example/
    ├── manifest.json
    ├── MaaExampleBackend.dll
    ├── example_runtime.dll
    └── plugins.xml          # optional backend-owned config
```

On Linux, replace `.dll` with `.so`. `manifest.json`, the main library, and every file listed in `preload` must live in the same directory. `library` and `preload` entries are bare filenames: no path separators, drive prefixes, or `..`.

## manifest v1

The manifest is the only entry point the loader recognizes. Minimal example:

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

Field rules:

| Field | Required | Meaning |
| --- | --- | --- |
| `backend_id` | yes | Stable identifier of 1 to 64 characters from `[A-Za-z0-9_-]`; must equal `maa_backend_id()` |
| `library` | yes | Bare main library filename; `.dll` on Windows, `.so` on Linux |
| `backend_abi_version` | yes | Must equal `MAA_BACKEND_ABI_VERSION`, currently `1` |
| `capabilities` | yes | Capability names; must exactly match `maa_backend_capabilities()` |
| `schema_version` | no | Manifest schema version; must be `1` when present |
| `arch` | no | `x64` or `arm64`; when present, must match the host |
| `runtime_version` | no | Runtime version text for logging only |
| `preload` | no | Bare filenames loaded in order before the main library |

Capability names and bits:

| Name | Bit | Meaning |
| --- | --- | --- |
| `onnx` | `1 << 0` | ONNX model sessions |
| `ocr_det` | `1 << 1` | OCR detection models |
| `ocr_rec` | `1 << 2` | OCR recognition models |
| `dynamic_batch` | `1 << 3` | Dynamic batch or dynamic input dimensions |
| `device_info` | `1 << 4` | Device information queries |
| `exclusive_lock` | `1 << 5` | Device requires an exclusive lock |
| `model_introspection` | `1 << 6` | Native input-shape introspection and model metadata queries (requires exporting `maa_backend_session_input_shape` and `maa_backend_session_metadata`) |

Declare only capabilities the backend really implements. The loader rejects a manifest whose capabilities do not match the runtime value; that is safer than guessing capabilities later.

## Implement the 16 exports

Every backend must export these 16 C symbols. Signatures and parameters come from `MaaBackendApi.h`; the reference expands each one.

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

Implementation rules:

- Export with `extern "C"` so names are not mangled; ensure default visibility on Linux.
- Fallible functions return `MaaBackendStatus`; `void` functions catch exceptions internally and return.
- No C++ exception may cross the ABI boundary. `std::string`, `std::vector`, and other C++ types stay internal.
- `maa_backend_id()` returns a static string valid for the process lifetime; do not build a temporary `std::string` per call.
- `maa_backend_abi_version()` returns a compile-time constant, not a runtime-configured value.
- Device IDs, model paths, cache directories, and error text are UTF-8 C strings.

## Build and symbols

Build the backend as its own CMake target and add the generic header directory:

```cmake
add_library(MaaExampleBackend SHARED
    MaaExampleBackend.cpp
)

target_compile_definitions(MaaExampleBackend PRIVATE MAA_BACKEND_EXPORTS)
target_include_directories(MaaExampleBackend PRIVATE
    ${CMAKE_SOURCE_DIR}/src/MaaBackendApi/include
)
```

`MAA_BACKEND_EXPORTS` makes `MaaBackendApi.h` use `__declspec(dllexport)` on Windows. Do not link `MaaCore` into the extension; the generic ABI is a pure C contract and the extension only needs its own runtime dependencies.

Check the export table after building:

```powershell
dumpbin /exports build\bin\RelWithDebInfo\extensions\example\MaaExampleBackend.dll
```

On Linux:

```bash
nm -D --defined-only libMaaExampleBackend.so
```

Confirm all 16 `maa_backend_*` symbols are present and not name-mangled because `extern "C"` was omitted.

## Lifecycle and call order

1. The loader reads the manifest and validates fields, paths, architecture, and preload entries.
2. It preloads `preload` in order, then loads the main library.
3. It resolves all 16 symbols and rechecks ABI version, `backend_id`, and capability bits.
4. After a successful load, the host calls `maa_backend_init()` once; the extension initializes its runtime, reads `backend_config_utf8`, and prepares devices.
5. Device enumeration, device info, probe, locking, and session operations are called only after `init` succeeds.
6. When stopping the backend, the host calls `maa_backend_shutdown()` once; the extension releases sessions, runtime state, and cache handles.

`cache_root_utf8` is a writable cache root supplied by the host and may be `NULL` or empty when disk caching is not used. `backend_config_utf8` may be empty to request backend defaults. Keep cache files under a backend-owned subdirectory; do not write into the MAA installation root.

The generic loader does not call `init` itself. The OpenVINO reference implementation is initialized by `OpenVinoPlugin` after loading. A new backend's host entry point must perform this step explicitly, otherwise later device operations will fail.

## Devices and probe

`maa_backend_devices()` fills a fixed-capacity `MaaBackendDeviceList` with at most `MAA_BACKEND_MAX_DEVICES` entries. Each ID has a 64-byte slot including the terminating `\0`; at most 63 characters are valid. Every returned ID must be accepted by `probe`, `device_info`, locking functions, and `session_create`.

`maa_backend_probe()` must run a small real inference to prove the device works; checking that a driver file exists is not enough. Return `MAA_BACKEND_ERR_PROBE_FAILED` on failure and `MAA_BACKEND_ERR_DEVICE_DISABLED` when the device is disabled. The host may probe CPU and NPU in parallel, so probe must not depend on a global serial lock.

`maa_backend_device_info()` fills `MaaBackendDeviceInfo`; `name`, `driver_version`, and `available` are diagnostic fields. A backend without device-info capability may omit the capability, but it must still export the function.

`maa_backend_mark_device_unavailable()` is a process-local circuit breaker and must not persist to disk. After a hardware or driver failure, the host or backend marks the device; `maa_backend_device_unavailable()` returns non-zero when the device must not be used again in this process.

## Sessions and memory

`maa_backend_session_create()` receives a model path, device ID, optional cache subdirectory, and input shape. Positive shape entries are fixed dimensions; `0` means dynamic; when `model_introspection` is supported, `input_shape == NULL` with `rank == 0` inspects the model's native input shape. On failure, set `*out_handle` to `0`; never leave a half-initialized handle.

`maa_backend_session_infer()` receives an input view owned by the caller; the backend may read it only during that call. `MaaBackendOutputBuffer` must be zero-initialized by the caller; the backend allocates and owns output `data`, and the caller releases it only through `maa_backend_output_free()`.

`maa_backend_output_free()` must accept null and zero-initialized structures and must be repeatable. It clears `data`, `element_count`, `capacity`, and `rank`. If the output rank exceeds `MAA_BACKEND_MAX_OUTPUT_RANK`, return failure instead of writing past `shape`.

A non-zero `caller_holds_lock` means the caller already acquired the device lock through `lock_acquire`; the backend must skip its internal lock. On exclusive devices, acquire and release must be paired on the same thread so thread-bound mutexes are not unlocked from the wrong thread.

A non-zero `abandon_if_exclusive` in `maa_backend_session_release()` means the device may be hung; the backend should abandon waiting and release the session. Use `0` on the normal path.

## Errors and fallback

- Empty arguments, invalid IDs, invalid shapes: `MAA_BACKEND_ERR_INVALID_ARG`.
- Disabled device: `MAA_BACKEND_ERR_DEVICE_DISABLED`.
- Lock timeout: `MAA_BACKEND_ERR_LOCK_TIMEOUT`.
- Model compile/load failure: `MAA_BACKEND_ERR_COMPILE_FAILED`.
- Inference failure: `MAA_BACKEND_ERR_INFER_FAILED`.
- Unsupported device or capability: `MAA_BACKEND_ERR_NOT_SUPPORTED`.
- Initialization failure: `MAA_BACKEND_ERR_INIT_FAILED`.
- Probe failure: `MAA_BACKEND_ERR_PROBE_FAILED`.

`err_buf` / `err_cap` is an optional UTF-8 diagnostic buffer. Implementations must truncate to capacity, terminate with `\0`, and avoid secrets, full model paths, or other sensitive data. Error text is for logs, not a stable API.

When loading, ABI validation, capability validation, or initialization fails, the host closes the extension and falls back to another available backend. The extension must never call `exit`, `abort`, or terminate the host process.

## Packaging and release

- Include only `manifest.json`, the main library, `preload` files, and required runtime components. Do not include PDBs, test caches, or absolute developer paths.
- The main package update must preserve `extensions/`; the extension package must not overwrite `MaaCore.dll` or `libMaaCore.so`.
- Package Windows and Linux separately; filenames, `library`, and `preload` must match the target platform.
- Record the extension package version separately from `MAA_BACKEND_ABI_VERSION`; a protocol version change is not a package version change.
- Test from a clean extraction directory, not only from the development build tree.

## Validation

Run the protocol checker first:

```powershell
python tools/BackendAbiCheck/backend_abi_check.py --extension-dir build\bin\RelWithDebInfo\extensions\example --device CPU
```

A successful run looks like:

```text
BACKEND_ABI_OK id=example abi=1 capabilities=0x11 devices=CPU selected=CPU
```

The checker covers the manifest, path safety, 16 exports, capability bits, init, device enumeration, and optional probe; it does not create inference sessions. Test the session path separately:

1. Create a session with a fixed shape and confirm `out_handle` is non-zero.
2. Infer with known input and confirm `element_count`, `rank`, and `shape` match the model output.
3. Call `output_free` repeatedly and confirm pointers, capacity, and rank are cleared.
4. Release the session and confirm there is no double free or crash.
5. Add negative cases for bad manifest, missing export, ABI mismatch, and capability mismatch; confirm the host rejects the extension instead of crashing.

Finally verify device probing, CPU fallback, GPU/NPU switching, and missing-extension behavior in a real task chain. A protocol check is not a game-chain acceptance test.

## Integration checklist

- [ ] `backend_id` matches the manifest and `maa_backend_id()`; using `backend_id` as the directory name is a packaging convention only.
- [ ] All 16 exports exist as unmangled C symbols.
- [ ] Manifest capabilities exactly match the runtime value.
- [ ] `init` / `shutdown` handle partial initialization and never terminate the host.
- [ ] Every device ID works with all device and session functions.
- [ ] Input views are not retained after the call.
- [ ] Output buffers are backend-owned, freed by `output_free`, and zero-initialization works.
- [ ] No exception crosses the C ABI boundary.
- [ ] The package has no PDBs, absolute paths, or main-package files.
- [ ] Protocol, session, negative, and real-task-chain tests are recorded.
