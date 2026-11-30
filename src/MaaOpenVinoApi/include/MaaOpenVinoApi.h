#pragma once

#include <stddef.h>
#include <stdint.h>

#include "MaaBackendApi.h"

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

    // Legacy OpenVINO ABI v2. Types alias the neutral backend contract so the
    // same plugin can implement both without duplicating layouts. Numeric
    // status values and exported function names remain unchanged.
    typedef MaaBackendSessionHandle MaaOvModelHandle;
    typedef MaaBackendStatus MaaOvStatus;
    typedef MaaBackendTensorView MaaOvTensorView;
    typedef MaaBackendOutputBuffer MaaOvOutputBuffer;

#define MAA_OV_OK MAA_BACKEND_OK
#define MAA_OV_ERR_INVALID_ARG MAA_BACKEND_ERR_INVALID_ARG
#define MAA_OV_ERR_LOCK_TIMEOUT MAA_BACKEND_ERR_LOCK_TIMEOUT
#define MAA_OV_ERR_COMPILE_FAILED MAA_BACKEND_ERR_COMPILE_FAILED
#define MAA_OV_ERR_INFER_FAILED MAA_BACKEND_ERR_INFER_FAILED
#define MAA_OV_ERR_NPU_DISABLED MAA_BACKEND_ERR_DEVICE_DISABLED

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
