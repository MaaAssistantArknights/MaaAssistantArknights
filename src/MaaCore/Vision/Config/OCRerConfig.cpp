#include "OCRerConfig.h"

#include <algorithm>
#include <optional>

#include "Config/Miscellaneous/OcrConfig.h"
#include "Config/TaskData.h"

using namespace asst;

void OCRerConfig::set_params(Params params)
{
    m_params = std::move(params);
}

void OCRerConfig::set_required(std::vector<std::string> required) noexcept
{
    m_params.required.clear();
    m_params.required.reserve(required.size());

    auto& ocr_config = OcrConfig::get_instance();
    for (auto& str : required) {
        std::string equ_str = ocr_config.process_equivalence_class(str);
        m_params.required.emplace_back(std::move(str), std::move(equ_str));
    }
}

static std::string escape_regex_literal(std::string_view value)
{
    std::string escaped;
    for (const char ch : value) {
        if (std::string_view("\\^$.|?*+()[]{}").find(ch) != std::string_view::npos) {
            escaped += '\\';
        }
        escaped += ch;
    }
    return escaped;
}

static std::string escape_class_literal(std::string_view value)
{
    std::string escaped;
    for (const char ch : value) {
        if (ch == '\\' || ch == ']' || ch == '-' || ch == '^') {
            escaped += '\\';
        }
        escaped += ch;
    }
    return escaped;
}

struct EquivalenceMatch
{
    const std::vector<std::string>* eq_class = nullptr;
    std::string_view elem;
};

static EquivalenceMatch
    find_equivalence_match(std::string_view text, size_t pos, const std::vector<std::vector<std::string>>& eq_classes)
{
    EquivalenceMatch match;
    for (const auto& eq_class : eq_classes) {
        if (eq_class.size() <= 1) {
            continue;
        }
        for (const auto& elem : eq_class) {
            if (elem.empty() || text.substr(pos, elem.size()) != std::string_view(elem.data(), elem.size())) {
                continue;
            }
            if (match.eq_class == nullptr || elem.size() > match.elem.size()) {
                match.eq_class = &eq_class;
                match.elem = std::string_view(elem.data(), elem.size());
            }
        }
    }
    return match;
}

static void append_class_equivalents(
    std::string& expanded,
    std::string_view literal,
    const std::vector<std::vector<std::string>>& eq_classes)
{
    for (const auto& eq_class : eq_classes) {
        if (eq_class.size() <= 1) {
            continue;
        }
        bool matched = false;
        for (const auto& elem : eq_class) {
            if (std::string_view(elem.data(), elem.size()) == literal) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            continue;
        }
        for (const auto& elem : eq_class) {
            if (std::string_view(elem.data(), elem.size()) != literal) {
                expanded += escape_class_literal(elem);
            }
        }
    }
}

static size_t utf8_char_length(unsigned char first)
{
    if (first < 0x80) {
        return 1;
    }
    if ((first & 0xE0) == 0xC0) {
        return 2;
    }
    if ((first & 0xF0) == 0xE0) {
        return 3;
    }
    if ((first & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

// 字符类内的方括号表达式（如 [:alpha:]、[:^alpha:]）以 ":]" 结束，返回值指向 ":]" 之后的位置。
// 类名是可选的 ^ 加字母，其余形态或表达式不完整时返回 npos。
static size_t find_bracket_expr_end(std::string_view text, size_t open)
{
    const size_t name_begin = open + 2 + (open + 2 < text.size() && text[open + 2] == '^' ? 1 : 0);
    const size_t end = text.find(":]", name_begin);
    if (end == std::string_view::npos || end == name_begin) {
        return std::string_view::npos;
    }
    for (size_t i = name_begin; i < end; ++i) {
        const char ch = text[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) {
            return std::string_view::npos;
        }
    }
    return end + 2;
}

static bool is_hex_digit(char ch)
{
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

// 返回 text[pos] 的反斜杠起整个转义序列的长度，孤立反斜杠为 1。
// 多数转义是反斜杠加单个字符；\x 后接十六进制位，\c 后接单个字符，
// \p 与 \P 可后接单个字母，\x、\p、\P、\N 可后接花括号里的名字。
static size_t escape_sequence_length(std::string_view text, size_t pos)
{
    size_t i = pos + 1;
    if (i >= text.size()) {
        return 1;
    }

    const char kind = text[i++];
    if (kind == 'x') {
        const size_t limit = std::min(i + 2, text.size());
        while (i < limit && is_hex_digit(text[i])) {
            ++i;
        }
    }
    else if ((kind == 'c' || kind == 'p' || kind == 'P') && i < text.size()) {
        ++i;
    }
    if ((kind == 'x' || kind == 'p' || kind == 'P' || kind == 'N') && i < text.size() && text[i] == '{') {
        const size_t end = text.find('}', i + 1);
        if (end != std::string_view::npos) {
            i = end + 1;
        }
    }
    return i - pos;
}

// 返回 nullopt 表示类内容里有无法可靠识别结构的写法，调用方应让整个 key 保持原样。
static std::optional<std::string>
    expand_class_content(std::string_view content, const std::vector<std::vector<std::string>>& eq_classes)
{
    std::string expanded;
    expanded.reserve(content.size());

    for (size_t i = 0; i < content.size();) {
        if (content[i] == '\\') {
            const size_t len = escape_sequence_length(content, i);
            if (i + len + 1 < content.size() && content[i + len] == '-') {
                // 转义序列作区间起点，如 [\--/]、[\x41-\x5a]，区间端点无法按码位确定
                return std::nullopt;
            }
            expanded.append(content.substr(i, len));
            i += len;
            continue;
        }
        if (content[i] == '[' && i + 1 < content.size()) {
            const char next = content[i + 1];
            if (next == '.' || next == '=') {
                // 排序元素 [.a.] 与等价元素 [=a=] 的名字是整体，展开其中的成员会改变名字本身
                return std::nullopt;
            }
            if (next == ':') {
                // 方括号表达式里的字母是类名的一部分，不能当作等价类成员展开
                const size_t end = find_bracket_expr_end(content, i);
                if (end == std::string_view::npos) {
                    return std::nullopt;
                }
                expanded.append(content.substr(i, end - i));
                i = end;
                continue;
            }
        }
        if (content[i] == '-') {
            // 只有位于类内容首尾的 hyphen 是字面字符；中部未配成区间的 hyphen 紧跟转义序列、
            // 方括号表达式或另一个区间，是区间操作符（如 [\n-a]），区间端点无法按码位确定
            if (i != 0 && i + 1 != content.size()) {
                return std::nullopt;
            }
            // 字面 hyphen 转义后追加等价字符，避免插入变体后形成新区间。
            expanded += "\\-";
            append_class_equivalents(expanded, std::string_view("-", 1), eq_classes);
            ++i;
            continue;
        }

        // 先把整个区间复制，再把端点等价字符追加到区间之后，避免生成 [aа-z] /
        // [가\-힣] 这类被 Boost 当成倒序区间或字面 hyphen 的结果。端点按 UTF-8 码位计算。
        const size_t start_len = utf8_char_length(static_cast<unsigned char>(content[i]));
        if (i + start_len + 1 < content.size() && content[i + start_len] == '-') {
            const size_t end_start = i + start_len + 1;
            if (content[end_start] == '\\' || content[end_start] == '[') {
                // 转义序列、排序元素作区间终点，如 [a-\z]，区间端点无法按码位确定
                return std::nullopt;
            }
            const size_t end_len = utf8_char_length(static_cast<unsigned char>(content[end_start]));
            if (end_start + end_len <= content.size() && content[end_start] != '-') {
                expanded.append(content.substr(i, start_len + 1 + end_len));
                append_class_equivalents(expanded, content.substr(i, start_len), eq_classes);
                append_class_equivalents(expanded, content.substr(end_start, end_len), eq_classes);
                i = end_start + end_len;
                continue;
            }
        }

        const EquivalenceMatch match = find_equivalence_match(content, i, eq_classes);
        if (match.eq_class == nullptr) {
            expanded += content[i++];
            continue;
        }

        expanded.append(content.substr(i, match.elem.size()));
        for (const auto& elem : *match.eq_class) {
            if (std::string_view(elem.data(), elem.size()) != match.elem) {
                expanded += escape_class_literal(elem);
            }
        }
        i += match.elem.size();
    }

    return expanded;
}

// 正则 key 需要语法感知地扩展等价字符：字面量位置生成 (?:a|b) 组，
// 字符类内追加等价字符；转义、引用段、方括号表达式、分组前缀/名称、量词、锚点等保持原样。
// 遇到无法可靠识别结构的写法时整个 key 原样返回，这条规则因此没有等价容错，
// 但不会得到与作者本意不同的正则。
static std::string
    expand_equivalence_classes_in_regex(std::string_view key, const std::vector<std::vector<std::string>>& eq_classes)
{
    // 没有可展开的等价类时不做解析，逐字节返回原 key
    if (std::ranges::all_of(eq_classes, [](const auto& eq_class) { return eq_class.size() <= 1; })) {
        return std::string(key);
    }

    std::string result;
    result.reserve(key.size());

    for (size_t i = 0; i < key.size();) {
        const char ch = key[i];

        if (ch == '\\') {
            if (i + 1 < key.size() && key[i + 1] == 'Q') {
                // 引用段内的文本是字面量，原样保留到 \E 或 key 末尾
                const size_t end = key.find("\\E", i + 2);
                const size_t stop = end == std::string_view::npos ? key.size() : end + 2;
                result.append(key.substr(i, stop - i));
                i = stop;
                continue;
            }
            if (i + 2 < key.size() && (key[i + 1] == 'k' || key[i + 1] == 'g') &&
                (key[i + 2] == '<' || key[i + 2] == '\'' || key[i + 2] == '{')) {
                const char open = key[i + 2];
                const char close = open == '<' ? '>' : (open == '\'' ? '\'' : '}');
                const size_t end = key.find(close, i + 3);
                if (end != std::string_view::npos) {
                    result.append(key.substr(i, end - i + 1));
                    i = end + 1;
                    continue;
                }
            }
            // 操作数里的字符属于转义序列，不是字面量位置
            const size_t len = escape_sequence_length(key, i);
            result.append(key.substr(i, len));
            i += len;
            continue;
        }

        if (ch == '[') {
            size_t close = i + 1;
            // 紧跟在 [ 或 [^ 后的 ] 是字面字符，不是字符类的结束
            if (close < key.size() && key[close] == '^') {
                ++close;
            }
            if (close < key.size() && key[close] == ']') {
                ++close;
            }
            while (close < key.size()) {
                if (key[close] == '\\') {
                    close += 2;
                    continue;
                }
                if (key[close] == '[' && close + 1 < key.size() && key[close + 1] == ':') {
                    // 方括号表达式 [:alpha:] 里的 "]" 不是字符类的结束
                    const size_t end = find_bracket_expr_end(key, close);
                    if (end == std::string_view::npos) {
                        return std::string(key);
                    }
                    close = end;
                    continue;
                }
                if (key[close] == ']') {
                    break;
                }
                ++close;
            }
            if (close >= key.size()) {
                result.append(key.substr(i));
                break;
            }

            const std::string_view content = key.substr(i + 1, close - i - 1);
            std::optional<std::string> expanded;
            result += '[';
            if (!content.empty() && content.front() == '^') {
                result += '^';
                expanded = expand_class_content(content.substr(1), eq_classes);
            }
            else {
                expanded = expand_class_content(content, eq_classes);
            }
            if (!expanded) {
                return std::string(key);
            }
            result += *expanded;
            result += ']';
            i = close + 1;
            continue;
        }

        if (ch == '(') {
            if (i + 1 < key.size() && key[i + 1] == '?') {
                size_t prefix_len = 0;
                if (key.substr(i, 3) == "(?:" || key.substr(i, 3) == "(?=" || key.substr(i, 3) == "(?!" ||
                    key.substr(i, 3) == "(?>" || key.substr(i, 3) == "(?|") {
                    prefix_len = 3;
                }
                else if (key.substr(i, 4) == "(?<=" || key.substr(i, 4) == "(?<!") {
                    prefix_len = 4;
                }
                else if (key.substr(i, 4) == "(?P<" || key.substr(i, 3) == "(?<" || key.substr(i, 3) == "(?'") {
                    const char close = key[i + 2] == '\'' ? '\'' : '>';
                    const size_t end = key.find(close, i + 3);
                    if (end == std::string_view::npos) {
                        return std::string(key);
                    }
                    prefix_len = end - i + 1;
                }
                else if (key.substr(i, 4) == "(?P=" || key.substr(i, 3) == "(?#") {
                    const size_t end = key.find(')', i + 3);
                    if (end == std::string_view::npos) {
                        return std::string(key);
                    }
                    prefix_len = end - i + 1;
                }
                else {
                    size_t end = i + 2;
                    while (end < key.size() && ((key[end] >= 'A' && key[end] <= 'Z') ||
                                                (key[end] >= 'a' && key[end] <= 'z') || key[end] == '-')) {
                        ++end;
                    }
                    if (end > i + 2 && end < key.size() && (key[end] == ':' || key[end] == ')')) {
                        prefix_len = end - i + 1;
                    }
                    else {
                        // 未识别的 (?...) 构造：不重写，避免生成无效正则
                        return std::string(key);
                    }
                }

                result.append(key.substr(i, prefix_len));
                i += prefix_len;
                continue;
            }

            result += ch;
            ++i;
            continue;
        }

        if (ch == '{') {
            const size_t close = key.find('}', i + 1);
            if (close != std::string_view::npos) {
                result.append(key.substr(i, close - i + 1));
                i = close + 1;
                continue;
            }
        }

        if (std::string_view("(){}\\[].*+?|^$").find(ch) != std::string_view::npos) {
            result += ch;
            ++i;
            continue;
        }

        const EquivalenceMatch match = find_equivalence_match(key, i, eq_classes);
        if (match.eq_class == nullptr) {
            result += ch;
            ++i;
            continue;
        }

        result += "(?:";
        for (size_t j = 0; j < match.eq_class->size(); ++j) {
            if (j != 0) {
                result += '|';
            }
            result += escape_regex_literal((*match.eq_class)[j]);
        }
        result += ')';
        i += match.elem.size();
    }

    return result;
}

void OCRerConfig::set_replace(
    const std::vector<std::pair<std::string, std::string>>& replace,
    bool replace_full) noexcept
{
    m_params.replace.clear();
    m_params.replace.reserve(replace.size());

    for (auto&& [key, val] : replace) {
        auto& ocr_config = OcrConfig::get_instance();
        std::string new_key = key;
        if (key.find_first_of("\\[](){}.*+?|^$") == std::string::npos) {
            // 纯文本 key：保留原来的等价字符组注入
            for (const auto& eq_class : ocr_config.get_eq_classes()) {
                if (eq_class.size() <= 1) {
                    continue;
                }

                // eq_class: [s, S] -> regex: "(?:s|S)"
                std::string eq_classes_regex = "(?:";
                for (const auto& elem : eq_class) {
                    (eq_classes_regex += elem) += '|';
                }
                eq_classes_regex.pop_back();
                eq_classes_regex += ')';
                std::ranges::for_each(eq_class, [&](std::string_view elem) {
                    utils::string_replace_all_in_place(new_key, elem, eq_classes_regex);
                });
            }
        }
        else {
            new_key = expand_equivalence_classes_in_regex(key, ocr_config.get_eq_classes());
        }
        // do not create new_val as val is user-provided, and can avoid issues like 夕 and katakana タ
        m_params.replace.emplace_back(std::move(new_key), val);
    }
    m_params.replace_full = replace_full;
}

void OCRerConfig::set_task_info(std::shared_ptr<TaskInfo> task_ptr)
{
    _set_task_info(*std::dynamic_pointer_cast<OcrTaskInfo>(task_ptr));
}

void OCRerConfig::set_task_info(const std::string& task_name)
{
    set_task_info(Task.get(task_name));
}

void asst::OCRerConfig::set_without_det(bool without_det) noexcept
{
    m_params.without_det = without_det;
}

void OCRerConfig::set_use_char_model(bool enable) noexcept
{
    m_params.use_char_model = enable;
}

void asst::OCRerConfig::set_use_raw(bool value) noexcept
{
    m_params.use_raw = value;
}

void OCRerConfig::set_bin_threshold(int lower, int upper)
{
    m_params.bin_threshold_lower = lower;
    m_params.bin_threshold_upper = upper;
}

void OCRerConfig::set_bin_expansion(int expansion)
{
    m_params.bin_expansion = expansion;
}

void asst::OCRerConfig::set_bin_trim_threshold(int left, int right)
{
    m_params.bin_left_trim_threshold = left;
    m_params.bin_right_trim_threshold = right;
}

void OCRerConfig::_set_task_info(OcrTaskInfo task_info)
{
    set_required(std::move(task_info.text));
    m_params.full_match = task_info.full_match;
    set_replace(task_info.replace_map, task_info.replace_full);
    m_params.use_char_model = task_info.is_ascii;
    m_params.without_det = task_info.without_det;
    m_params.bin_threshold_lower = task_info.bin_threshold[0];
    m_params.bin_threshold_upper = task_info.bin_threshold[1];
    m_params.use_raw = task_info.use_raw;
    m_params.order_by = task_info.order_by;

    _set_roi(task_info.roi);
}
