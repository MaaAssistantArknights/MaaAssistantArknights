#pragma once

#include <cstddef>
#include <cstdint>

#include "MaaBackendApi.h"

namespace maa_openvino_runtime
{

// Process-local OpenVINO runtime. These functions are internal to MaaOpenVino
// and are not exported; the generic MaaBackendApi entry points in
// MaaBackendAdapter.cpp are the only public surface.
int32_t init(const char* cache_root_utf8, const char* plugins_xml_utf8);
void shutdown();

int32_t probe(const char* device_utf8, const char* probe_model_utf8);
int32_t npu_info(uint32_t* out_driver_version, char* name_buf, size_t name_cap);
int32_t npu_unavailable();
void mark_npu_unavailable(const char* reason_utf8);

MaaBackendStatus npu_lock_acquire(uint32_t timeout_ms);
void npu_lock_release();

MaaBackendStatus compile_static(
    const char* model_path_utf8,
    const char* device_utf8,
    const char* cache_subdir_utf8,
    const int64_t* input_shape,
    size_t rank,
    MaaBackendSessionHandle* out_handle,
    char* exec_device_buf,
    size_t exec_device_cap,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus infer(
    MaaBackendSessionHandle handle,
    const MaaBackendTensorView* input,
    MaaBackendOutputBuffer* output,
    int32_t caller_holds_npu_lock,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus get_session_input_shape(
    MaaBackendSessionHandle handle,
    int64_t* out_shape,
    size_t* in_out_rank,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus get_session_metadata_json(
    MaaBackendSessionHandle handle,
    char* out_json_utf8,
    size_t* in_out_size,
    char* err_buf,
    size_t err_cap);

void output_free(MaaBackendOutputBuffer* output);
void release_model(MaaBackendSessionHandle handle, int32_t abandon_if_npu);

} // namespace maa_openvino_runtime
