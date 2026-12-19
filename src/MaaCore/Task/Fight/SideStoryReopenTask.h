#pragma once
#include "Task/AbstractTask.h"

#include <optional>
#include <string_view>
#include <vector>

namespace asst
{
class SideStoryReopenTask final : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    // SideStoryReopenTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~SideStoryReopenTask() noexcept override = default;

    /// <summary>
    /// 要代理的关卡序号，默认表示全部普通关。
    /// </summary>
    struct StageSelection
    {
        std::vector<int> indices = { 1 }; // 严格递增的序号，开放区间（如有）的起点排在最后
        bool open_ended = true;           // 为 true 时最后一个序号之后继续递增到活动末尾
    };

    /// <summary>
    /// 解析后的复刻关卡名。
    /// </summary>
    struct ParsedStage
    {
        std::string name;
        StageSelection selection;
    };

    /// <summary>
    /// 解析复刻代理的关卡名，形如 SSReopen-IC 或 SSReopen-IC[1-8]。方括号内为逗号分隔的序号与区间，
    /// 区间右端省略表示到末尾（如 4-）；不带方括号表示全部普通关。
    /// </summary>
    /// <param name="stage">关卡名。</param>
    /// <returns>不是复刻代理的写法、或写法有误时返回空，写法有误会记录日志。</returns>
    static std::optional<ParsedStage> parse_stage(std::string_view stage);

    /// <summary>
    /// 解析方括号内的序号段，如 "1-8"、"4-"、"1,3,5-7"。序号须从小到大书写，后一段的起点要大于前一段的终点。
    /// </summary>
    /// <param name="text">序号段文本。</param>
    /// <returns>写法有误时返回空。</returns>
    static std::optional<StageSelection> parse_stage_selection(std::string_view text);

    void set_sidestory_name(std::string sidestory_name);
    void set_stage_selection(StageSelection selection);
    void set_medicine(int medicine);
    void set_expiring_medicine(int expiring_medicine);
    void set_stone(int stone);

    bool set_enable_penguin(bool enable);
    bool set_penguin_id(std::string id);
    bool set_server(std::string server);

    bool set_enable_yituliu(bool enable);

private:
    enum class SelectStageResult
    {
        Selected,
        NotFound,
        Failed,
    };

    virtual bool _run() override;
    SelectStageResult select_stage(int stage_index);
    bool activate_prts();
    bool fight(bool use_medicine, bool use_stone);
    void clear();

    std::string m_sidestory_name; // 活动名简称：IC、CW等
    StageSelection m_stage_selection;
    int m_medicine = 0;
    int m_expiring_medicine = 0;
    int m_stone = 0;
    int m_cur_medicine;               // 已使用的理智药数量，不计算临期药品。在每次任务开始前，通过clear()清空
    int m_cur_stone;                  // 已碎石数量。在每次任务开始前，通过clear()清空
    bool m_sanity_not_enough = false; // 理智不够，需要吃药 / 碎石
    bool m_enable_penguin = false;    // 企鹅物流上报用
    std::string m_penguin_id;
    std::string m_server = "CN";
    bool m_enable_yituliu = false; // 一图流上报用
};

}
