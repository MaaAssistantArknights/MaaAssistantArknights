#pragma once
#include <chrono>

#include "Task/AbstractTask.h"
#include "Task/BattleHelper.h"

#include "Common/AsstBattleDef.h"
#include "Common/AsstTypes.h"
#include "Config/Miscellaneous/TilePack.h"

namespace asst
{
class BattleProcessTask : public AbstractTask, public BattleHelper
{
public:
    BattleProcessTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~BattleProcessTask() override = default;

    virtual bool set_stage_name(const std::string& stage_name) override;

    void set_wait_until_end(bool wait_until_end) { m_need_to_wait_until_end = wait_until_end; };

    // 启用后，战斗中一旦识别到漏怪，就在结算前放弃战斗
    void set_abort_on_leak(bool abort_on_leak) noexcept { m_abort_on_leak = abort_on_leak; }

    // 是否已因漏怪放弃战斗，上层据此判断能否重开
    bool can_retry_after_leak() const noexcept { return m_leak_abandoned; }

    // 漏怪后是否来不及放弃、战斗已自行结束，上层据此判断能否交给结算流程
    bool has_ended_after_leak() const noexcept { return m_leak_detected && !m_leak_abandoned && !m_in_battle; }

    void set_formation_task_ptr(std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> value);

protected:
    virtual bool _run() override;

    virtual AbstractTask& this_task() override { return *this; }

    virtual void clear() override;
    virtual bool check_in_battle(const cv::Mat& reusable = cv::Mat(), bool weak = true) override;
    virtual bool do_strategic_action(const cv::Mat& reusable = cv::Mat()) override;
    virtual bool keep_waiting(const cv::Mat& image) override;

    virtual bool
        do_derived_action([[maybe_unused]] const battle::copilot::Action& action, [[maybe_unused]] size_t index)
    {
        return false;
    }

    virtual battle::copilot::CombatData& get_combat_data() { return m_combat_data; }

    virtual bool need_to_wait_until_end() const { return m_need_to_wait_until_end; }

    // 等待战斗结束期间是否继续策略轮询：经 set_wait_until_end 打开的等待是流程同步语义
    // （等战斗结束再导航下一关），不应隐式挂机；依赖等待期轮询驱动战斗的模式由其 override 打开
    virtual bool need_strategy_during_wait() const noexcept { return false; }

    bool to_group();
    bool do_action(const battle::copilot::Action& action, size_t index);

    // 将作业步骤中的name转换为具体干员名
    battle::OperNameTag get_name_from_group(battle::Role role, const std::string& oper_name_in_action);
    void notify_action(const battle::copilot::Action& action);
    bool wait_condition(const battle::copilot::Action& action);
    bool enter_bullet_time(battle::Role role, const std::string& name, const std::optional<Point>& location);
    void sleep_and_do_strategy(unsigned millisecond);

    // 识别是否已经漏怪。命中后各等待循环随 check_in_battle 返回 false 而结束，由 _run 统一放弃战斗
    bool detect_leak(const cv::Mat& image);
    // 漏怪后放弃战斗，返回是否放弃成功；返回 false 且 m_in_battle 为 false 表示战斗已自行结束
    bool abandon_after_leak();

    // 剩余生命点数的读数
    struct HpReading
    {
        int confirmed = 0;     // 已采信的数值，0 表示尚未读到
        int pending = 0;       // 最近一次读数
        int pending_times = 0; // 最近一次读数已连续出现的次数
        std::chrono::steady_clock::time_point last_time;
    };

    battle::copilot::CombatData m_combat_data;
    std::unordered_map</*group*/ battle::OperNameTag, /*oper*/ battle::OperNameTag> m_oper_in_group;

    bool m_in_bullet_time = false;
    bool m_need_to_wait_until_end = false;
    bool m_abort_on_leak = false;
    bool m_leak_detected = false;
    bool m_leak_abandoned = false;
    HpReading m_hp;
    std::shared_ptr<std::unordered_map<battle::OperNameTag, std::string>> m_formation_ptr = nullptr;
};
}
