#pragma once

#ifdef __ANDROID__

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>

#include <ncnn/allocator.h>
#include <ncnn/cpu.h>
#include <ncnn/option.h>

#include "Utils/Logger.hpp"

namespace asst::ncnn_helper
{

inline constexpr int kMaxCpuThreads = 4;
inline constexpr int kOpenmpBlocktimeMs = 2;

inline int default_cpu_threads() noexcept
{
    const int count = ncnn::get_cpu_count();
    return count <= 2 ? 1 : count <= 4 ? 2 : kMaxCpuThreads;
}

inline void configure_cpu_fp32_options(ncnn::Option& opt, int num_threads) noexcept
{
    opt.use_vulkan_compute = false;
    opt.num_threads = num_threads;
    opt.openmp_blocktime = kOpenmpBlocktimeMs;
    opt.use_fp16_packed = false;
    opt.use_fp16_storage = false;
    opt.use_fp16_arithmetic = false;
}

template <typename Fn>
inline bool parallel_for_with_pools(std::size_t count, [[maybe_unused]] int max_threads, Fn&& fn)
{
    if (count == 0) {
        return true;
    }
#ifdef _OPENMP
    if (count >= 2 && max_threads > 1) {
        const int workers = std::min<int>(max_threads, static_cast<int>(count));
        std::atomic<std::size_t> next_idx { 0 };
        std::atomic<bool> ok { true };
#pragma omp parallel num_threads(workers)
        {
            ncnn::PoolAllocator local_blob;
            ncnn::PoolAllocator local_ws;
            local_blob.set_size_compare_ratio(0.0f);
            local_ws.set_size_compare_ratio(0.0f);
            while (true) {
                const std::size_t idx = next_idx.fetch_add(1, std::memory_order_relaxed);
                if (idx >= count) {
                    break;
                }
                try {
                    if (!fn(idx, &local_blob, &local_ws)) {
                        ok.store(false, std::memory_order_relaxed);
                        next_idx.store(count, std::memory_order_relaxed);
                        break;
                    }
                }
                catch (const std::exception& e) {
                    LogError << __FUNCTION__ << "ncnn parallel worker exception:" << e.what();
                    ok.store(false, std::memory_order_relaxed);
                    next_idx.store(count, std::memory_order_relaxed);
                    break;
                }
                catch (...) {
                    LogError << __FUNCTION__ << "ncnn parallel worker unknown exception";
                    ok.store(false, std::memory_order_relaxed);
                    next_idx.store(count, std::memory_order_relaxed);
                    break;
                }
            }
        }
        return ok.load(std::memory_order_relaxed);
    }
#endif
    for (std::size_t idx = 0; idx < count; ++idx) {
        if (!fn(idx, nullptr, nullptr)) {
            return false;
        }
    }
    return true;
}

} // namespace asst::ncnn_helper

#endif // __ANDROID__
