#pragma once

#include "Config/TemplResource.h"
#include "Utils/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace asst::StageNavigationHelper
{
/// <summary>
/// 检查活动关卡是否存在对应的模板截图。
/// 从关卡名中提取活动前缀（如 "TD-6" -> "TD"），再拼接路径
/// resource/template/StageNavigation/SideStory/{PREFIX}/{stage_name}.png
/// </summary>
/// <param name="stage_name">关卡名，如 "TD-6"、"SN-10"</param>
/// <returns>模板相对路径（不含扩展名），如 "StageNavigation/SideStory/TD/TD-6"；不存在则返回空字符串</returns>
inline std::string get_stage_template_path(const std::string& stage_name)
{
    // 从关卡名中提取活动前缀，例如 "TD-6" -> "TD"，"SN-10" -> "SN"
    // 匹配格式：2~3个字母前缀 + "-" + 后续编号
    auto dash_pos = stage_name.find('-');
    if (dash_pos == std::string::npos || dash_pos < 2 || dash_pos > 3) {
        return {};
    }

    std::string prefix = stage_name.substr(0, dash_pos);
    // 验证前缀全是字母并统一大写
    if (!std::all_of(prefix.begin(), prefix.end(), [](char c) {
            return std::isalpha(static_cast<unsigned char>(c));
        })) {
        return {};
    }
    std::ranges::transform(prefix, prefix.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
    });

    std::string upper_stage_name = stage_name;
    std::ranges::transform(upper_stage_name, upper_stage_name.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
    });
    // 构造模板相对路径：StageNavigation/SideStory/{PREFIX}/{STAGE_NAME}
    std::string templ_rel_path = "StageNavigation/SideStory/" + prefix + "/" + upper_stage_name;
    if (TemplResource::get_instance().has_templ(templ_rel_path + ".png")) {
        LogInfo << __FUNCTION__ << "| stage template found:" << templ_rel_path;
        return templ_rel_path;
    }

    return {};
}

/// <summary>
/// 列出指定活动前缀下已注册的所有普通关模板（形如 {PREFIX}-{N}.png，N 为无前导零正整数）。
/// </summary>
/// <param name="prefix">活动两字母前缀（大写），如 "TD"</param>
/// <returns>按关卡序号升序排列的 (序号, 模板相对路径含 .png) 列表</returns>
inline std::vector<std::pair<int, std::string>> list_sidestory_stage_templates(std::string_view prefix)
{
    std::string upper_prefix(prefix);
    std::ranges::transform(upper_prefix, upper_prefix.begin(), [](const char ch) -> char {
        return static_cast<char>(::toupper(static_cast<unsigned char>(ch)));
    });

    const std::string dir_prefix = "StageNavigation/SideStory/" + upper_prefix.substr(0, 2) + "/";
    const std::string file_prefix = upper_prefix + "-";
    const auto paths = TemplResource::get_instance().list_templs_with_prefix(dir_prefix);

    std::vector<std::pair<int, std::string>> stages;
    for (const auto& rel_path : paths) {
        std::string_view file_name = std::string_view(rel_path).substr(dir_prefix.size());
        if (file_name.find('/') != std::string_view::npos || !file_name.starts_with(file_prefix) ||
            !file_name.ends_with(".png")) {
            continue;
        }
        std::string_view num_str = file_name.substr(file_prefix.size(), file_name.size() - file_prefix.size() - 4);
        if (num_str.empty() || num_str.size() > 2 || num_str[0] == '0' ||
            !std::ranges::all_of(num_str, [](const char ch) { return std::isdigit(static_cast<unsigned char>(ch)); })) {
            continue;
        }
        int idx = 0;
        for (const char ch : num_str) {
            idx = idx * 10 + (ch - '0');
        }
        if (idx >= 1) {
            stages.emplace_back(idx, rel_path);
        }
    }

    std::ranges::sort(stages, [](const auto& a, const auto& b) { return a.first < b.first; });
    return stages;
}
} // namespace asst::StageNavigationHelper
