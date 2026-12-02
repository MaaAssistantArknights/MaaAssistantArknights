#define MAA_OPENVINO_EXPORTS

#include "MaaBackendApi.h"
#include "MaaOpenVinoRuntime.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace maa_backend_detail
{
constexpr const char* BackendId = "openvino";
const volatile uint32_t AbiVersion = MAA_BACKEND_ABI_VERSION;
constexpr MaaBackendCapabilities Capabilities =
    MAA_BACKEND_CAP_ONNX | MAA_BACKEND_CAP_OCR_DET | MAA_BACKEND_CAP_OCR_REC | MAA_BACKEND_CAP_DYNAMIC_BATCH |
    MAA_BACKEND_CAP_DEVICE_INFO | MAA_BACKEND_CAP_EXCLUSIVE_LOCK | MAA_BACKEND_CAP_MODEL_INTROSPECTION;

void write_error(char* buf, size_t cap, const char* message) noexcept
{
    if (!buf || cap == 0) {
        return;
    }
    std::snprintf(buf, cap, "%s", message ? message : "");
}

bool device_is_npu(std::string_view device) noexcept
{
    return device.starts_with("NPU");
}

bool device_is_cpu(std::string_view device) noexcept
{
    return device == "CPU";
}

MaaBackendStatus invalid_argument(char* err_buf, size_t err_cap, const char* message) noexcept
{
    write_error(err_buf, err_cap, message);
    return MAA_BACKEND_ERR_INVALID_ARG;
}
} // namespace maa_backend_detail

using namespace maa_backend_detail;

extern "C"
{
    MAA_BACKEND_API uint32_t maa_backend_abi_version(void)
    {
        return AbiVersion;
    }

    MAA_BACKEND_API const char* maa_backend_id(void)
    {
        return BackendId;
    }

    MAA_BACKEND_API MaaBackendCapabilities maa_backend_capabilities(void)
    {
        return Capabilities;
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_init(const char* cache_root_utf8, const char* backend_config_utf8, char* err_buf, size_t err_cap)
    {
        try {
            if (maa_openvino_runtime::init(cache_root_utf8, backend_config_utf8) != 1) {
                write_error(err_buf, err_cap, "OpenVINO init failed");
                return MAA_BACKEND_ERR_INIT_FAILED;
            }
            return MAA_BACKEND_OK;
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO init threw an exception");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
    }

    MAA_BACKEND_API void maa_backend_shutdown(void)
    {
        try {
            maa_openvino_runtime::shutdown();
        }
        catch (...) {
            // No exception may cross the C ABI boundary.
        }
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_devices(MaaBackendDeviceList* out_devices, char* err_buf, size_t err_cap)
    {
        if (!out_devices) {
            return invalid_argument(err_buf, err_cap, "out_devices is null");
        }
        std::memset(out_devices, 0, sizeof(*out_devices));
        std::snprintf(out_devices->device_ids[0], MAA_BACKEND_DEVICE_ID_CAP, "%s", "CPU");
        std::snprintf(out_devices->device_ids[1], MAA_BACKEND_DEVICE_ID_CAP, "%s", "NPU");
        out_devices->count = 2;
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_probe(const char* device_id_utf8, const char* model_path_utf8, char* err_buf, size_t err_cap)
    {
        try {
            if (!device_id_utf8 || device_id_utf8[0] == '\0') {
                return invalid_argument(err_buf, err_cap, "device_id_utf8 is empty");
            }
            if (!model_path_utf8 || model_path_utf8[0] == '\0') {
                return invalid_argument(err_buf, err_cap, "model_path_utf8 is empty");
            }
            if (device_is_npu(device_id_utf8) && maa_openvino_runtime::npu_unavailable() != 0) {
                write_error(err_buf, err_cap, "NPU is disabled for this process");
                return MAA_BACKEND_ERR_DEVICE_DISABLED;
            }
            if (maa_openvino_runtime::probe(device_id_utf8, model_path_utf8) == 1) {
                return MAA_BACKEND_OK;
            }
            write_error(err_buf, err_cap, "OpenVINO probe failed");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO probe threw an exception");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_device_info(
        const char* device_id_utf8,
        MaaBackendDeviceInfo* out_info,
        char* err_buf,
        size_t err_cap)
    {
        try {
            if (!device_id_utf8 || device_id_utf8[0] == '\0') {
                return invalid_argument(err_buf, err_cap, "device_id_utf8 is empty");
            }
            if (!out_info) {
                return invalid_argument(err_buf, err_cap, "out_info is null");
            }
            std::memset(out_info, 0, sizeof(*out_info));
            if (device_is_cpu(device_id_utf8)) {
                std::snprintf(out_info->name, sizeof(out_info->name), "%s", "CPU");
                out_info->available = 1;
                return MAA_BACKEND_OK;
            }
            if (!device_is_npu(device_id_utf8)) {
                write_error(err_buf, err_cap, "unsupported OpenVINO device");
                return MAA_BACKEND_ERR_NOT_SUPPORTED;
            }
            const int32_t npu_info_status =
                maa_openvino_runtime::npu_info(&out_info->driver_version, out_info->name, sizeof(out_info->name));
            out_info->available = (npu_info_status != 0 && maa_openvino_runtime::npu_unavailable() == 0) ? 1 : 0;
            return MAA_BACKEND_OK;
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO device info threw an exception");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
    }

    MAA_BACKEND_API int32_t maa_backend_device_unavailable(const char* device_id_utf8)
    {
        try {
            if (!device_id_utf8 || !device_is_npu(device_id_utf8)) {
                return 0;
            }
            return maa_openvino_runtime::npu_unavailable() != 0 ? 1 : 0;
        }
        catch (...) {
            return 1;
        }
    }

    MAA_BACKEND_API void maa_backend_mark_device_unavailable(const char* device_id_utf8, const char* reason_utf8)
    {
        try {
            if (device_id_utf8 && device_is_npu(device_id_utf8)) {
                maa_openvino_runtime::mark_npu_unavailable(reason_utf8);
            }
        }
        catch (...) {
            // No exception may cross the C ABI boundary.
        }
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_lock_acquire(const char* device_id_utf8, uint32_t timeout_ms, char* err_buf, size_t err_cap)
    {
        try {
            if (!device_id_utf8 || device_id_utf8[0] == '\0') {
                return invalid_argument(err_buf, err_cap, "device_id_utf8 is empty");
            }
            if (device_is_npu(device_id_utf8)) {
                return maa_openvino_runtime::npu_lock_acquire(timeout_ms);
            }
            if (device_is_cpu(device_id_utf8)) {
                return MAA_BACKEND_OK;
            }
            write_error(err_buf, err_cap, "unsupported OpenVINO device");
            return MAA_BACKEND_ERR_NOT_SUPPORTED;
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO lock acquire threw an exception");
            return MAA_BACKEND_ERR_LOCK_TIMEOUT;
        }
    }

    MAA_BACKEND_API void maa_backend_lock_release(const char* device_id_utf8)
    {
        try {
            if (device_id_utf8 && device_is_npu(device_id_utf8)) {
                maa_openvino_runtime::npu_lock_release();
            }
        }
        catch (...) {
            // No exception may cross the C ABI boundary.
        }
    }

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
        size_t err_cap)
    {
        try {
            if (!model_path_utf8 || model_path_utf8[0] == '\0') {
                return invalid_argument(err_buf, err_cap, "model_path_utf8 is empty");
            }
            if (!device_id_utf8 || device_id_utf8[0] == '\0') {
                return invalid_argument(err_buf, err_cap, "device_id_utf8 is empty");
            }
            if ((input_shape == nullptr) != (rank == 0)) {
                return invalid_argument(err_buf, err_cap, "input_shape and rank must both be empty or non-empty");
            }
            if (!out_handle) {
                return invalid_argument(err_buf, err_cap, "out_handle is null");
            }
            *out_handle = 0;
            return maa_openvino_runtime::compile_static(
                model_path_utf8,
                device_id_utf8,
                cache_subdir_utf8,
                input_shape,
                rank,
                out_handle,
                exec_device_buf,
                exec_device_cap,
                err_buf,
                err_cap);
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO session create threw an exception");
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_infer(
        MaaBackendSessionHandle handle,
        const MaaBackendTensorView* input,
        MaaBackendOutputBuffer* output,
        int32_t caller_holds_lock,
        char* err_buf,
        size_t err_cap)
    {
        try {
            if (!input || !output) {
                return invalid_argument(err_buf, err_cap, "input or output is null");
            }
            return maa_openvino_runtime::infer(handle, input, output, caller_holds_lock, err_buf, err_cap);
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO inference threw an exception");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_input_shape(
        MaaBackendSessionHandle handle,
        int64_t* out_shape,
        size_t* in_out_rank,
        char* err_buf,
        size_t err_cap)
    {
        try {
            return maa_openvino_runtime::get_session_input_shape(handle, out_shape, in_out_rank, err_buf, err_cap);
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO session input shape threw an exception");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_metadata(
        MaaBackendSessionHandle handle,
        char* out_json_utf8,
        size_t* in_out_size,
        char* err_buf,
        size_t err_cap)
    {
        try {
            return maa_openvino_runtime::get_session_metadata_json(
                handle,
                out_json_utf8,
                in_out_size,
                err_buf,
                err_cap);
        }
        catch (...) {
            write_error(err_buf, err_cap, "OpenVINO session metadata threw an exception");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }

    MAA_BACKEND_API void maa_backend_output_free(MaaBackendOutputBuffer* output)
    {
        try {
            maa_openvino_runtime::output_free(output);
        }
        catch (...) {
            // No exception may cross the C ABI boundary.
        }
    }

    MAA_BACKEND_API void maa_backend_session_release(MaaBackendSessionHandle handle, int32_t abandon_if_exclusive)
    {
        try {
            maa_openvino_runtime::release_model(handle, abandon_if_exclusive);
        }
        catch (...) {
            // No exception may cross the C ABI boundary.
        }
    }
} // extern "C"
