#pragma once
#include "InfrastProductionTask.h"

namespace asst
{
// 活动室换班：使用者信赖满 200% 时换入一名信赖未满的干员，未满则保持原样。
// 活动室使用者不计入 ｢进驻｣ ，仍可同时进驻其他设施；一名干员同时只能在 1 间活动室，
// 因此换人时跳过列表置顶的现任（本间使用者），取下一张卡。
class InfrastActivityTask final : public InfrastProductionTask
{
public:
    using InfrastProductionTask::InfrastProductionTask;
    virtual ~InfrastActivityTask() override = default;

    // 活动室建造上限 6 间，后续版本扩到 8 间；按识别到的数量为准，上限只用于防死循环
    virtual size_t max_num_of_facilities() const noexcept override { return MaxActivityRooms; }

    // 每间活动室只有 1 个使用者
    virtual size_t max_num_of_opers() const noexcept override { return 1ULL; }

protected:
    virtual bool _run() override;

private:
    // 处理当前已进入的活动室，返回 false 表示流程异常
    bool handle_room();
    // 读取房间页左下角的当前使用者信赖百分比，识别失败返回 -1
    int read_room_trust();
    // 打开使用者信息面板与干员列表，换入一名信赖未满的干员
    bool replace_oper();

    static constexpr size_t MaxActivityRooms = 8;
    static constexpr int RightSwipeTimes = 8;
    static constexpr int OperFullTrustValue = 200;
    static constexpr int TrustRecognizeRetryTimes = 3;
};
}
