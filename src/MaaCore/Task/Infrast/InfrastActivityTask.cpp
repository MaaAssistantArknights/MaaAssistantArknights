#include "InfrastActivityTask.h"

#include <string>

#include <boost/regex.hpp>

#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Utils/Logger.hpp"
#include "Vision/RegionOCRer.h"

bool asst::InfrastActivityTask::_run()
{
    LogTraceFunction;

    for (size_t i = 0; i != max_num_of_facilities(); ++i) {
        if (need_exit()) {
            return false;
        }
        m_cur_facility_index = static_cast<int>(i);

        // 活动室集中在基建主界面右侧走廊；退出房间后视图可能回到居中位置，逐间重新滑到最右。
        // SwipeToTheRight 是单次滑动，布局宽的账号需要连滑几次才到边缘，滑到底后再滑不会再有位移
        for (int swipe = 0; swipe != RightSwipeTimes; ++swipe) {
            ProcessTask(*this, { "InfrastActivitySwipeToRight" }).run();
            // 拖动后镜头有惯性平移动画，等画面稳定再继续
            sleep(800);
        }

        // 活动室只支持常规模式，自定义排班的房间配置对其无效
        if (check_room_shift_intent() != RoomShiftIntent::Shift) {
            continue;
        }

        if (!enter_facility(static_cast<int>(i), false)) {
            // 入口只识别当前画面已有的，超出实际建造数量属于正常结束
            LogInfo << "activity room not found, stop at index" << i;
            break;
        }

        const bool ret = handle_room();
        click_return_button();
        if (!ret) {
            return false;
        }
    }

    return true;
}

bool asst::InfrastActivityTask::handle_room()
{
    LogTraceFunction;

    const int trust = read_room_trust();
    if (trust < 0) {
        // 读不到信赖时不换人，避免误把未满的干员换出去
        LogWarn << "failed to read activity room trust, keep room unchanged" << m_cur_facility_index;
        return true;
    }

    LogInfo << "activity room trust" << trust << "facility index" << m_cur_facility_index;
    if (trust < OperFullTrustValue) {
        return true;
    }

    return replace_oper();
}

int asst::InfrastActivityTask::read_room_trust()
{
    LogTraceFunction;

    // 房间页左下角固定显示当前使用者信赖百分比，数值随信赖增长实时刷新
    for (int i = 0; i != TrustRecognizeRetryTimes; ++i) {
        if (need_exit()) {
            return -1;
        }

        RegionOCRer analyzer(ctrler()->get_image());
        analyzer.set_task_info("InfrastActivityTrust");
        if (!analyzer.analyze()) {
            sleep(300);
            continue;
        }

        const std::string& raw = analyzer.get_result().text;
        const boost::regex non_digit("[^0-9]");
        const std::string digits = boost::regex_replace(raw, non_digit, "");
        LogTrace << "activity trust text" << raw << "digits" << digits;
        if (digits.empty()) {
            sleep(300);
            continue;
        }

        // 信赖是 0~200 的百分比，位数超长说明识别串里混进了别的数字，按失败重试
        if (digits.size() > 3) {
            LogWarn << "unexpected activity room trust text" << digits;
            sleep(300);
            continue;
        }

        return std::stoi(digits);
    }

    return -1;
}

bool asst::InfrastActivityTask::replace_oper()
{
    LogTraceFunction;

    // 先点侧栏 ｢使用者｣ 打开当前使用者信息面板，再点立绘直接进入干员列表，
    // 不需要先召回现任；空房间没有使用者，此处识别不到即视为保持原样
    if (!ProcessTask(*this, { "InfrastActivityEnterUserPanel" }).run()) {
        LogWarn << "activity room user panel not found, keep room unchanged";
        return true;
    }

    if (!ProcessTask(*this, { "InfrastActivityEnterOperList" }).run()) {
        LogWarn << "activity room operator list not opened";
        return false;
    }

    // 列表默认按信赖值升序，置顶第一张是本间现任（带 ACTIVITY 标记），
    // 第二张即当前可选的最低信赖干员；换人后下一轮再判断是否又满
    if (!ProcessTask(*this, { "InfrastActivitySelectOper" }).run()) {
        return false;
    }

    if (!ProcessTask(*this, { "InfrastActivityConfirmButton" }).run()) {
        return false;
    }

    LogInfo << "activity room operator replaced" << m_cur_facility_index;
    return true;
}
