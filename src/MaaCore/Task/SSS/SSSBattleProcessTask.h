#pragma once
#include <chrono>
#include <optional>
#include <set>
#include <tuple>

#include "Task/Miscellaneous/BattleProcessTask.h"

namespace asst
{
class SSSBattleProcessTask : public BattleProcessTask
{
public:
    using BattleProcessTask::BattleProcessTask;
    virtual ~SSSBattleProcessTask() override = default;

    virtual bool set_stage_name(const std::string& stage_name) override;

protected:
    virtual bool do_derived_action(const battle::copilot::Action& action, size_t index) override;
    virtual bool do_strategic_action(const cv::Mat& reusable = cv::Mat()) override;

    virtual battle::copilot::CombatData& get_combat_data() override { return m_sss_combat_data; }

    virtual const std::string oper_name_ocr_task_name() const noexcept override { return "SSSBattleOperName"; }

    virtual bool need_to_wait_until_end() const noexcept override { return true; }

    // 内置作业 actions 全空，整场战斗的部署/技能/拾取/抽卡都由等待期的策略轮询驱动
    virtual bool need_strategy_during_wait() const noexcept override { return true; }

    virtual bool wait_until_start(bool weak = true) override;

    bool update_deployment_with_skip(const cv::Mat& reusable = cv::Mat());
    bool check_and_do_strategy(const cv::Mat& reusable = cv::Mat());
    bool check_if_start_over(const battle::copilot::Action& action);
    bool draw_card(bool with_retry = true, const cv::Mat& reusable = cv::Mat());
    bool detect_draw_card_text(const cv::Mat& image) const;
    bool detect_draw_card_active(const cv::Mat& image);
    bool check_and_get_drops(const cv::Mat& reusable = cv::Mat());
    bool deploy_oper_and_update_deployment(
        battle::Role role,
        const std::string& name,
        const Point& loc,
        battle::DeployDirection direction);
    void mark_deployment_check_cooldown();

    static constexpr auto DeploymentCheckCooldown = std::chrono::milliseconds(500);
    static constexpr auto DrawCardConsumeCheckInterval = std::chrono::milliseconds(100);
    static constexpr auto DrawCardConsumeCheckTimeout = std::chrono::milliseconds(1000);

    struct PendingDeploy
    {
        battle::Role role = battle::Role::Unknown;
        std::string name;
        Point location;
        battle::DeployDirection direction = battle::DeployDirection::None;
    };

    std::chrono::steady_clock::time_point m_deployment_check_cooldown_until {};
    std::optional<PendingDeploy> m_pending_deploy;

    battle::sss::CombatData m_sss_combat_data;
    std::multiset<std::string> m_all_cores;
    std::unordered_set<std::string> m_all_action_opers;
    std::set<std::tuple<int, int, int>> m_warned_deploy_compat;
};
}
