#include "RoguelikeCoppersRecastTaskPlugin.h"

#include <string>
#include <string_view>

#include "Config/TaskData.h"
#include "Common/AsstTypes.h"
#include "Controller/Controller.h"
#include "Task/ProcessTask.h"
#include "Task/Roguelike/Map/RoguelikeBoskyPassageMap.h"
#include "Utils/Logger.hpp"

// 投币入口：不期而遇插件在树洞常乐节点识别到事件 ｢掷地有声｣ 后运行该任务，触发本插件
constexpr std::string_view StartTask = "JieGarden@Roguelike@CoppersRecast-Start";
// ｢还能再投一次｣ 的面板：钱卡（衡如常/厉如锋）或进节点选项（欣然应允/来就来）
constexpr std::string_view PanelTask = "JieGarden@Roguelike@CoppersRecast-Panel";
// 事件横幅：左下角挂着 ｢掷地有声｣ 说明人还在这个常乐节点里，只是停在剧情对话上
constexpr std::string_view InEventTask = "JieGarden@Roguelike@CoppersRecast-InEvent";
// 推进剧情对话（只在这种情况下才点屏幕，避免回到地图上盲点）
constexpr std::string_view TapTask = "JieGarden@Roguelike@CoppersRecast-Tap";
// 探针没命中时的占位任务（永远命中、什么都不做）。
// 探针要是直接空跑一个不存在的界面，ProcessTask 会返回失败并回调 SubTaskError，
// 客户端会当成一次任务失败（弹提示、计入「任务失败」成就），一轮探测能刷好几条。
// 把占位任务排在最后，探针永远「成功」，靠 get_last_task_name() 判断真正命中的是哪一个。
constexpr std::string_view ProbeMissTask = "JieGarden@Roguelike@CoppersRecast-ProbeMiss";
// 回地图后重进常乐节点用到的任务。它们都是「上游任务的截断副本」：
// 用 baseTask 继承识别参数（模板/roi/算法/点击动作），但 next 显式写成 []，
// 免得把路由/遭遇插件的后续链条一起拖起来——StageEncounterJudgeOption 的兜底是
// ExitThenAbandon，一旦接上去就会真的退出并放弃这一局。
// MapCheckTask 只认不点：点哪颗节点由插件按路由记下来的当前节点像素（curr_pos）直接点击，
// 不能再用「整图扫常乐模板 + ClickSelf」——地图上有两颗常乐时，分数最高的往往不是本轮该进的那颗。
constexpr std::string_view MapCheckTask = "JieGarden@Roguelike@CoppersRecast-MacroMapCheck";
constexpr std::string_view NodeEnterTask = "JieGarden@Roguelike@CoppersRecast-MacroNodeEnter";
constexpr std::string_view NodeTap1Task = "JieGarden@Roguelike@CoppersRecast-MacroNodeTap1";
constexpr std::string_view NodeTap2Task = "JieGarden@Roguelike@CoppersRecast-MacroNodeTap2";
// 扫不到节点时用来把插画推掉的单次中点（整轮最多两次）
constexpr std::string_view CenterTapTask = "JieGarden@Roguelike@CoppersRecast-MacroCenterTap";
// 重进节点的重试次数：界园地图上「点常乐节点 → 进入 → 点两下中心」正常两秒内就该回到面板。
// 给到 8 次（约 20 秒）足够扛住插画/动画拖慢，再不行就是节点真的不可点了。
constexpr int ReopenAttempts = 8;
// 一整轮的投币流程
constexpr std::string_view RoundTask = "JieGarden@Roguelike@CoppersRecast-Round";
// 投哪种钱、拿什么奖励，由插件在开跑前重设基准任务
constexpr std::string_view PickTask = "JieGarden@Roguelike@CoppersRecast-Pick";
constexpr std::string_view PickHengTask = "JieGarden@Roguelike@CoppersRecast-PickHeng";
constexpr std::string_view PickLiTask = "JieGarden@Roguelike@CoppersRecast-PickLi";
constexpr std::string_view RewardTask = "JieGarden@Roguelike@CoppersRecast-Reward";
constexpr std::string_view RewardCoinTask = "JieGarden@Roguelike@CoppersRecast-RewardCoin";
constexpr std::string_view RewardCandleTask = "JieGarden@Roguelike@CoppersRecast-RewardCandle";
constexpr std::string_view RewardRelicTask = "JieGarden@Roguelike@CoppersRecast-RewardRelic";

// 每 6 次为一轮，刷钱段和藏品段共用同一套节奏：
// 刷钱段前 5 次投「衡如常」拿 65 源石锭，藏品段前 5 次投「厉如锋」拿 6 件藏品；
// 两段的第 6 次都投「厉如锋」换 6 烛火 —— 每投一次扣 1 烛火，靠这一次补回来才投得下去。
// 投衡炸火不影响节奏；投厉炸火（没换到烛火）时离开结果弹窗回到接受页，
// 下一轮仍按这一轮设好的 Li + Candle 重投一次，重投不占次数。
constexpr int RoundsPerCycle = 6;

// 炸火收场的终点：点掉结果页对勾就收链，插件据此知道「这一投没成」。
// 成功收在 -RoundEnd，炸火收在 -RoundFail / -LeaveDone，两者分开才能补投烛火。
constexpr std::string_view RoundFailTask = "JieGarden@Roguelike@CoppersRecast-RoundFail";
constexpr std::string_view LeaveDoneTask = "JieGarden@Roguelike@CoppersRecast-LeaveDone";
constexpr std::string_view LeaveEndTask = "JieGarden@Roguelike@CoppersRecast-LeaveEnd";
// 炸火后「离开 + 确定」回到的接受页（那一行是「欣然应允 / 来就来」）。
// 炸火收尾只认这一页，别拿 -InEvent 的「掷地有声」横幅当面板：横幅在确认框/过场画面上也挂着。
constexpr std::string_view AcceptPageTask = "JieGarden@Roguelike@CoppersRecast-AcceptPage";
// 连续补烛火最多试几次：一直炸火说明界面不对，别再烧资源
constexpr int MaxCandleRetries = 3;

// ===== 宏快路径 =====
// 一整轮的界面顺序完全固定，每个选项位置也固定，所以全程按坐标连点，
// 只在「骰子落定、结果页出来」那一处识别一次，判断这一投是成还是炸火：
//   点屏幕中心（不点选项卡不弹）→ 欣然应允/来就来 → 确定这么做
//   → 钱卡（衡如常/厉如锋）→ 确定这么做 → 结果页对勾
//   →［判成败］→ 奖励项（收下/要兵器一对/要酒一壶）→ 确定这么做
//   → 收藏品弹窗连点（仅拿藏品）→ 点屏幕中心回地图
// 坐标见 JieGarden.json 里 -Macro* 任务的 specificRect（1280x720 基准）。
// 「确定这么做」是卡片右侧浮出的暗红圆盘底部的白底红勾圆钮，纵向恒等于选中行 +81px，
// 所以那三步用模板 DialogConfirmRed.png 定位，不硬编码。
constexpr std::string_view MacroFirstTask = "JieGarden@Roguelike@CoppersRecast-MacroFirst";
constexpr std::string_view MacroResumeTask = "JieGarden@Roguelike@CoppersRecast-MacroResume";
// 真正点钱卡的那一步。必须换这个节点的 baseTask，不能换成 -MacroPick 本身：
// -MacroPick 自己的 next 指向 -MacroPickRow，一旦让它继承 ClickRect，就会先点一下再点一下，
// 第二下把卡片取消选中，后面的「确定这么做」模板必然匹配失败（客户端弹成就「喜报」）。
constexpr std::string_view MacroPickRowTask = "JieGarden@Roguelike@CoppersRecast-MacroPickRow";
constexpr std::string_view MacroPickHengTask = "JieGarden@Roguelike@CoppersRecast-MacroPickHeng";
constexpr std::string_view MacroPickLiTask = "JieGarden@Roguelike@CoppersRecast-MacroPickLi";
// 判成败之后的下半段：点两下中心 → 点奖励项 → 确定 → 收尾（弹窗 / 直接回地图）
constexpr std::string_view MacroRewardSceneTask = "JieGarden@Roguelike@CoppersRecast-MacroRewardScene";
constexpr std::string_view MacroRewardTask = "JieGarden@Roguelike@CoppersRecast-MacroReward";
constexpr std::string_view MacroRewardCoinTask = "JieGarden@Roguelike@CoppersRecast-MacroRewardCoin";
constexpr std::string_view MacroRewardCandleTask = "JieGarden@Roguelike@CoppersRecast-MacroRewardCandle";
constexpr std::string_view MacroRewardRelicTask = "JieGarden@Roguelike@CoppersRecast-MacroRewardRelic";
constexpr std::string_view MacroAfterRewardTask = "JieGarden@Roguelike@CoppersRecast-MacroAfterReward";
constexpr std::string_view MacroAfterRewardPlainTask =
    "JieGarden@Roguelike@CoppersRecast-MacroAfterRewardPlain";
constexpr std::string_view MacroAfterRewardPopupTask =
    "JieGarden@Roguelike@CoppersRecast-MacroAfterRewardPopup";
// 只认不点的成败探针：投完钱到底是拿到奖励，还是炸火只剩「离开」
constexpr std::string_view MacroProbeRewardTask = "JieGarden@Roguelike@CoppersRecast-MacroProbeReward";
constexpr std::string_view MacroProbeLeaveTask = "JieGarden@Roguelike@CoppersRecast-MacroProbeLeave";
// 奖励列表是滑入的（0.5~1.1 秒），单次探测必然探空；-MacroProbeWait 是恒命中的轮询占位，
// 每圈重试「奖励 / 炸火」两个探针，超时后它自己走 exceededNext 落到 -CoppersRecast-ProbeMiss。
constexpr std::string_view MacroProbeWaitTask = "JieGarden@Roguelike@CoppersRecast-MacroProbeWait";
// 宏链崩了的哨兵落点。命中就说明某步确认圆钮没匹配上，要整段退回慢链。
// 用独立任务而不是让流程 RetryFailed：后者会往客户端抛 SubTaskError，攒几次弹成就「喜报」。
constexpr std::string_view MacroPreMissTask = "JieGarden@Roguelike@CoppersRecast-MacroPreMiss";
constexpr std::string_view MacroPostMissTask = "JieGarden@Roguelike@CoppersRecast-MacroPostMiss";
// 收工前的一次性清理：跑一遍收藏品页的轮询扫描器（认到「继续」点继续、认到末页灰 ✕ 点关闭），
// 之后它自己接到剧情段（认到地图上的常乐节点就停手），最后收在 -MacroCleanupDone。
// 整条链每个识别列表的最后一个候选都是恒命中的 JustReturn，所以不可能 RetryFailed，
// 也就不会往客户端抛 SubTaskError（那会弹成就「喜报」）；认不到任何界面时一下都不点。
constexpr std::string_view MacroPopScanTask = "JieGarden@Roguelike@CoppersRecast-MacroPopScan";
constexpr std::string_view MacroCleanupDoneTask = "JieGarden@Roguelike@CoppersRecast-MacroCleanupDone";

// 宏路径连续认错几次就整局退回慢链：多半是分辨率或 UI 改版让坐标对不上了
constexpr int MaxMacroFailStreak = 2;

// 等面板时最多点几次屏幕中间推进对话。
// 用户实测：每个场景要点两下中心选项才浮出，所以 3 次够用；再多就是界面已经不对了，
// 继续点只会在地图上盲点（就是「回地图后一直点屏幕中间」）。
constexpr int TapLimit = 3;

// 等面板时最多看多少轮（每轮约 1.2 秒，够一段剧情对话走完）
constexpr int PanelWaitLoops = 12;

// 连续多少次「既没有面板也没有事件横幅」才认定已经离开这个节点。
// 刚点完「收下」「离开」时画面在过渡，单帧落空不代表人走了；
// 但也不能像以前那样把 12 轮全空等完（实测在地图上一动不动 35 秒），所以给个 3 次上限。
constexpr int PanelMissLoops = 3;

bool asst::RoguelikeCoppersRecastTaskPlugin::load_params([[maybe_unused]] const json::value& params)
{
    if (m_config->get_theme() != RoguelikeTheme::JieGarden) {
        return false;
    }
    if (m_config->get_mode() != RoguelikeMode::CoppersRecast) {
        return false;
    }

    m_recast_count = m_config->get_coppers_recast_count();
    m_relic_count = m_config->get_coppers_recast_relic_count();
    m_finished = 0;

    LogInfo << __FUNCTION__ << "| recast:" << m_recast_count << "| relic:" << m_relic_count;
    return m_recast_count + m_relic_count > 0;
}

bool asst::RoguelikeCoppersRecastTaskPlugin::verify(const AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }

    return details.get("details", "task", "").ends_with(StartTask);
}

void asst::RoguelikeCoppersRecastTaskPlugin::reset_in_run_variables()
{
    m_finished = 0;
    m_need_candle = false;
    m_candle_retries = 0;
    m_first_at_node = true;
    m_macro_fail_streak = 0;
    m_ended_on_map = false;
}

void asst::RoguelikeCoppersRecastTaskPlugin::finish_keep_run()
{
    LogTraceFunction;

    // **绝不能用 m_control_ptr->exit_then_stop()**。
    // 它跑的是 theme@Roguelike@ExitThenAbandon，而 JieGarden 这条链是
    //   next: [自己, theme@Roguelike@Abandon]
    // 左上角那颗 ✕ 在节点地图上永远命中（20261212 日志 score 0.999964），于是它一遍遍点 ✕，
    // 永远走不到 Abandon；客户端每 0.65 秒吐一条「已放弃本次探索」，实测连刷 18 分钟，
    // 整个任务卡死在那儿，只能人手动接管。上游那句「先退出再停」在本主题根本不成立。

    // 收工前做一次「认得到才点」的清理，把还挡在地图上的收藏品页、剧情页推掉：
    // -MacroPopScan 只认官方那两张模板（继续 / 末页灰 ✕），认不到就一路落到 -MacroStoryEnter，
    // 那里再认一次地图上的常乐节点——真回到地图就一个手指都不再点。
    // 整条链每个识别列表都以恒命中的 JustReturn 收尾，所以这个 ProcessTask 永远返回 true，
    // 不会有 SubTaskError 冒到客户端去。
    ProcessTask cleanup(*this, { std::string(MacroPopScanTask), std::string(MacroCleanupDoneTask) });
    cleanup.set_retry_times(0);
    cleanup.run();

    // 禁用主任务：RoguelikeControlTaskPlugin 收尾用的就是这一招（set_enable(false) 即收链）。
    // 界面原地停在节点地图，本局进度完整保留，下次启动的入口链会接着刷这一局。
    m_task_ptr->set_enable(false);
}

bool asst::RoguelikeCoppersRecastTaskPlugin::_run()
{
    LogTraceFunction;

    // 每次接管都意味着刚点开一个新的常乐节点，第一轮要把「欣然应允／来就来」一起点掉
    m_first_at_node = true;

    const int total = m_recast_count + m_relic_count;
    if (m_finished >= total) {
        LogInfo << __FUNCTION__ << "| all rounds finished:" << m_finished << "/" << total << "| stop and keep the run";
        // 投完只停任务、不退出也不放弃：这一局的进度要留给下一次继续刷（入口链会接着打这一局）。
        finish_keep_run();
        return true;
    }

    // 本模式的每一步都是花真资源换收益，资源里少一个任务名就会让 ProcessTask 直接报
    // UnknownTask 并回调 SubTaskError（客户端记一次任务失败，连击就弹成就），任务当场中止。
    // 这里先确认探针的占位任务在，缺了就停手并留一条明确的日志，而不是一路报错。
    if (Task.get(ProbeMissTask) == nullptr) {
        LogError << __FUNCTION__ << "| task" << ProbeMissTask
                 << "is missing in resource, stop the recast without touching the game";
        return true;
    }

    // 一个常乐节点里可以连着投很多次，所以在这里循环；投完一轮由 -reopen_node 自己
    // 把同一个常乐节点重新点开，绝不把控制权交还给路由插件（那等于让普通肉鸽接管这一局）。
    while (m_finished < total) {
        // 用户在客户端点了停止：立刻收手，别把这一轮的界面留在半路，
        // 也避免停止请求被这一层循环拖住（那会让「结束任务→再启动」卡在停止中）
        if (need_exit()) {
            LogInfo << __FUNCTION__ << "| stopped by user," << m_finished << "/" << total << "done";
            return true;
        }

        // 只识别、不点屏幕：后面不管是宏还是慢链，都会自己处理「点两下中心让选项浮出」，
        // 在这里先点一遍只会多点（用户实测的「一直点屏幕中间」）。
        if (!wait_for_panel(false)) {
            // 已经投过至少一次还看不到面板：说明上一轮结束后回到了地图。
            // 这里必须自己重进节点，不能 return true 交给路由插件（那等于让普通肉鸽接管这一局）。
            if (m_finished > 0) {
                if (reopen_node()) {
                    m_first_at_node = true;
                    m_ended_on_map = false;
                    continue;
                }
                LogError << __FUNCTION__ << "| cannot reopen the bosky passage node," << m_finished << "/" << total
                         << "done, stop the recast and KEEP the run (never hand it to normal play)";
                finish_keep_run();
                return true;
            }
            // 一次都还没投：入口链刚把我们叫起来但面板没认出来，这一局还没动过，
            // 放开格子交回入口链重试就行，谈不上放弃。
            auto& bosky_map = RoguelikeBoskyPassageMap::get_instance();
            const size_t curr = bosky_map.get_curr_pos();
            bosky_map.set_unvisited(curr);
            LogInfo << __FUNCTION__ << "| panel not recognised before the first round," << m_finished << "/" << total
                    << "done, reopen node" << curr << "(" << bosky_map.get_node_x(curr) << ","
                    << bosky_map.get_node_y(curr) << ") for the next entry";
            return true;
        }

        // 上一投投厉炸火、没换到烛火：这一轮先补一口烛火，补完再回原节奏。
        // 补的这次不计数（重投不是计划内的那一投），成功后接着按原编号往下走。
        const bool is_retry = m_need_candle;

        RecastType type = RecastType::Li;
        RecastReward reward = RecastReward::Candle;
        bool in_coin_phase = false;
        if (!is_retry) {
            // 分两个阶段，都按「投满几次」算、跨常乐节点继续编号：
            // 刷钱段（前 recast 次）5 衡 1 厉 —— 衡如常收 65 源石锭，第 6 次厉如锋换 6 烛火；
            // 藏品段（随后 relic 次）5 厉 1 烛火 —— 厉如锋拿藏品，第 6 次仍换烛火。
            // 两段都靠每 6 次里那一次「要酒一壶」把这一轮烧掉的烛火补回来，长期才投得下去。
            in_coin_phase = m_finished < m_recast_count;
            const int index_in_phase = in_coin_phase ? m_finished : m_finished - m_recast_count;
            const bool is_candle_round = index_in_phase % RoundsPerCycle == RoundsPerCycle - 1;

            reward = is_candle_round ? RecastReward::Candle : RecastReward::Relic;
            if (in_coin_phase) {
                type = is_candle_round ? RecastType::Li : RecastType::Heng;
                reward = is_candle_round ? RecastReward::Candle : RecastReward::Coin;
            }
        }

        const char* phase = is_retry ? "candle-retry"
                                     : (in_coin_phase ? "coin(衡如常刷源石锭)" : "relic(厉如锋拿藏品)");
        LogInfo << __FUNCTION__ << "| round" << m_finished + 1 << "/" << total << "| phase:" << phase
                << "| type:" << (type == RecastType::Li ? "Li(厉如锋)" : "Heng(衡如常)")
                << "| reward:" << (reward == RecastReward::Candle ? "Candle(要酒一壶)"
                                   : reward == RecastReward::Relic ? "Relic(要兵器一对)"
                                                                   : "Coin(收下源石锭)");

        // 炸火之后补烛火那一投和正常一投走同一条路：离开 + 确认后停在事件接受页（「来就来」），
        // 与刚进节点同态，宏链照样能走；宏若落空，run_once 内部自己退回慢链。
        const RoundOutcome outcome = run_once(type, reward);
        // 停止请求可能正好落在这一轮中间：此时 -Round 会被打断返回「成功」，
        // 不能把它算成投完一次，也别再继续下一轮
        if (need_exit()) {
            LogInfo << __FUNCTION__ << "| stopped by user during round" << m_finished + 1;
            return true;
        }

        if (outcome == RoundOutcome::Broken) {
            // 认不出界面就不再往下走：本模式的每一步都是花真钱换收益，宁可停下任务也不盲点。
            // 不放弃本局——进度留着，玩家自己看一眼再决定怎么处理
            LogWarn << __FUNCTION__ << "| round" << m_finished + 1 << "failed, stop and keep the run";
            finish_keep_run();
            return true;
        }

        if (outcome == RoundOutcome::Failed) {
            if (type == RecastType::Li) {
                // 投厉炸火：不管在刷钱段还是藏品段，都要补一次「厉如锋 + 要酒一壶」把烛火拿回来。
                // 不计数，下一轮接着补；连续几次都失败说明界面不对，停下来别再烧资源。
                if (++m_candle_retries > MaxCandleRetries) {
                    LogWarn << __FUNCTION__ << "| candle retry exceeded" << MaxCandleRetries << ", stop and keep the run";
                    finish_keep_run();
                    return true;
                }
                m_need_candle = true;
                LogInfo << __FUNCTION__ << "| li failed, cast again for candle, retry" << m_candle_retries;
            }
            else {
                // 投衡炸火不影响节奏：算作这一投已完成，继续下一轮
                LogInfo << __FUNCTION__ << "| heng failed, keep the rhythm";
                ++m_finished;
            }

            // 炸火结果的弹窗只有「离开」。实测顺序是：
            //   结果弹窗（「倒霉啊」+ 离开）→ 点离开 → 约 5 秒后才弹「确定这么做？」→ 点确定
            //   → 回到事件接受页（这一行这时写作「来就来」）
            // 「来就来」不是在结果弹窗上出现的（以前在这里探它，每次都落空，还白点 3 下中心），
            // 也不再只等 1.5 秒就去认确认框（框还没弹出来就收链，确认框留在屏幕上）。
            // 交给 -LeaveEnd：认「离开」点掉 → -ConfirmEnd 用 OCR 轮询等确认框出现并点掉 → -LeaveDone。
            LogInfo << __FUNCTION__ << "| failed round, leave the result dialog and confirm";
            ProcessTask exit_round(*this, { std::string(LeaveEndTask) });
            exit_round.set_retry_times(0);
            exit_round.run();

            // 确认框点掉后应停在事件接受页（「来就来」），状态等同于刚进节点。
            // 只认到这一页才按「刚进节点」的宏开局继续；认不到说明没回到接受页
            // （还卡在确认框/过场，或者已经回到地图），这时别拿「掷地有声」横幅当面板就绪
            // 直接盲跑宏链（确认框上它照样命中，后面每一轮都在盲点），而是走回地图重进的那条路。
            if (probe(AcceptPageTask)) {
                m_first_at_node = true;
                m_ended_on_map = false;
                continue;
            }
            LogWarn << __FUNCTION__ << "| not on the accept page after leaving, reopen the node from the map";
            if (reopen_node()) {
                m_first_at_node = true;
                m_ended_on_map = false;
                continue;
            }
            LogError << __FUNCTION__ << "| cannot get back to the playtime node," << m_finished << "/" << total
                     << "done, stop the recast and KEEP the run (never hand it to normal play)";
            finish_keep_run();
            return true;
        }

        if (is_retry) {
            m_need_candle = false;
            m_candle_retries = 0;
            LogInfo << __FUNCTION__ << "| candle recovered, back to round" << m_finished + 1;
            continue;
        }

        ++m_finished;
        // 走宏成功时 -MacroBack 已经点过屏幕中心、并等了 0.8 秒，人肯定已经回地图了，
        // 这里一个手指都不用再点：以前每轮都要再过一遍 wait_for_panel，它会连点中心最多 6 下
        // （每下 postDelay 1.2 秒，合计七八秒），用户看到的就是「回到节点地图后一直点屏幕中间」。
        // 只有慢链成功那种情况才需要补点：慢链收在 -RoundEnd / -DialogueSkip，可能还停在插画上。
        if (!m_ended_on_map && probe(InEventTask)) {
            wait_for_panel(true);
        }
        // 出节点前把这一格重新标成「未访问」：投币是「回地图 → 再点同一个常乐节点进去」的循环，
        // 而路由插件点完就把格子记成已访问，不放开的话下一轮它会跳过常乐，
        // 去点优先级更低的邻居节点（就是「投完一次钱就乱点旁边的节点」那个现象）。
        {
            auto& bosky_map = RoguelikeBoskyPassageMap::get_instance();
            const size_t curr = bosky_map.get_curr_pos();
            bosky_map.set_unvisited(curr);
            LogInfo << __FUNCTION__ << "| round" << m_finished << "/" << total << "done, reopen node" << curr
                    << "(" << bosky_map.get_node_x(curr) << "," << bosky_map.get_node_y(curr) << ")";
        }
        if (m_finished >= total) {
            break;
        }
        // 还没投够：**自己**把同一个常乐节点重新点开，绝不再 return true
        // ——交还给 RoguelikeRoutingTaskPlugin 就是让普通肉鸽接管这一局（打关、招募、
        // 烧完生命再换新局），投币循环等于被放弃，用户明确不允许。
        if (reopen_node()) {
            m_first_at_node = true; // 刚重新进节点，第一轮要连「欣然应允／来就来」一起点
            m_ended_on_map = false;
            continue;
        }

        // 重进不去（地图上没有可点的常乐节点、或者点了没反应）：
        // 也不交给普通肉鸽。按「投满次数」同一套收尾——只停任务、不退出也不放弃这一局，
        // 界面停在节点地图上，下次启动还能接着刷。
        LogError << __FUNCTION__ << "| cannot reopen the bosky passage node," << m_finished << "/" << total
                 << "done, stop the recast and KEEP the run (never hand it to normal play)";
        finish_keep_run();
        return true;
    }

    LogInfo << __FUNCTION__ << "| all rounds finished:" << m_finished << "/" << total << "| stop and keep the run";
    finish_keep_run();
    return true;
}

bool asst::RoguelikeCoppersRecastTaskPlugin::reopen_node()
{
    LogTraceFunction;

    // 先把这个格子重新标成「未访问」：路由插件点完就记成已访问，
    // 不放开的话它会跳过常乐去点优先级更低的邻居节点。
    auto& bosky_map = RoguelikeBoskyPassageMap::get_instance();
    const size_t target = bosky_map.get_curr_pos();
    const int tx = bosky_map.get_node_x(target);
    const int ty = bosky_map.get_node_y(target);
    bosky_map.set_unvisited(target);

    // 要重进的节点就是路由插件本轮选中的 curr_pos（常乐，实测像素已知）。
    // 以前这里是用整图单模板扫描（CoppersRecast-MacroNodeTap）让匹配器自己挑一颗常乐点，
    // 地图上同时出现两颗常乐时（解锁了另一个常乐节点）分数排序会把另一颗排在前面，
    // 于是「老是走到那里」：进的是另一颗常乐的事件，等不到钱卡面板、8 次重试全败、停任务。
    RoguelikeBoskyPassageMap::BoskyPassageMapConfig bosky_config;
    if (const TaskPtr config_task = Task.get("JieGarden@RoguelikeRoutingConfig_BoskyPassage")) {
        bosky_config = config_task->special_params;
    }
    const auto [px, py] = bosky_map.get_node_click_point(target, bosky_config);
    if (px < 0 || py < 0) {
        LogError << __FUNCTION__ << "| invalid click point for node" << target << "(" << tx << "," << ty << ")";
        return false;
    }

    for (int attempt = 1; attempt <= ReopenAttempts; ++attempt) {
        if (need_exit()) {
            return false;
        }

        // ① 先确认人真的回到了节点地图：单模板扫一眼常乐图标（只认不点）。
        //    认不到就说明还停在结果插画/剧情上，点地图坐标只会点空。
        ProcessTask map_check(*this, { std::string(MapCheckTask), std::string(ProbeMissTask) });
        map_check.set_retry_times(0);
        map_check.run();
        if (std::string_view(map_check.get_last_task_name()) != MapCheckTask) {
            LogWarn << __FUNCTION__ << "| attempt" << attempt << "| no playtime node recognised on the map";
            // 慢链收尾时可能还停在结果插画上，此时地图不可见，扫不到节点。
            // 点一下中心把插画推掉再扫；整轮最多两次，绝不连点。
            if (attempt <= 2) {
                ProcessTask back(*this, { std::string(CenterTapTask) });
                back.set_retry_times(0);
                back.run();
            }
            else {
                sleep(500);
            }
            continue;
        }

        // ② 点回当前节点（curr_pos）本身；像素由路由插件识别到它时实测记录，
        //    get_node_click_point 给的正是节点图标中心。postDelay 500 等右侧「进入」浮出。
        LogInfo << __FUNCTION__ << "| attempt" << attempt << "| click current node" << target << "(" << tx << "," << ty
                << ") at (" << px << "," << py << ")";
        ctrler()->click(Point(px, py));
        sleep(500);

        // ③ 点右侧「进入」，再点两下中心把选项推出来——路由插件当初走通的就是这两步。
        ProcessTask enter(*this, { std::string(NodeEnterTask), std::string(ProbeMissTask) });
        enter.set_retry_times(0);
        enter.run();

        ProcessTask judge_click(*this, { std::string(NodeTap1Task), std::string(NodeTap2Task) });
        judge_click.set_retry_times(0);
        judge_click.run();

        // ④ 面板真的回来了才算重进成功
        if (wait_for_panel(false)) {
            LogInfo << __FUNCTION__ << "| reopened the playtime node" << target << "(" << tx << "," << ty
                    << ") on attempt" << attempt;
            return true;
        }
        LogWarn << __FUNCTION__ << "| attempt" << attempt << "| the panel did not come back";
    }
    return false;
}

bool asst::RoguelikeCoppersRecastTaskPlugin::probe(const std::string_view task)
{
    // 末尾挂一个永远命中的占位任务：探针落空时流程走占位、返回成功，
    // 就不会有 SubTaskError 冒到客户端去（那会被当成任务失败）。
    ProcessTask probe_task(*this, { std::string(task), std::string(ProbeMissTask) });
    probe_task.set_retry_times(0);
    if (!probe_task.run()) {
        return false;
    }
    return std::string_view(probe_task.get_last_task_name()) == task;
}

bool asst::RoguelikeCoppersRecastTaskPlugin::wait_for_panel(const bool allow_tap)
{
    int miss_loops = 0;
    int taps = 0;
    for (int i = 0; i < PanelWaitLoops; ++i) {
        if (need_exit()) {
            return false;
        }
        // 一次 ProcessTask 同时认「钱卡面板」和「事件横幅」：
        // 以前分两次跑（每次都要重新截图 + 跑两条识别），一轮空等能白花三四秒。
        ProcessTask probe_task(
            *this, { std::string(PanelTask), std::string(InEventTask), std::string(ProbeMissTask) });
        probe_task.set_retry_times(0);
        if (!probe_task.run()) {
            return false;
        }
        const std::string_view last = probe_task.get_last_task_name();
        if (last == PanelTask) {
            return true;
        }
        // 还在事件里。宏路径自己会点两下中心把选项点出来，所以 allow_tap=false 时直接放行，
        // 绝不能在这里先点一遍——那正是「进节点/回地图后点屏幕中间好多次」的来源。
        if (last == InEventTask) {
            if (!allow_tap) {
                return true;
            }
            // 点够次数了横幅还在：多半是离开节点后残留的插画底色，继续点就会在地图上盲点
            // （用户看到的「回地图后一直点屏幕中间」）。这时候认输，交还给路由插件。
            if (taps >= TapLimit) {
                LogInfo << __FUNCTION__ << "| tapped" << taps << "times but banner persists, treat as left the node";
                return false;
            }
            ++taps;
            miss_loops = 0;
            ProcessTask(*this, { std::string(TapTask) }).set_retry_times(0).run();
            continue;
        }
        // 横幅和面板都不在了：可能是过渡帧，也可能是已经回到地图。
        // 连续几次都看不到才认输，交还给路由插件去找下一个常乐节点。
        if (++miss_loops >= PanelMissLoops) {
            LogInfo << __FUNCTION__ << "| panel and event banner both gone for" << miss_loops
                    << "loops, back to map";
            return false;
        }
        if (!sleep(400)) {
            return false;
        }
    }
    return false;
}

asst::RoguelikeCoppersRecastTaskPlugin::RoundOutcome
    asst::RoguelikeCoppersRecastTaskPlugin::run_once(const RecastType type, const RecastReward reward)
{
    const bool first_entry = m_first_at_node;
    m_first_at_node = false;

    if (m_macro_fail_streak < MaxMacroFailStreak) {
        if (const auto result = run_macro(type, reward, first_entry)) {
            m_macro_fail_streak = 0;
            return *result;
        }
        ++m_macro_fail_streak;
        LogWarn << __FUNCTION__ << "| macro path failed(" << m_macro_fail_streak << "/" << MaxMacroFailStreak
                << "), fall back to the step chain";
    }
    return run_step(type, reward);
}

std::optional<asst::RoguelikeCoppersRecastTaskPlugin::RoundOutcome>
    asst::RoguelikeCoppersRecastTaskPlugin::run_macro(
        const RecastType type,
        const RecastReward reward,
        const bool first_entry)
{
    LogTraceFunction;

    Task.set_task_base(
        std::string(MacroPickRowTask),
        std::string(type == RecastType::Li ? MacroPickLiTask : MacroPickHengTask));

    // 前半段不识别任何界面：点中心 → 欣然应允/来就来 → 确定 → 钱卡 → 确定 → 对勾，
    // 全靠坐标和固定延时推进。这一段的界面顺序是死的，加速收益也最大。
    ProcessTask pre(*this, { std::string(first_entry ? MacroFirstTask : MacroResumeTask) });
    pre.set_retry_times(0);
    if (!pre.run()) {
        LogWarn << __FUNCTION__ << "| macro pre-round did not finish";
        return std::nullopt;
    }
    if (std::string_view(pre.get_last_task_name()) == MacroPreMissTask) {
        // 某个确认圆钮没认到（选错了行、圆钮还没浮现、UI 改了）。这里不抛错，直接整段退回慢链，
        // 慢链从当前界面接着认，客户端也不会记一次任务失败（那会攒出成就「喜报」）。
        LogWarn << __FUNCTION__ << "| macro pre-round missed a confirm button, fall back to the step chain";
        return std::nullopt;
    }

    // 整条宏链只在奖励页识别一次：成功会出奖励项（收下/要兵器一对/要酒一壶），炸火只剩绿条「离开」。
    // 奖励列表是滑入的，所以列表末尾挂 -MacroProbeWait 做有界轮询（而不是只探一枪就判死）：
    // 20261129 的日志里单探一枪每轮都 ProbeMiss，下半段宏一次都没跑起来过。
    ProcessTask judge(
        *this,
        { std::string(MacroProbeRewardTask), std::string(MacroProbeLeaveTask), std::string(MacroProbeWaitTask),
          std::string(ProbeMissTask) });
    judge.set_retry_times(0);
    if (!judge.run()) {
        return std::nullopt;
    }
    const std::string_view got = judge.get_last_task_name();
    if (got == MacroProbeLeaveTask) {
        LogInfo << __FUNCTION__ << "| macro round failed, game left nothing but the leave bar";
        return RoundOutcome::Failed;
    }
    if (got != MacroProbeRewardTask) {
        LogWarn << __FUNCTION__ << "| result page is neither reward nor leave (" << got
                << "), hand the rest of this round to the step chain";
        return run_step(type, reward);
    }

    // 下半段也走宏：奖励项 → 确定 → 收尾。三种奖励只要位置对了就是同一条流水线，
    // 差别只在选哪一行、以及拿藏品时要多关一次收藏品弹窗。
    std::string_view macro_reward_task = MacroRewardCoinTask;
    switch (reward) {
    case RecastReward::Coin:
        macro_reward_task = MacroRewardCoinTask;
        break;
    case RecastReward::Candle:
        macro_reward_task = MacroRewardCandleTask;
        break;
    case RecastReward::Relic:
        macro_reward_task = MacroRewardRelicTask;
        break;
    }
    Task.set_task_base(std::string(MacroRewardTask), std::string(macro_reward_task));
    Task.set_task_base(
        std::string(MacroAfterRewardTask),
        std::string(reward == RecastReward::Relic ? MacroAfterRewardPopupTask : MacroAfterRewardPlainTask));

    ProcessTask post(*this, { std::string(MacroRewardSceneTask) });
    post.set_retry_times(0);
    const bool post_ok = post.run();
    const bool post_missed = std::string_view(post.get_last_task_name()) == MacroPostMissTask;
    if (!post_ok || post_missed) {
        // 下半段崩了（多半是奖励列表已经划走、或者弹窗次数比预期多）：
        // 界面这时停在奖励页，慢链的 -Reward/-AfterReward 认得到，交给它收尾。
        LogWarn << __FUNCTION__ << "| macro reward step did not finish(" << (post_missed ? "miss" : "error")
                << "), hand the rest to the step chain";
        m_ended_on_map = false;
        return run_step(type, reward);
    }
    // -MacroBack 已经点掉屏幕中心回地图了，别再让 wait_for_panel 补点
    m_ended_on_map = true;
    return RoundOutcome::Ok;
}

asst::RoguelikeCoppersRecastTaskPlugin::RoundOutcome
    asst::RoguelikeCoppersRecastTaskPlugin::run_step(const RecastType type, const RecastReward reward)
{
    // 慢链不保证把界面推回节点地图（-RoundEnd 只是 DoNothing），所以这里必须置 false，
    // 让 _run 成功之后再补点中心确认已经出节点。
    m_ended_on_map = false;

    Task.set_task_base(std::string(PickTask), std::string(type == RecastType::Li ? PickLiTask : PickHengTask));

    std::string_view reward_task = RewardCoinTask;
    switch (reward) {
    case RecastReward::Coin:
        reward_task = RewardCoinTask;
        break;
    case RecastReward::Candle:
        reward_task = RewardCandleTask;
        break;
    case RecastReward::Relic:
        reward_task = RewardRelicTask;
        break;
    }
    Task.set_task_base(std::string(RewardTask), std::string(reward_task));

    ProcessTask round(*this, { std::string(RoundTask) });
    round.set_retry_times(0);
    const bool ok = round.run();
    const std::string last = round.get_last_task_name();

    // 看这一轮收在哪个终点：炸火收在 -RoundFail（点掉对勾就收链）或 -LeaveDone（点完离开收链），
    // 成功才收在 -RoundEnd。以前两个都收在 -RoundEnd，插件分不出成败，也就没法补投烛火。
    if (last == RoundFailTask || last == LeaveDoneTask) {
        return RoundOutcome::Failed;
    }
    if (!ok) {
        return RoundOutcome::Broken;
    }
    return RoundOutcome::Ok;
}
