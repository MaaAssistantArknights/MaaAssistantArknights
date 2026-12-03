#pragma once

#include <cstddef>
#include <cstdint>

#include "MaaBackendApi.h"

namespace asst
{

// A backend is out-of-process native code that MaaCore loads from extensions/, so everything it writes into a
// MaaBackendOutputBuffer (rank, each dimension, element_count) is input the host has to check before it sizes a
// copy, wraps the pointer in a cv::Mat, or bounds a CTC decode loop.

// Product of `rank` positive dimensions. Rejects a rank that would read past MaaBackendOutputBuffer::shape,
// non-positive dimensions and an overflowing product.
// Note on the upper bound: a positive int64 always fits in size_t, so there is deliberately no
// `dim > static_cast<int64_t>(SIZE_MAX)` test here - that cast is -1 and would reject every shape.
inline bool backend_dims_product(const int64_t* shape, size_t rank, size_t& out_count)
{
    if (shape == nullptr || rank > MAA_BACKEND_MAX_OUTPUT_RANK) {
        return false;
    }

    size_t total = 1;
    for (size_t i = 0; i < rank; ++i) {
        if (shape[i] <= 0) {
            return false;
        }
        const size_t dim = static_cast<size_t>(shape[i]);
        if (total > SIZE_MAX / dim) {
            return false;
        }
        total *= dim;
    }

    out_count = total;
    return true;
}

inline bool backend_rank_valid(size_t rank)
{
    return rank <= MAA_BACKEND_MAX_OUTPUT_RANK;
}

// 64 Mi floats (256 MB) is far above every model MAA ships - the largest output is the 960x960 OCR detection map,
// about 0.9 Mi floats - while still refusing a shape no real allocation could back.
inline constexpr size_t kBackendMaxOutputElements = 64ull * 1024ull * 1024ull;

// Checks that an output buffer a backend just filled describes itself: a rank inside the ABI array, positive
// dimensions, a size the host is willing to copy, and a data block that really holds product(shape) floats.
// The reported element_count may be larger than the shape, never smaller.
inline bool backend_output_consistent(const MaaBackendOutputBuffer& buf, size_t& out_count)
{
    if (!backend_dims_product(buf.shape, buf.rank, out_count)) {
        return false;
    }
    if (out_count > kBackendMaxOutputElements) {
        return false;
    }
    if (out_count == 0) {
        return buf.data == nullptr || buf.element_count == 0;
    }
    return buf.data != nullptr && buf.element_count >= out_count && buf.capacity >= out_count;
}

// Which failures describe the device rather than the model put on it. The NPU flag is process-wide and lasts for
// the whole run, so only these may trip it: a model this device cannot compile is the model's problem, and
// disabling the device for it would move every unrelated session off healthy hardware.
inline bool backend_status_is_device_health(MaaBackendStatus status) noexcept
{
    switch (status) {
    case MAA_BACKEND_ERR_DEVICE_DISABLED:
    case MAA_BACKEND_ERR_LOCK_TIMEOUT:
    case MAA_BACKEND_ERR_INIT_FAILED:
        return true;
    default:
        return false;
    }
}

} // namespace asst
