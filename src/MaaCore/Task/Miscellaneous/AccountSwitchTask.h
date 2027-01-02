#pragma once
#include "Task/AbstractTask.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Common/AsstTypes.h"

namespace asst
{
class AccountSwitchTask : public AbstractTask
{
public:
    using AbstractTask::AbstractTask;
    virtual ~AccountSwitchTask() noexcept override = default;

    void set_account(std::string account) { m_account = std::move(account); }

    void set_client_type(std::string client_type) { m_client_type = std::move(client_type); }

private:
    struct ListBounds
    {
        int min_x = 0;
        int max_x = 0;
        int min_y = 0;
        std::optional<int> clip_bottom;
        std::optional<Rect> excluded_rect;

        bool is_excluded(int x, int y) const noexcept;
    };

    enum class SelectResult
    {
        NotFound,
        Selected,
        ListClosed,
        Ambiguous,
    };

    virtual bool _run() override;

    // 导航至账号管理页
    bool navigate_to_start_page();
    // 同帧检查登录按钮可见性（列表未遮挡）及当前账号是否匹配目标账号
    std::pair<bool, bool> inspect_current_account(const char* current_task, const char* login_task) const;
    // 账号列表里面点登录
    bool click_manager_login_button();
    // 打开账号列表
    bool show_account_list();
    SelectResult swipe_and_select(const ListBounds& bounds, const char* login_task, bool to_top = false);
    // 往下滑账号列表
    void swipe_account_list(bool to_top = false);
    // 在列表可见区域内识别并点选目标账号
    SelectResult select_account(const ListBounds& bounds, const char* login_task);

    static ListBounds compute_list_bounds(
        const Rect& current_roi,
        const Rect& list_roi,
        const std::optional<Rect>& trash_roi);

    std::string m_account;
    std::string m_client_type; // 客户端类型
    const std::vector<std::string> SupportedClientType = { "Official",
                                                           "Bilibili",
                                                           "txwy",
                                                           "YoStarKR" /*, "YoStarEN", "YoStarJP" */ };
};
}
