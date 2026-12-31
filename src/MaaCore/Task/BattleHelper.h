#pragma once

#include "AbstractTask.h"

#include "Common/AsstBattleDef.h"
#include "Config/Miscellaneous/TilePack.h"
#include "InstHelper.h"
#include "MaaUtils/NoWarningCVMat.hpp"
#include "Utils/Platform.hpp"
#include "Utils/WorkingDir.hpp"
#include "Vision/BestMatcher.h"

#include <concepts>
#include <filesystem>
#include <map>
#include <optional>

namespace asst
{
template <typename T>
concept OperAvatarPair = requires {
    typename T::first_type;
    typename T::second_type;
    requires std::same_as<std::string, std::remove_cvref_t<typename T::first_type>>;
    requires std::same_as<cv::Mat, std::remove_cvref_t<typename T::second_type>>;
};

class BattleHelper
{
public:
    ~BattleHelper() = default;

protected:
    BattleHelper(Assistant* inst);

    virtual AbstractTask& this_task() = 0;

    virtual bool set_stage_name(const std::string& name);
    virtual void clear();

    virtual const std::string oper_name_ocr_task_name() const noexcept { return "BattleOperName"; }

    virtual bool do_strategic_action(const cv::Mat& reusable = cv::Mat());
    // 按部署模式自动部署干员，返回本次是否有干员被自动部署
    bool auto_deploy_opers(const cv::Mat& reusable = cv::Mat());
    // 获取干员的部署模式，未设置时为手动部署
    battle::DeployMode get_deploy_mode(const battle::OperNameTag& tag) const;

    bool calc_tiles_info(const std::string& stage_name, double shift_x = 0, double shift_y = 0);

    bool pause();
    bool speed_up();
    bool abandon();

    bool update_deployment(bool init = false, const cv::Mat& reusable = cv::Mat(), bool need_oper_cost = false);
    // 更新部署区的干员，仅当存在未识别干员且不处于冷却中return false
    bool update_deployment_(
        std::vector<battle::DeploymentOper>& cur_opers,
        const std::vector<battle::DeploymentOper>& old_deployment_opers,
        bool stop_on_unknown);
    bool update_kills(const cv::Mat& image, const cv::Mat& image_prev = cv::Mat());
    bool update_cost(const cv::Mat& image, const cv::Mat& image_prev = cv::Mat());

    cv::Mat get_top_view(const cv::Mat& cam_img, bool side = true, bool has_multi_stages = false);

    bool deploy_oper(const std::string& name, const Point& loc, battle::DeployDirection direction);
    bool deploy_oper(battle::Role role, const std::string& name, const Point& loc, battle::DeployDirection direction);
    bool retreat_oper(const std::string& name);
    bool retreat_oper(battle::Role role, const std::string& name);
    bool retreat_oper(const Point& loc, bool manually = true);
    // 设置战场单位（干员位移修正 / 装置设施登记）的格子坐标：已在场则迁移双表记录，不在场则登记新条目
    bool set_unit_location(battle::Role role, const std::string& name, const Point& loc);
    bool is_skill_ready(const Point& loc, const cv::Mat& reusable = cv::Mat());
    bool is_skill_ready(const std::string& name, const cv::Mat& reusable = cv::Mat());
    bool is_skill_ready(battle::Role role, const std::string& name, const cv::Mat& reusable = cv::Mat());
    // timeout_ms：0 为暂停快速路径（识别未命中即失败），正数为限时等待技能转好，-1 为不暂停无限等待
    bool use_skill(const std::string& name, int timeout_ms = 500'000);
    bool use_skill(battle::Role role, const std::string& name, int timeout_ms = 500'000);
    bool use_skill(const Point& loc, int timeout_ms = 500'000);
    bool check_pause_button(const cv::Mat& reusable = cv::Mat());
    bool check_skip_plot_button(const cv::Mat& reusable = cv::Mat());
    // 检查是否有战斗中带头像的对话框
    bool check_avatar_dialog(const cv::Mat& reusable = cv::Mat());
    // 检查是否处于二倍速
    bool check_in_speedup(const cv::Mat& reusable = cv::Mat());
    virtual bool check_in_battle(const cv::Mat& reusable = cv::Mat(), bool weak = true);
    virtual bool wait_until_start(bool weak = true);
    bool wait_until_end(bool weak = true, bool do_strategy = true);
    bool use_all_ready_skill(const cv::Mat& reusable = cv::Mat());
    bool check_and_use_skill(const std::string& name, bool& has_error, const cv::Mat& reusable = cv::Mat());
    bool check_and_use_skill(
        battle::Role role,
        const std::string& name,
        bool& has_error,
        const cv::Mat& reusable = cv::Mat());
    bool check_and_use_skill(const Point& loc, bool& has_error, const cv::Mat& reusable = cv::Mat());
    void save_map(const cv::Mat& image);

    bool click_oper_on_deployment(const std::string& name);
    bool click_oper_on_deployment(battle::Role role, const std::string& name);
    bool click_oper_on_deployment(const Rect& rect);
    bool click_oper_on_battlefield(const std::string& name);
    bool click_oper_on_battlefield(battle::Role role, const std::string& name);
    bool click_oper_on_battlefield(const Point& loc);
    bool click_retreat();                       // 这个是不带识别的，直接点
    bool click_skill(int timeout_ms = 500'000); // 这个是带识别的，转好了才点
    bool cancel_oper_selection();
    // 修正终点超出范围的滑动，纠正时是否需要顺时针旋转
    void fix_swipe_out_of_limit(
        Point& p1,
        Point& p2,
        int width,
        int height,
        int max_distance = INT_MAX,
        double radian = 0);
    bool move_camera(const std::pair<double, double>& delta, bool keep_kills = false);

    std::string analyze_detail_page_oper_name(const cv::Mat& image, battle::Role role);
    std::optional<Rect> get_oper_rect_on_deployment(battle::Role role, const std::string& name) const;

    int elapsed_time();

    // 注册已部署干员及位置
    void register_deployed_oper(battle::Role role, const std::string& name, const Point& loc);
    // 从场上干员和已占用格子中移除冷却中的干员
    void remove_cooling_from_battlefield(const battle::DeploymentOper& oper);

    std::string m_stage_name;
    Map::Level m_map_data;
    // 拖拽部署时倾斜视角（俯角 10°）投影的格子屏幕坐标，拖拽落点按此视角计算（肉鸽朝向评估亦查其 TileKey）
    std::unordered_map<Point, TilePack::TileInfo> m_side_tile_info;
    // 正常战斗视角（无俯角）投影的格子屏幕坐标，点击场上格子、技能就绪检测等使用
    std::unordered_map<Point, TilePack::TileInfo> m_normal_tile_info;
    Point m_skill_button_pos;
    Point m_retreat_button_pos;
    bool m_has_multi_stages = false;
    // 技能用法, <可unknown职业,名称> -> <用法>
    std::unordered_map<battle::OperNameTag, battle::SkillUsage> m_skill_usage;
    // 技能使用次数, <可unknown职业,名称> -> <次数>
    std::unordered_map<battle::OperNameTag, int> m_skill_times;
    // 技能就绪状态错误计数, <可unknown职业,名称> -> <次数>
    std::unordered_map<battle::OperNameTag, int> m_skill_error_count;
    // 部署模式, <可unknown职业,名称> -> <模式>
    std::unordered_map<battle::OperNameTag, battle::DeployMode> m_deploy_mode;
    // 自动部署次数, <可unknown职业,名称> -> <次数>
    std::unordered_map<battle::OperNameTag, int> m_deploy_times;
    // 自动部署目标, <可unknown职业,名称> -> <目标格子, 朝向>
    std::unordered_map<battle::OperNameTag, std::pair<Point, battle::DeployDirection>> m_deploy_target;
    // 上次检查自动部署的时间
    std::chrono::steady_clock::time_point m_last_auto_deploy_check {};
    // 自动部署失败后的最早重试时间, <可unknown职业,名称> -> <时间>
    std::unordered_map<battle::OperNameTag, std::chrono::steady_clock::time_point> m_auto_deploy_retry_after;
    // 上次使用技能的时间, <实际职业,名称> -> <时间>
    std::unordered_map<battle::OperNameTag, std::chrono::steady_clock::time_point> m_last_use_skill_time;
    int m_camera_count = 0;
    bool m_in_speedup = false; // 是否处于2倍速
    std::pair<double, double> m_camera_shift = { 0., 0. };

    /* 实时更新的数据 */
    bool m_in_battle = false;
    int m_kills = 0;
    int m_total_kills = 0;
    int m_cost = 0;
    bool m_stopwatch_enabled = false;
    std::chrono::steady_clock::time_point m_stopwatch_start_time;

    std::vector<battle::DeploymentOper> m_cur_deployment_opers;

    std::map<battle::OperNameTag, Point> m_battlefield_opers; // 已部署的干员, <实际职业,名称> -> <坐标>
    std::map<Point, battle::OperNameTag> m_used_tiles;        // 已占用的格子, <坐标> -> <实际职业,名称>

private:
    InstHelper m_inst_helper;
};
} // namespace asst
