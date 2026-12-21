# 黑流树海目标开局：本地优化实现参考

基线为 MAA v6.23.2（`7980fa9`）。当前贡献分支将本地最终 MaaCore 差异移植到 `dev-v2`（`41c8724`）；本次只分享 MAA 侧源码、资源和已有测试，不包含 Mower 调度或本地部署工具。新增及修改代码均由 AI 生成，策略取舍来自个人使用经验。可按需提取，不要求整体合并。

## 使用范围与资源

- `overlay/resource/` 是在本地实测资源基础上生成的完整覆盖文件集合。默认是需要动物的速刷准备策略。其 C++、任务链、采购表互相依赖；不要只复制其中一个文件就期待复现效果。
- `mixed/resource/roguelike/BlackFlow/strategy.json` 为普通奖励或动物奖励的混合方案。需要混合方案时，在临时覆盖目录中用该文件替换 `overlay` 对应策略文件，并显式传入 `blackflow_start_optional_animals` 和合法的 `blackflow_start_alternatives`。非混合方案不使用该文件。
- 资源没有覆盖仓库现有默认 `resource/`，避免其他玩法受到速刷规则影响。使用支持资源覆盖的 MAA API 时，先加载原版资源，再加载对应覆盖目录（例如 `AsstLoadResource`，路径指向包含 `resource/` 的目录），然后再创建任务；正式 GUI 入口及按任务隔离方式由维护者按需设计。
- 本地策略有个人偏好，如机械师开局加工品假设、种子采购、事件优先级以及不打第三层战斗。请将其与通用性能优化区分。
- 纯普通奖励走已有 `start_run_rewards` / `start_run_rewards_with_investment` 原生 profile。备选方案支持、恢复参数和投资回调需要调用方传参/消费；此 PR 不增加 GUI。

## 逐项索引

下表链接指向本分支实际源码/资源位置。许多项共享函数或任务链，不是独立可直接 cherry-pick 的补丁；以 PR 的 Files changed 中完整差异为准。

### A. 开局与参数

| 编号 | 修改 | 实现与限制 | 代码位置 |
| --- | --- | --- | --- |
| A01 | 多组动物与奖励备选方案 | 新增 blackflow_start_alternatives 参数校验及匹配；支持按数量匹配动物组合。 | [RoguelikeConfig.cpp:62](../../src/MaaCore/Task/Roguelike/RoguelikeConfig.cpp#L62)、[BlackFlowLifecycleTaskPlugin.cpp:95](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowLifecycleTaskPlugin.cpp#L95) |
| A02 | 普通奖励和动物奖励混合筛选 | 允许显式声明普通奖励备选，不能用无动物方案接受羽蛇奖励位。 | [RoguelikeConfig.cpp:73](../../src/MaaCore/Task/Roguelike/RoguelikeConfig.cpp#L73)、[BlackFlowLifecycleTaskPlugin.cpp:157](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowLifecycleTaskPlugin.cpp#L157) |
| A03 | 只刷普通奖励 | 复用原有普通奖励 profile；混合资源允许到达第三层结束准备。此项不是新增独立原生模式。 | [BlackFlowLifecycleTaskPlugin.cpp:180](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowLifecycleTaskPlugin.cpp#L180)、[strategy.json:3017](mixed/resource/roguelike/BlackFlow/strategy.json#L3017) |
| A04 | 目标局断点续接 | 校验 target_pending / target_run、动物组合，目标局奖励页不确定时停止。 | [RoguelikeConfig.cpp:222](../../src/MaaCore/Task/Roguelike/RoguelikeConfig.cpp#L222)、[BlackFlowLifecycleTaskPlugin.cpp:138](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowLifecycleTaskPlugin.cpp#L138)、[BlackFlowLifecycleTaskPlugin.cpp:362](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowLifecycleTaskPlugin.cpp#L362) |
| A05 | 难度确认缓存 | 确认同一难度后直接开局；难度0端点经过入口识别才缓存。 | [RoguelikeDifficultySelectionTaskPlugin.cpp:88](../../src/MaaCore/Task/Roguelike/RoguelikeDifficultySelectionTaskPlugin.cpp#L88)、[RoguelikeDifficultySelectionTaskPlugin.cpp:163](../../src/MaaCore/Task/Roguelike/RoguelikeDifficultySelectionTaskPlugin.cpp#L163) |
| A06 | 分队及职业页识别 | 优先识别奖励页，增加边缘确认模板和职业页标题识别；保留既有任务链。 | [BlackFlow.json:1980](overlay/resource/tasks/Roguelike/BlackFlow.json#L1980)、[BlackFlow.json:2410](overlay/resource/tasks/Roguelike/BlackFlow.json#L2410) |

### B. 购买和培育

| 编号 | 修改 | 实现与限制 | 代码位置 |
| --- | --- | --- | --- |
| B01 | 种子与种荚采购表 | 指定目标采购及售卖表，不无条件买空普通商店。 | [shopping.json:1061](overlay/resource/roguelike/BlackFlow/shopping.json#L1061)、[shopping.json:1071](overlay/resource/roguelike/BlackFlow/shopping.json#L1071) |
| B02 | 普通商店限次刷新 | 按局、层、节点去重；钱包至少8锭，识别确认失败则停止。 | [RoguelikeShoppingTaskPlugin.cpp:99](../../src/MaaCore/Task/Roguelike/RoguelikeShoppingTaskPlugin.cpp#L99) |
| B03 | 前两层秘境交易 | 前两层用独立交易表并限制刷新，保留跨层物资；速刷覆盖资源的具体培育选择见策略。 | [BlackFlowCultivationTaskPlugin.cpp:174](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCultivationTaskPlugin.cpp#L174)、[strategy.json:2748](overlay/resource/roguelike/BlackFlow/strategy.json#L2748) |
| B04 | 收获 OCR 与数量去重 | 校验收获页面，多帧和滚动视口按品种保留可信最大计数。 | [BlackFlowCultivationTaskPlugin.cpp:255](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCultivationTaskPlugin.cpp#L255)、[BlackFlowCultivationTaskPlugin.cpp:267](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCultivationTaskPlugin.cpp#L267) |
| B05 | 按需扫描收获页 | 仅在画面裁切或识别不完整等条件下补扫。 | [BlackFlowCultivationTaskPlugin.cpp:323](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCultivationTaskPlugin.cpp#L323) |
| B06 | 收获回调 | 报告识别到的数量、所在层数及动物种类。 | [BlackFlowCultivationTaskPlugin.cpp:404](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCultivationTaskPlugin.cpp#L404) |
| B07 | 最大培育数量确认 | 最大数量已预选时跳过多余的最大按钮。 | [BlackFlow.json:318](overlay/resource/tasks/Roguelike/BlackFlow.json#L318) |
| B08 | 培育动画 SKIP | 优先结果页；否则识别 ASCII SKIP，失败走原等待。 | [BlackFlow.json:2492](overlay/resource/tasks/Roguelike/BlackFlow.json#L2492)、[BlackFlow.json:2503](overlay/resource/tasks/Roguelike/BlackFlow.json#L2503) |
| B09 | 培育终止后直接退出 | 依据终止规则选择直接完成或离店，不跳过原培育结果提交。 | [BlackFlowSession.cpp:1322](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1322)、[BlackFlowCultivationTaskPlugin.cpp:485](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCultivationTaskPlugin.cpp#L485)、[BlackFlow.json:2530](overlay/resource/tasks/Roguelike/BlackFlow.json#L2530) |
| B10 | 离店后地图识别 | 支持离店直接回地图、地图缩放状态或确认弹窗。 | [BlackFlow.json:2428](overlay/resource/tasks/Roguelike/BlackFlow.json#L2428)、[BlackFlow.json:2436](overlay/resource/tasks/Roguelike/BlackFlow.json#L2436) |
| B11 | 收获确认防穿透 | 确认后保留600ms稳定时间，避免点击到零件箱。 | [BlackFlow.json:220](overlay/resource/tasks/Roguelike/BlackFlow.json#L220) |
| B12 | 零件箱异常恢复 | 识别收起按钮，返回原培育或终止分支，有限重试。 | [BlackFlow.json:2537](overlay/resource/tasks/Roguelike/BlackFlow.json#L2537)、[BlackFlow.json:2547](overlay/resource/tasks/Roguelike/BlackFlow.json#L2547) |

### C. 路线和探索策略

| 编号 | 修改 | 实现与限制 | 代码位置 |
| --- | --- | --- | --- |
| C01 | 第一层商店后停止累计揭图 | 检查普通商店后关闭第一层累计揭图评分。 | [BlackFlowPlanner.cpp:2317](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2317)、[BlackFlowPolicy.cpp:658](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPolicy.cpp#L658) |
| C02 | 第二层探索与安全离层 | 在安全离层约束下寻找有效未知节点；优先已发现的秘境行商。 | [BlackFlowPlanner.cpp:2451](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2451)、[strategy.json:2592](overlay/resource/roguelike/BlackFlow/strategy.json#L2592) |
| C03 | 第三层培育终点 | 第三层不走已知战斗或离层出口，行动力耗尽可结束准备局。 | [BlackFlowStateSpace.cpp:524](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowStateSpace.cpp#L524)、[strategy.json:2575](overlay/resource/roguelike/BlackFlow/strategy.json#L2575) |
| C04 | 达成培育后停止揭图 | 不为已经结束的目标继续累计探索，前两层不重复进秘境。 | [BlackFlowPlanner.cpp:2317](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2317)、[strategy.json:2628](overlay/resource/roguelike/BlackFlow/strategy.json#L2628) |
| C05 | 发现秘境优先直达 | 第三层已发现秘境后，优先安全直达动作。 | [strategy.json:2484](overlay/resource/roguelike/BlackFlow/strategy.json#L2484)、[BlackFlowPolicy.cpp:657](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPolicy.cpp#L657) |
| C06 | 确认道路上的视野传播 | 按 Confirmed 道路和阻挡状态传播，已完成节点透明。 | [BlackFlowPlanner.cpp:475](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L475) |
| C07 | 累计揭图去重 | 路线标签保留已计分节点集合，同一路线重复揭示只计一次。 | [BlackFlowPlanner.cpp:292](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L292)、[BlackFlowPlanner.cpp:465](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L465) |
| C08 | 仅计有效未知节点 | 只计活跃、尚未揭示的 HideInvisible；并非保证该节点是商店。 | [BlackFlowPlanner.cpp:40](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L40) |
| C09 | 羽瞰点覆盖合并 | 普通视野与羽瞰点半径取并集；半径3来自本地假设，非全地图机制证明。 | [BlackFlowPlanner.cpp:38](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L38)、[BlackFlowPlanner.cpp:475](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L475) |
| C10 | 末行动力揭图限制 | 第三层行动力耗尽时，只计落点自身可能揭示的身份。 | [BlackFlowPlanner.cpp:522](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L522) |
| C11 | 加工品消耗代价 | 以剩余次数、移动类型和附加收益估算资源代价。 | [BlackFlowPlanner.cpp:890](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L890)、[BlackFlowPlanner.cpp:540](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L540) |
| C12 | 保留跨层珍贵移动能力 | 区分跨层残值与本层过期加工品，尽量保留任意飞。 | [BlackFlowPlanner.cpp:103](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L103)、[BlackFlowPlanner.cpp:940](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L940) |
| C13 | 排除不可用或禁止的移动分支 | 状态图过滤战斗、出口和禁用动作；等价加工品归并见 F01。不声称实现了所有徒步支配规则。 | [BlackFlowStateSpace.cpp:524](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowStateSpace.cpp#L524)、[BlackFlowCompactStateSpace.cpp:553](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCompactStateSpace.cpp#L553) |
| C14 | 险路小径同等条件优先 | 离层目标接受 evacuate；其他路线条件相同时优先该出口。 | [strategy.json:3001](overlay/resource/roguelike/BlackFlow/strategy.json#L3001)、[BlackFlowPlanner.cpp:618](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L618)、[BlackFlowPolicy.cpp:990](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPolicy.cpp#L990) |
| C15 | 搜索预算与支配剪枝 | 按剩余根候选分配预算，增加资源与揭图维度的支配比较。 | [BlackFlowPlanner.cpp:2641](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2641)、[BlackFlowPlanner.cpp:1799](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L1799) |

### D. 识别与交互

| 编号 | 修改 | 实现与限制 | 代码位置 |
| --- | --- | --- | --- |
| D01 | 行动力 OCR 防异常 | 行动力数字识别及连续观测保护。 | [BlackFlowTaskPort.cpp:565](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowTaskPort.cpp#L565) |
| D02 | 移动预览提前识别 | 有限轮询代替完整固定等待，失败仍走原路径。 | [BlackFlowTaskPort.cpp:331](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowTaskPort.cpp#L331) |
| D03 | 移动预览事务复用 | 地图修正后重规划，仍为同一移动且安全验证通过时保留当前预览。 | [BlackFlowSession.cpp:1744](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1744) |
| D04 | 事件标题提前识别 | 扩大标题 ROI，要求白名单、位置与置信度一致。 | [BlackFlowTaskPort.cpp:99](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowTaskPort.cpp#L99) |
| D05 | 事件文字提前推进 | 识别事件标题及页面后提前点击，保留普通完成任务链。 | [BlackFlowTaskPort.cpp:437](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowTaskPort.cpp#L437)、[BlackFlow.json:2481](overlay/resource/tasks/Roguelike/BlackFlow.json#L2481) |
| D06 | 已出现选项直接执行 | 速刷模式减少已识别选项的重复等待。 | [RoguelikeStageEncounterTaskPlugin.cpp:220](../../src/MaaCore/Task/Roguelike/RoguelikeStageEncounterTaskPlugin.cpp#L220)、[RoguelikeStageEncounterTaskPlugin.cpp:668](../../src/MaaCore/Task/Roguelike/RoguelikeStageEncounterTaskPlugin.cpp#L668) |
| D07 | 按事件配置选项 | 12条本地事件规则，包括金色凝滞避免空招募、沉重契约、三重身等。 | [strategy.json:2893](overlay/resource/roguelike/BlackFlow/strategy.json#L2893)、[strategy.json:2901](overlay/resource/roguelike/BlackFlow/strategy.json#L2901)、[RoguelikeStageEncounterTaskPlugin.cpp:220](../../src/MaaCore/Task/Roguelike/RoguelikeStageEncounterTaskPlugin.cpp#L220) |
| D08 | 缩短部分事件完成等待 | 仅覆盖资源标记激活时调整特定 ProcessTask 转移等待。 | [ProcessTask.cpp:231](../../src/MaaCore/Task/ProcessTask.cpp#L231)、[BlackFlow.json:152](overlay/resource/tasks/Roguelike/BlackFlow.json#L152) |
| D09 | 避免逐件装备探测 | 候选移动由规划器直接生成；保留实际选中动作的预览验证。 | [BlackFlowSession.cpp:1364](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1364)、[BlackFlowMovementTaskPlugin.cpp:296](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowMovementTaskPlugin.cpp#L296) |
| D10 | 按需刷新加工品库存 | 奖励弹窗后标记库存失效，规划失败可有限补扫。 | [BlackFlowNodeTaskPlugin.cpp:84](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowNodeTaskPlugin.cpp#L84)、[BlackFlowSession.cpp:1353](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1353) |
| D11 | 种子专用商店保留库存缓存 | 只买种子且没有出售时不强制刷新，已有失效标记不清除。 | [BlackFlowSession.cpp:2513](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L2513) |

### E. 退出与结算

| 编号 | 修改 | 实现与限制 | 代码位置 |
| --- | --- | --- | --- |
| E01 | 追猎提示识别 | 速刷资源识别追猎弹窗并进入原放弃任务链。 | [BlackFlow.json:2419](overlay/resource/tasks/Roguelike/BlackFlow.json#L2419) |
| E02 | Android Back 进入放弃流程 | 仅支持具备原生 Android 按键注入能力的控制器；后续仍识别原确认任务。 | [BlackFlowLifecycleTaskPlugin.cpp:23](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowLifecycleTaskPlugin.cpp#L23)、[BlackFlow.json:602](overlay/resource/tasks/Roguelike/BlackFlow.json#L602) |
| E03 | 回顾页点击推进 | 识别失败回顾页面后点击，不反复发送无效 Back。 | [RoguelikeSettlementTaskPlugin.cpp:139](../../src/MaaCore/Task/Roguelike/RoguelikeSettlementTaskPlugin.cpp#L139)、[BlackFlow.json:2570](overlay/resource/tasks/Roguelike/BlackFlow.json#L2570) |
| E04 | 数值统计页返回 | 识别统计页或确认按钮后 Back，保留确认点击兜底。 | [RoguelikeSettlementTaskPlugin.cpp:122](../../src/MaaCore/Task/Roguelike/RoguelikeSettlementTaskPlugin.cpp#L122)、[BlackFlow.json:2562](overlay/resource/tasks/Roguelike/BlackFlow.json#L2562) |
| E05 | 探索入口优先识别 | 确认回到入口才认定快速结算完成。 | [RoguelikeSettlementTaskPlugin.cpp:98](../../src/MaaCore/Task/Roguelike/RoguelikeSettlementTaskPlugin.cpp#L98)、[BlackFlow.json:1070](overlay/resource/tasks/Roguelike/BlackFlow.json#L1070) |
| E06 | 减少结算 OCR | 速刷准备失败仅处理离开结算，不再强制读取完整分数。 | [RoguelikeSettlementTaskPlugin.cpp:153](../../src/MaaCore/Task/Roguelike/RoguelikeSettlementTaskPlugin.cpp#L153) |
| E07 | 投资满额通知和停止 | 发送 deposit=999 回调；目标开局模式停止任务、保留现场，其他模式走原停止。 | [RoguelikeInvestTaskPlugin.cpp:160](../../src/MaaCore/Task/Roguelike/RoguelikeInvestTaskPlugin.cpp#L160) |

### F. 算法实验

| 编号 | 修改 | 实现与限制 | 代码位置 |
| --- | --- | --- | --- |
| F01 | 等价移动候选剪枝 | M02/M03 的能力、效果、成本等价且无禁用动作时仅枚举更充裕的一件；仍保留物品真实库存。 | [BlackFlowCompactStateSpace.cpp:553](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowCompactStateSpace.cpp#L553) |
| F02 | 地图几何缓存 | 缓存节点位置、阻挡、确认道路，结构变化则重建。 | [BlackFlowPlanner.cpp:314](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L314) |
| F03 | 64位视野集合 | 按落点与已完成阻挡掩码计算可见闭包，并过滤实时有效未知节点。 | [BlackFlowPlanner.cpp:419](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L419) |
| F04 | 跨观测复用几何缓存 | 逐线程、容量受限、精确结构比较。只复用几何而不是最终路线或安全结论。 | [BlackFlowPlanner.cpp:430](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L430) |
| F05 | 省略无效上界计算 | 没有锁定里程碑时跳过必然不能剪枝的上界；无里程碑时省去相应羽瞰计算。 | [BlackFlowPlanner.cpp:998](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L998) |
| F06 | 候选路线并行 | 第三层探索候选按根分配给最多8个独立任务，汇总后走原策略选择。 | [BlackFlowPlanner.cpp:2567](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2567) |
| F07 | 线程独立状态图 | 各工作线程建立自己的 relaxed graph / oracle，不共享可变缓存。 | [BlackFlowPlanner.cpp:2001](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2001)、[BlackFlowPlanner.cpp:2567](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2567) |
| F08 | 保守启用范围 | 仅第三层速刷探索、无硬性目标、无特殊成本和纠错状态；并行另要求已测试库存类别及 M02/M03。 | [BlackFlowSession.cpp:1512](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1512)、[BlackFlowSession.cpp:1527](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1527) |
| F09 | 计算失败回退 | 实际计算错误时回到原串行；时间预算导致的选路差异仍需审阅。 | [BlackFlowPlanner.cpp:2637](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowPlanner.cpp#L2637)、[BlackFlowSession.cpp:1555](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1555) |
| F10 | 规划耗时遥测 | 记录 floor、workers、fallback、expansions、elapsed_ms。 | [BlackFlowSession.cpp:1565](../../src/MaaCore/Task/Roguelike/BlackFlow/BlackFlowSession.cpp#L1565) |

## 本地测试与效果

Windows、MuMu 环境。以下是此前本地版本的历史日志和离线实验，不是本次 dev-v2 移植版的运行成绩，也不是所有平台的承诺。

| 环节 | 优化前 | 优化后 | 说明 |
| --- | --- | --- | --- |
| 事件选项识别与交互 | 5.484 s | 2.185 s | 历史日志中位数，113/35 样本 |
| 开始培育至收获确认出现 | 7.643 s | 3.248 s | 中位数，20/3 样本 |
| 放弃确认至探索入口 | 18.637 s | 3.255 s | 中位数，29/3 样本 |
| 同层连续节点处理 | 29.46 s | 21.76 s | 历史平均值，150/37 样本；路径组成不同，含普通商店 |
| 按共同节点类型标准化 | 29.84 s | 23.16 s | 共享六类节点加权；不是严格同图对照 |
| 复杂路线规划（离线） | 2538 ms | 1333 ms | 30组模板/合成库存，串行未缓存与8线程缓存中位数 |

个人实际体验：原来一些准备局约6分钟，优化后约1—2分钟。节点数量、投资、商店、随机事件不同，不能当作严格的整局倍数测试。历史性能窗口为 2026-12-08 15:06—20:13 对比 2026-12-09 01:17—02:58（当地时间）；最后三次结算路径验证耗时分别约1.37、1.60、1.37秒（仅结算插件段）。

原生参数测试 8/8（必需动物、普通奖励、混合、空/非空恢复及3个非法方案拒绝），离线路线回归19项在两种线程请求下通过。复现用 `planner-regression.cpp`、`planner-bench.cpp` 与 `benchmark-summary.json`、`benchmark-results.txt` 随附；测试程序是独立参考，不是 MAA 既有 CI 测试目标。数据使用10张第三层地图拓扑模板及合成节点、库存，不是完整实机地图回放。

### 并行实验的局限

- 30组总样本：未缓存串行均值2524ms、P95 2574ms；缓存串行均值2518ms、P95 2576ms，首步及揭图评分29/30一致；缓存并行均值2504ms、P95 5295ms，23/30一致，9次回退。整体平均值改善不明显，不能声称稳定两倍加速。
- 同时拥有 M02/M03 的10组限定样本，中位数2537ms降至1141ms，7/10首步与揭图评分一致；另3组首步不同，其中2组揭图评分更高、1组持平。最终本地版本限制并行启用条件，实际使用主观感觉更快，但没有全平台验证。
- 缓存只复用地图几何及视野闭包，未实现完整跨节点搜索状态复用或异步后台预计算；搜索预算及时间分配可能改变选择。
- 需要进一步审阅多线程安全、预算耗尽、不同控制器、各策略组合、任务链跳转与错误恢复。尤其是普通商店付费刷新和部分事件规则，不保证所有界面均验证。

## 移植说明

当前 dev-v2 上 C++ 差异通过 Git 三方应用，无文本冲突；资源覆盖来自已经测试的本地配置。未声称 dev-v2 已完成 Debug 全量编译、跨平台 CI 或实机验证。维护者可按上表自行提取、修改或不采用。没有持续维护该分支的承诺。
