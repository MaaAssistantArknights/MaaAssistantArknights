#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#ifdef MAA_OPENVINO_EXPORTS
#define MAA_OV_API __declspec(dllexport)
#else
#define MAA_OV_API
#endif
#else
#ifdef MAA_OPENVINO_EXPORTS
#define MAA_OV_API __attribute__((visibility("default")))
#else
#define MAA_OV_API
#endif
#endif

#ifdef __cplusplus
extern "C"
{
#endif

#define MAA_OV_ABI_VERSION 2u

    typedef uint64_t MaaOvModelHandle;

    typedef enum MaaOvStatus
    {
        MAA_OV_OK = 0,
        MAA_OV_ERR_INVALID_ARG = 1,
        MAA_OV_ERR_LOCK_TIMEOUT = 2,
        MAA_OV_ERR_COMPILE_FAILED = 3,
        MAA_OV_ERR_INFER_FAILED = 4,
        MAA_OV_ERR_NPU_DISABLED = 5,
    } MaaOvStatus;

    typedef struct MaaOvTensorView
    {
        const float* data;
        size_t element_count;
        const int64_t* shape;
        size_t rank;
    } MaaOvTensorView;

    typedef struct MaaOvOutputBuffer
    {
        float* data;
        size_t element_count;
        size_t capacity;
        int64_t shape[8];
        size_t rank;
    } MaaOvOutputBuffer;

    MAA_OV_API uint32_t maa_ov_abi_version(void);
    MAA_OV_API int32_t maa_ov_init(const char* cache_root_utf8, const char* plugins_xml_utf8);
    MAA_OV_API void maa_ov_shutdown(void);

    MAA_OV_API int32_t maa_ov_probe(const char* device_utf8, const char* probe_model_utf8);
    MAA_OV_API int32_t maa_ov_npu_info(uint32_t* out_driver_version, char* name_buf, size_t name_cap);
    MAA_OV_API int32_t maa_ov_npu_unavailable(void);
    MAA_OV_API void maa_ov_mark_npu_unavailable(const char* reason_utf8);

    MAA_OV_API MaaOvStatus maa_ov_npu_lock_acquire(uint32_t timeout_ms);
    MAA_OV_API void maa_ov_npu_lock_release(void);

    // input_shape: positive entries are fixed dimensions, 0 marks a dynamic
    // dimension. Dynamic dimensions are supported on CPU only; NPU requires a
    // fully static shape.
    MAA_OV_API MaaOvStatus maa_ov_compile_static(
        const char* model_path_utf8,
        const char* device_utf8,
        const char* cache_subdir_utf8,
        const int64_t* input_shape,
        size_t rank,
        MaaOvModelHandle* out_handle,
        char* exec_device_buf,
        size_t exec_device_cap,
        char* err_buf,
        size_t err_cap);

    // output must be zero-initialized. The plugin owns output->data and may
    // grow it; the host must release it only with maa_ov_output_free, which
    // clears the buffer. Never free output->data directly or reuse it across
    // plugins.
    MAA_OV_API MaaOvStatus maa_ov_infer(
        MaaOvModelHandle handle,
        const MaaOvTensorView* input,
        MaaOvOutputBuffer* output,
        int32_t caller_holds_npu_lock,
        char* err_buf,
        size_t err_cap);

    MAA_OV_API void maa_ov_output_free(MaaOvOutputBuffer* output);
    MAA_OV_API void maa_ov_release_model(MaaOvModelHandle handle, int32_t abandon_if_npu);

#ifdef __cplusplus
}
#endif
