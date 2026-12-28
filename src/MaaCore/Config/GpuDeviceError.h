#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <exception>
#include <stdexcept>
#include <string_view>

namespace asst
{
// FastDeploy 会捕获推理异常并转为 false，使用专用异常类将 GPU 设备失效状态穿透到任务线程统一停队列。
class GpuDeviceRemovedException final : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

namespace gpu_device_error_detail
{
[[nodiscard]] inline bool contains_ascii_icase(std::string_view haystack, std::string_view needle) noexcept
{
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }

    const auto eq = [](char lhs, char rhs) noexcept {
        return std::tolower(static_cast<unsigned char>(lhs)) == std::tolower(static_cast<unsigned char>(rhs));
    };
    return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(), eq) != haystack.end();
}
} // namespace gpu_device_error_detail

[[nodiscard]] inline bool is_gpu_device_removed_message(std::string_view message) noexcept
{
    constexpr std::array<std::string_view, 6> kTokens = {
        "887a0005",
        "887a0006",
        "887a0007",
        "dxgi_error_device_removed",
        "dxgi_error_device_hung",
        "dxgi_error_device_reset",
    };

    for (const std::string_view token : kTokens) {
        if (gpu_device_error_detail::contains_ascii_icase(message, token)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] inline bool is_gpu_device_removed(const std::exception& exception) noexcept
{
    if (dynamic_cast<const GpuDeviceRemovedException*>(&exception) != nullptr) {
        return true;
    }
    const char* message = exception.what();
    return message != nullptr && is_gpu_device_removed_message(message);
}
} // namespace asst
