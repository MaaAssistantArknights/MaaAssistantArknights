#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#if defined(MAA_BACKEND_EXPORTS) || defined(MAA_OPENVINO_EXPORTS)
#define MAA_BACKEND_API __declspec(dllexport)
#else
#define MAA_BACKEND_API
#endif
#else
#if defined(MAA_BACKEND_EXPORTS) || defined(MAA_OPENVINO_EXPORTS)
#define MAA_BACKEND_API __attribute__((visibility("default")))
#else
#define MAA_BACKEND_API
#endif
#endif

#ifdef __cplusplus
extern "C"
{
#endif

#define MAA_BACKEND_ABI_VERSION 1u

#define MAA_BACKEND_DEVICE_NAME_CAP 128
#define MAA_BACKEND_DEVICE_ID_CAP 64
#define MAA_BACKEND_MAX_DEVICES 16
#define MAA_BACKEND_MAX_OUTPUT_RANK 8

    typedef uint64_t MaaBackendCapabilities;

#define MAA_BACKEND_CAP_ONNX (1ULL << 0)
#define MAA_BACKEND_CAP_OCR_DET (1ULL << 1)
#define MAA_BACKEND_CAP_OCR_REC (1ULL << 2)
#define MAA_BACKEND_CAP_DYNAMIC_BATCH (1ULL << 3)
#define MAA_BACKEND_CAP_DEVICE_INFO (1ULL << 4)
#define MAA_BACKEND_CAP_EXCLUSIVE_LOCK (1ULL << 5)
#define MAA_BACKEND_CAP_MODEL_INTROSPECTION (1ULL << 6)

    typedef enum MaaBackendStatus
    {
        MAA_BACKEND_OK = 0,
        MAA_BACKEND_ERR_INVALID_ARG = 1,
        MAA_BACKEND_ERR_LOCK_TIMEOUT = 2,
        MAA_BACKEND_ERR_COMPILE_FAILED = 3,
        MAA_BACKEND_ERR_INFER_FAILED = 4,
        MAA_BACKEND_ERR_DEVICE_DISABLED = 5,
        MAA_BACKEND_ERR_NOT_SUPPORTED = 6,
        MAA_BACKEND_ERR_INIT_FAILED = 7,
        MAA_BACKEND_ERR_BUFFER_TOO_SMALL = 8,
        MAA_BACKEND_ERR_PROBE_FAILED = 9,
    } MaaBackendStatus;

    typedef uint64_t MaaBackendSessionHandle;

    typedef struct MaaBackendTensorView
    {
        const float* data;
        size_t element_count;
        const int64_t* shape;
        size_t rank;
    } MaaBackendTensorView;

    // The output buffer must be zero-initialised by the caller. data is owned by
    // the backend and may only be freed by maa_backend_output_free.
    typedef struct MaaBackendOutputBuffer
    {
        float* data;
        size_t element_count;
        size_t capacity;
        int64_t shape[MAA_BACKEND_MAX_OUTPUT_RANK];
        size_t rank;
    } MaaBackendOutputBuffer;

    typedef struct MaaBackendDeviceInfo
    {
        char name[MAA_BACKEND_DEVICE_NAME_CAP];
        uint32_t driver_version;
        int32_t available;
        int32_t reserved;
    } MaaBackendDeviceInfo;

    typedef struct MaaBackendDeviceList
    {
        char device_ids[MAA_BACKEND_MAX_DEVICES][MAA_BACKEND_DEVICE_ID_CAP];
        size_t count;
    } MaaBackendDeviceList;

    MAA_BACKEND_API uint32_t maa_backend_abi_version(void);
    MAA_BACKEND_API const char* maa_backend_id(void);
    MAA_BACKEND_API MaaBackendCapabilities maa_backend_capabilities(void);

    // cache_root_utf8 may be NULL or empty when disk caching is not used.
    // backend_config_utf8 is backend-specific; OpenVINO accepts plugins.xml.
    // Hosts with multiple resources may call init/shutdown with reference counting.
    MAA_BACKEND_API MaaBackendStatus
        maa_backend_init(const char* cache_root_utf8, const char* backend_config_utf8, char* err_buf, size_t err_cap);
    MAA_BACKEND_API void maa_backend_shutdown(void);

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_devices(MaaBackendDeviceList* out_devices, char* err_buf, size_t err_cap);
    MAA_BACKEND_API MaaBackendStatus
        maa_backend_probe(const char* device_id_utf8, const char* model_path_utf8, char* err_buf, size_t err_cap);
    MAA_BACKEND_API MaaBackendStatus maa_backend_device_info(
        const char* device_id_utf8,
        MaaBackendDeviceInfo* out_info,
        char* err_buf,
        size_t err_cap);

    // Device-level circuit breaker, used after a hardware/driver failure. The
    // mark is process-local and must not be persisted across runs.
    MAA_BACKEND_API int32_t maa_backend_device_unavailable(const char* device_id_utf8);
    MAA_BACKEND_API void maa_backend_mark_device_unavailable(const char* device_id_utf8, const char* reason_utf8);

    // Acquire an optional exclusive-device lock. Backends without such a device
    // return MAA_BACKEND_OK immediately.
    MAA_BACKEND_API MaaBackendStatus
        maa_backend_lock_acquire(const char* device_id_utf8, uint32_t timeout_ms, char* err_buf, size_t err_cap);
    MAA_BACKEND_API void maa_backend_lock_release(const char* device_id_utf8);

    // input_shape: positive entries are fixed dimensions, 0 marks a dynamic
    // dimension. When input_shape is NULL and rank is 0 (if MAA_BACKEND_CAP_MODEL_INTROSPECTION
    // is supported), the backend inspects the model's native input shape.
    MAA_BACKEND_API MaaBackendStatus maa_backend_session_create(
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

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_infer(
        MaaBackendSessionHandle handle,
        const MaaBackendTensorView* input,
        MaaBackendOutputBuffer* output,
        int32_t caller_holds_lock,
        char* err_buf,
        size_t err_cap);

    MAA_BACKEND_API void maa_backend_output_free(MaaBackendOutputBuffer* output);
    MAA_BACKEND_API void maa_backend_session_release(MaaBackendSessionHandle handle, int32_t abandon_if_exclusive);

    // Optional exports gated by MAA_BACKEND_CAP_MODEL_INTROSPECTION.
    // Query resolved model input shape (dynamic dims reported as 0).
    // If out_shape is NULL or *in_out_rank < rank, sets *in_out_rank and returns MAA_BACKEND_ERR_BUFFER_TOO_SMALL.
    MAA_BACKEND_API MaaBackendStatus maa_backend_session_input_shape(
        MaaBackendSessionHandle handle,
        int64_t* out_shape,
        size_t* in_out_rank,
        char* err_buf,
        size_t err_cap);

    // Query model custom metadata map as a UTF-8 JSON object string (NUL-terminated).
    // in_out_size receives the required byte size including the trailing NUL.
    MAA_BACKEND_API MaaBackendStatus maa_backend_session_metadata(
        MaaBackendSessionHandle handle,
        char* out_json_utf8,
        size_t* in_out_size,
        char* err_buf,
        size_t err_cap);

#ifdef __cplusplus
}
#endif
