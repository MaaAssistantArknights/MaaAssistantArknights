#pragma once
#include "Task/AbstractTask.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace asst
{
class SideStoryReopenTask final : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    // SideStoryReopenTask(const AsstCallback& callback, Assistant* inst, std::string_view task_chain);
    virtual ~SideStoryReopenTask() noexcept override = default;

    void set_sidestory_name(std::string sidestory_name);
    void set_reopen_options(
        bool full,
        std::vector<std::string> completed,
        std::string mission_entry,
        std::string ex_entry,
        std::unordered_map<std::string, std::string> copilots,
        bool use_support,
        bool auto_search);

    void set_roster(json::array roster) { m_roster = std::move(roster); }

    bool receive_search_result(const std::string& key, const std::string& request_id, std::string filename);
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
    // 判断如果处于普通关页面，直接短路导航
    bool at_normal_page();
    bool navigate_to_normal_page();
    SelectStageResult select_stage(int stage_index);
    bool close_stage_detail();
    bool activate_prts();
    bool fight(bool use_medicine, bool use_stone);
    void clear();
    bool run_full_reopen();
    bool scan_missions(const std::vector<struct ReopenStage>& stages, std::vector<std::string>& pending);
    bool open_reopen_entry(const std::string& entry, bool from_lobby);
    bool enter_ex(bool from_lobby);
    bool enter_formation(const std::string& code, bool raid, bool proxy);
    bool confirm_reopen_difficulty(const ReopenStage& stage);
    bool restore_reopen_stage(const ReopenStage& stage, const std::string& screen);
    bool leave_failed_battle(const ReopenStage& stage, bool abandon);
    bool leave_failed_formation(const ReopenStage& stage);
    bool run_reopen_copilot(const ReopenStage& stage, const std::string& filename, bool& missing);
    std::string search_copilot(const std::string& key, const std::vector<std::string>& excluded);
    bool m_auto_search = false;
    json::array m_roster;
    std::mutex m_search_mutex;
    uint64_t m_search_generation = 0;
    std::string m_search_stage;
    std::optional<std::string> m_search_result;
    bool m_full_reopen = false;
    std::vector<std::string> m_completed;
    std::string m_mission_entry;
    std::string m_ex_entry;
    std::unordered_map<std::string, std::string> m_copilots;
    bool m_use_support = false;

    std::string m_sidestory_name; // 活动名简称：IC、CW等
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
