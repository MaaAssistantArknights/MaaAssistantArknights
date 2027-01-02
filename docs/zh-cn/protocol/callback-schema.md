---
order: 2
icon: material-symbols:u-turn-left
---

# 回调消息协议

::: info 注意  
回调消息随版本更新飞速迭代中，本文档可能过时。如需获取最新内容可参考 [C# 集成源码](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/src/MaaWpfGui/Main/AsstProxy.cs)  
:::

## 回调函数原型

```cpp
typedef void(ASST_CALL* AsstApiCallback)(AsstMsgId msg, const char* details_json, void* custom_arg);
```

其中 `AsstMsgId` 为 `int32_t` 的别名。

## 参数总览

- `AsstMsgId msg`  
  消息类型

  ```cpp
  enum class AsstMsg
  {
      /* Global Info */
      InternalError     = 0,           // 内部错误
      InitFailed        = 1,           // 初始化失败
      ConnectionInfo    = 2,           // 连接相关信息
      AllTasksCompleted = 3,           // 全部任务完成
      AsyncCallInfo     = 4,           // 外部异步调用信息
      Destroyed         = 5,           // 实例已销毁

      /* TaskChain Info */
      TaskChainError     = 10000,      // 任务链执行/识别错误
      TaskChainStart     = 10001,      // 任务链开始
      TaskChainCompleted = 10002,      // 任务链完成
      TaskChainExtraInfo = 10003,      // 任务链额外信息
      TaskChainStopped   = 10004,      // 任务链手动停止

      /* SubTask Info */
      SubTaskError      = 20000,       // 原子任务执行/识别错误
      SubTaskStart      = 20001,       // 原子任务开始
      SubTaskCompleted  = 20002,       // 原子任务完成
      SubTaskExtraInfo  = 20003,       // 原子任务额外信息
      SubTaskStopped    = 20004,       // 原子任务手动停止

      /* Web Request */
      ReportRequest     = 30000,       // 上报请求
  };
  ```

- `const char* details`  
  消息详情，json 字符串，详见 [字段解释](#字段解释)
- `void* custom_arg`  
  调用方自定义参数，会原样传出 `AsstCreateEx` 接口中的 `custom_arg` 参数，C 系语言可利用该参数传出 `this` 指针

## 字段解释

### InternalError

`details` 字段为空。

### InitFailed

:::: field-group  
::: field what  
@type string  
@required  
错误类型。  
:::  
::: field why  
@type string  
@required  
错误原因。  
:::  
::: field details  
@type object  
@required  
错误详情。  
:::  
::::

### ConnectionInfo

:::: field-group  
::: field what  
@type string  
@required  
信息类型。  
:::  
::: field why  
@type string  
@required  
信息原因。  
:::  
::: field uuid  
@type string  
设备唯一码（连接失败时为空）。  
:::  
::: field details  
@type object  
@required  
连接详情。其结构如下：

- `adb` (string, required): `AsstConnect` 接口 `adb_path` 参数。
- `address` (string, required): `AsstConnect` 接口 `address` 参数。
- `config` (string, required): `AsstConnect` 接口 `config` 参数。

:::  
::::

### 常见 `What` 字段

- `ConnectFailed`  
  连接失败
- `Connected`  
  已连接，注意此时的 `uuid` 字段值为空（下一步才是获取）
- `UuidGot`  
  已获取到设备唯一码
- `UnsupportedResolution`  
  分辨率不被支持
- `ResolutionError`  
  分辨率获取错误
- `Reconnecting`  
  连接断开（adb / 模拟器 炸了），正在重连
- `Reconnected`  
  连接断开（adb / 模拟器 炸了），重连成功
- `Disconnect`  
  连接断开（adb / 模拟器 炸了），并重试失败
- `ScreencapFailed`  
  截图失败（adb / 模拟器 炸了），并重试失败
- `TouchModeNotAvailable`  
  不支持的触控模式
- `MuMuExtrasInputStatus`  
  MuMu 触控增强的实际生效状态，`details` 结构如下：
  - `available` (boolean, required): 是否已生效。
  - `deferred` (boolean, required): 是否暂未判定（连接时游戏尚未开始渲染，会在开始渲染后自动重试）。
- `ResolutionGot`  
  已获取到分辨率
- `ResolutionChanged`  
  运行中分辨率被修改，连接已断开并中断当前任务，`details` 结构如下：
  - `width` (number, required): 当前宽度。
  - `height` (number, required): 当前高度。
- `FastestWayToScreencap`  
  已找到最快的截图方式，`details` 结构如下：
  - `method` (string, required): 最快的截图方式。
  - `cost` (number, required): 耗时，单位毫秒。
  - `alternatives` (array`<object>`, required): 各候选方式及其耗时。

- `ScreencapCost`  
  截图耗时统计（每 10 次截图回传一次），`details` 结构如下：
  - `min` (number, required): 最小耗时，单位毫秒。
  - `max` (number, required): 最大耗时，单位毫秒。
  - `avg` (number, required): 平均耗时，单位毫秒。
  - `fault_times` (number): 失败次数（仅有失败时存在）。

- `EmulatorFPS`  
  模拟器刷新率（每 1 分钟检测一次），`details` 结构如下：
  - `fps` (number, required): 模拟器/系统刷新率（FPS）。
  - `refresh_period_ns` (number, required): 每帧刷新周期，单位纳秒。

### AsyncCallInfo

:::: field-group  
::: field uuid  
@type string  
@required  
设备唯一码。  
:::  
::: field what  
@type string  
@required  
回调类型，例如 `Connect` | `AttachWindow` | `Click` | `Screencap` 等。  
:::  
::: field async_call_id  
@type number  
@required  
异步请求 id，即调用 `AsstAsyncXXX` 时的返回值。  
:::  
::: field details  
@type object  
@required  
异步调用详情。其结构如下：

- `ret` (boolean, required): 实际调用的返回值。
- `cost` (number, required): 耗时，单位毫秒。
- `error` (string): 未处理异常的类型（仅调用因未处理异常失败时存在）。

:::  
::::

### AllTasksCompleted

:::: field-group  
::: field taskchain  
@type string  
@required  
最后的任务链。  
:::  
::: field taskid  
@type number  
@required  
最后一条任务链对应的任务 TaskId。  
:::  
::: field uuid  
@type string  
@required  
设备唯一码。  
:::  
::: field finished_tasks  
@type array<number>  
@required  
已经运行过的任务 id 列表。  
:::  
::::

#### 常见 `taskchain` 字段

- `StartUp`  
  开始唤醒
- `CloseDown`  
  关闭游戏
- `Fight`  
  理智作战
- `Mall`  
  信用点及购物
- `Recruit`  
  自动公招
- `Infrast`  
  基建换班
- `Award`  
  领取日常奖励
- `Roguelike`  
  无限刷肉鸽
- `Copilot`  
  自动抄作业
- `SSSCopilot`  
  自动抄保全作业
- `ParadoxCopilot`  
  自动抄悖论模拟作业
- `Depot`  
  仓库识别
- `OperBox`  
  干员 box 识别
- `Reclamation`  
  生息演算
- `Custom`  
  自定义任务
- `SingleStep`  
  单步任务
- `VideoRecognition`  
  视频识别任务
- `Debug`  
  调试

### TaskChain 相关消息

`TaskChainError` / `TaskChainStart` / `TaskChainCompleted` / `TaskChainExtraInfo` / `TaskChainStopped` 共用以下字段：

:::: field-group  
::: field taskchain  
@type string  
@required  
当前的任务链。  
:::  
::: field taskid  
@type number  
@required  
当前任务 TaskId。  
:::  
::: field uuid  
@type string  
@required  
设备唯一码。  
:::  
::::

其中 `TaskChainError` 在任务链因未处理异常中断时会额外携带 `details` 字段：

- `error` (string, required): 异常类型，取值为 `OpenCVException` | `OutOfMemory` | `GpuDeviceRemoved` | `UnhandledException` | `UnknownException`。其中 `OutOfMemory` 与 `GpuDeviceRemoved`（GPU 推理设备失效，如显卡驱动更新或 GPU 重置）出现时剩余任务会被清空，需重启程序后才能继续执行。

### TaskChainExtraInfo

默认仅携带上述公共字段。肉鸽（界园主题）路径规划判定无法避开过多战斗而主动重开时，消息会额外携带：

- `what` (string, required): 固定为 `RoutingRestart`。
- `why` (string, required): 固定为 `TooManyBattlesAhead`。
- `node_cost` (number, required): 规划得到的下一节点代价。

### SubTask 相关消息

:::: field-group  
::: field subtask  
@type string  
@required  
子任务名。  
:::  
::: field class  
@type string  
@required  
子任务符号名。  
:::  
::: field taskchain  
@type string  
@required  
当前任务链。  
:::  
::: field taskid  
@type number  
@required  
当前任务 TaskId。  
:::  
::: field details  
@type object  
@required  
详情。  
:::  
::: field uuid  
@type string  
@required  
设备唯一码。  
:::  
::::

#### 常见 `subtask` 字段

- `ProcessTask`  
  `details` 字段内容如下：

  :::: field-group  
  ::: field task  
  @type string  
  @required  
  任务名。  
  :::  
  ::: field action  
  @type string  
  @required  
  动作名，例如 `ClickSelf` | `DoNothing` | `Swipe`。  
  :::  
  ::: field exec_times  
  @type number  
  @required  
  已执行次数。  
  :::  
  ::: field max_times  
  @type number  
  @required  
  最大执行次数。  
  :::  
  ::: field algorithm  
  @type string  
  @required  
  识别算法名，例如 `MatchTemplate` | `OcrDetect` | `FeatureMatch` | `JustReturn`。  
  :::  
  ::: field result  
  @type object  
  @required  
  本次识别结果，各算法结构不同；无识别结果时为空对象。  
  :::  
  ::::

  此外，当任务执行次数达到上限时，会先回传一条 `SubTaskExtraInfo` 消息，`what` 为 `ExceededLimit`，`details` 包含 `task`（任务名）、`exec_times`（已执行次数）、`max_times`（最大执行次数）。

  若待识别任务列表中存在未定义的任务名（任务资源与程序版本不匹配等），会在识别开始前以 `SubTaskError` 回传并停止整条任务链，`what` 为 `UnknownTask`，`details` 包含 `tasks`（string 数组，未定义的任务名列表）。

- `ReportToPenguinStats` / `ReportToYituliu`  
  汇报战斗掉落到企鹅数据统计 / 一图流大数据（上报失败时以 `SubTaskError` 回传）。
- `StartGameTask`  
  打开客户端失败（配置文件与传入 `client_type` 不匹配）。
- Todo 其他

##### 常见 `task` 字段

- `StartButton2`  
  开始战斗
- `MedicineConfirm`  
  使用理智药
- `StoneConfirm`  
  碎石
- `RecruitRefreshConfirm`  
  公招刷新标签
- `RecruitConfirm`  
  公招确认招募
- `RecruitNowConfirm`  
  公招使用加急许可
- `InfrastDormDoubleConfirmButton`  
  基建的二次确认按钮，仅当待进驻干员已进驻其他设施时才会有（MAA 将自动点击确认），请提示用户
- `StartExplore`  
  肉鸽开始探索
- `StageTraderInvestConfirm`  
  肉鸽投资了源石锭
- `StageTraderInvestSystemFull`  
  肉鸽投资达到了游戏上限
- `ExitThenAbandon`  
  肉鸽放弃了本次探索
- `MissionCompletedFlag`  
  肉鸽战斗完成
- `MissionFailedFlag`  
  肉鸽战斗失败
- `StageTraderEnter`  
  肉鸽关卡：诡异行商
- `StageSafeHouseEnter`  
  肉鸽关卡：安全的角落
- `StageEncounterEnter`  
  肉鸽关卡：不期而遇/古堡馈赠
- `StageCombatOpsEnter`  
  肉鸽关卡：普通作战
- `StageEmergencyOps`  
  肉鸽关卡：紧急作战
- `StageDreadfulFoe`  
  肉鸽关卡：险路恶敌
- Todo 其他

### SubTaskExtraInfo

:::: field-group  
::: field taskchain  
@type string  
@required  
当前任务链。  
:::  
::: field class  
@type string  
@required  
子任务类型。  
:::  
::: field what  
@type string  
@required  
信息类型。  
:::  
::: field details  
@type object  
@required  
信息详情。  
:::  
::: field uuid  
@type string  
@required  
设备唯一码。  
:::  
::::

#### 常见 `what` 及 `details` 字段

- `StageDrops`  
  关卡材料掉落信息。`details` 字段结构如下：
  - `drops` (array, required): 本次识别到的掉落材料，数组每一项包含：
    - `itemId` (string, required): 材料 ID。
    - `quantity` (number, required): 掉落数量。
    - `itemName` (string, required): 材料名称。
  - `stage` (object, required): 关卡信息，包含：
    - `stageCode` (string, required): 关卡编号。
    - `stageId` (string, required): 关卡 ID。
  - `stars` (number, required): 行动结束星级。
  - `stats` (array, required): 本次执行期间总的材料掉落，数组每一项包含：
    - `itemId` (string, required): 材料 ID。
    - `itemName` (string, required): 材料名称。
    - `quantity` (number, required): 总计数量。
    - `addQuantity` (number, required): 本次新增的掉落数量。
  - `cur_times` (number, optional): 结算界面识别到的连战次数（识别到时存在）。
  - `annihilation_weekly_process` (array, optional): 剿灭模式的本周获取进度，格式为 `[已完成数, 上限]`（仅剿灭关卡存在）。

- `CopilotAutoRestart`
  多作业自动战斗的自动重开状态发生变化。`details` 字段结构如下：
  - `state` (string, required): 当前状态，可选值为：
    - `Enabled`: 已启用自动重开。
    - `Restarting`: 正在重开当前作业。
    - `Recovered`: 当前作业已在重开后成功完成。
    - `LimitReached`: 已达到当前作业的重开次数上限。
  - `times` (number, required): 当前作业已使用的重开次数；`Enabled` 状态下为 `0`。
  - `max_times` (number, required): 当前作业允许的最大重开次数。
  - `reason` (string, required): 触发状态的原因，可选值为 `EnemyLeak`（漏怪）、`BattleFailed`（战斗失败）或 `None`（无特定失败原因）。
  - `run_index` (number, required): 当前作业执行序号，从 `1` 开始。
  - `run_count` (number, required): 本次任务包含的作业执行总数。

- `RecruitTagsDetected`  
  公招识别到了 Tags。`details` 字段内容如下：

  :::: field-group  
  ::: field tags  
  @type array<string>  
  @required  
  识别到的 Tag 列表。  
  :::  
  ::::

- `RecruitSpecialTag`  
  公招识别到了特殊 Tag。`details` 字段内容如下：

  :::: field-group  
  ::: field tag  
  @type string  
  @required  
  特殊 Tag 名称，例如 `高级资深干员`。  
  :::  
  ::::

- `RecruitPreservedTag`  
  公招识别到了已配置为保留的 Tag。`details` 字段内容如下：

  :::: field-group  
  ::: field tag  
  @type string  
  @required  
  触发保留的 Tag 名称，例如 `支援机械`。  
  :::  
  ::::

- `RecruitResult`  
  公招识别结果。`details` 字段结构如下：
  - `tags` (array, required): 所有识别到的 tags，目前固定为 5 个。
  - `level` (number, required): 组合的最高星级。
  - `result` (array, required): 具体的组合结果，数组每一项包含：
    - `tags` (array, required): 参与组合的 tags。
    - `level` (number, required): 这组 tags 的星级。
    - `opers` (array, required): 可能招募到的干员，数组每一项包含：
      - `id` (string, required): 干员 ID。
      - `name` (string, required): 干员名称。
      - `level` (number, required): 干员星级。

- `RecruitTagsRefreshed`  
  公招刷新了 Tags。`details` 字段内容如下：

  :::: field-group  
  ::: field count  
  @type number  
  @required  
  当前槽位已刷新次数。  
  :::  
  ::: field refresh_limit  
  @type number  
  @required  
  当前槽位刷新次数上限。  
  :::  
  ::::

- `RecruitNoPermit`  
  公招无招聘许可。`details` 字段内容如下：

  :::: field-group  
  ::: field continue  
  @type boolean  
  @required  
  是否继续刷新。  
  :::  
  ::::

- `RecruitPermitReserved`
  当前招聘许可数量小于等于为 3 星招募设置的保留值，因此跳过当前槽位。`details` 字段内容如下：

  :::: field-group  
  ::: field current  
  @type number  
  @required  
  当前招聘许可数量。  
  :::  
  ::::

- `RecruitPermitCountRecognitionFailed`
  启用 3 星招聘许可保留后，招聘许可数量识别失败，因此跳过当前槽位。`details` 字段为空。

- `RecruitTagsSelected`  
  公招选择了 Tags。`details` 字段内容如下：

  :::: field-group  
  ::: field tags  
  @type array<string>  
  @required  
  选择的 Tag 列表。  
  :::  
  ::::

- `RecruitError`  
  公招识别错误。`details` 字段为空；若因当前槽位刷新次数达到上限触发，则包含 `refresh_limit`（槽位刷新次数上限）。

- `EnterFacility`  
  基建进入了设施。`details` 字段内容如下：

  :::: field-group  
  ::: field facility  
  @type string  
  @required  
  设施名。  
  :::  
  ::: field index  
  @type number  
  @required  
  设施序号。  
  :::  
  ::::

- `NotEnoughStaff`  
  基建可用干员不足。`details` 字段内容如下：

  :::: field-group  
  ::: field facility  
  @type string  
  @required  
  设施名。  
  :::  
  ::: field index  
  @type number  
  @required  
  设施序号。  
  :::  
  ::::

- `ProductOfFacility`  
  基建产物。`details` 字段内容如下：

  :::: field-group  
  ::: field product  
  @type string  
  @required  
  产物名。  
  :::  
  ::: field facility  
  @type string  
  @required  
  设施名。  
  :::  
  ::: field index  
  @type number  
  @required  
  设施序号。  
  :::  
  ::::

- `CustomInfrastRoomKeptUnchanged`  
  自定义基建排班中，该房间保持原样。`details` 字段默认附带 `facility`（设施名）与 `index`（设施序号），其余内容如下：

  :::: field-group  
  ::: field reason  
  @type string  
  @required  
  保持原样的原因，取值如下：
  - `facility_empty`: 自定义排班的 rooms 数组为空。
  - `room_no_intent`: 房间配置存在但没有选人意图。
  - `candidates_unavailable`: 候补干员均不可用，通常是名单有误（拼写错误或干员未拥有）。
  - `candidates_working`: 候补干员均在其他设施工作。
  - `candidates_low_mood`: 候补干员心情均低于阈值。

  :::  
  ::::

- `CustomInfrastRoomsNotConfigured`  
  自定义基建排班的 rooms 数组未覆盖到该设施，该设施保持原样。`details` 字段仅包含默认的 `facility`（设施名）与 `index`（设施序号）。

- `CustomInfrastPresetQueue`  
  自定义基建排班按 `preset_queue` 切换单个房间预设队列后的结果。`details` 字段默认附带 `facility`（设施名）与 `index`（设施序号），其余内容如下：

  :::: field-group  
  ::: field preset_queue  
  @type number  
  @required  
  目标预设队列号（1-3）。  
  :::  
  ::: field status  
  @type string  
  @required  
  切换结果状态，取值如下：

  - `switched`: 已成功切换至目标预设队列。
  - `already_active`: 当前进驻已是目标预设队列，无需切换。
  - `queue_not_found`: 该房间未创建对应编号的预设队列，保持原样。
  - `queue_empty`: 目标预设队列未配置干员，保持原样。
  - `queue_unavailable`: 目标预设队列当前不可切换（按钮置灰且与当前进驻不一致），保持原样。
  - `room_not_found`: 进驻总览中未找到对应房间，保持原样。
  - `switch_failed`: 点击切换未生效或弹窗识别失败，保持原样。

  :::  
  ::::

- `CustomInfrastPresetQueueSync`  
  自定义基建排班在 `sync_preset_queues = true` 模式下写入单个房间预设队列后的结果。`details` 字段默认附带 `facility`（设施名）与 `index`（设施序号），其余内容如下：

  :::: field-group  
  ::: field preset_queue  
  @type number  
  @required  
  目标预设队列号（1-3）。  
  :::  
  ::: field status  
  @type string  
  @required  
  写入结果状态，取值如下：

  - `written`: 已写入目标预设队列并核对干员与顺序无误。
  - `already_matched`: 游戏内该预设队列的干员与顺序已和排班一致，跳过写入。
  - `room_not_found`: 进驻总览中未找到对应房间。
  - `write_failed`: 创建、打开、选人核对或保存失败，已放弃保存修改。

  :::  
  ::::

- `CustomInfrastTraineeNotFound`  
  自定义基建排班中，训练位的候选干员均未命中。`details` 字段默认附带 `facility`（设施名）与 `index`（设施序号），其余内容如下：

  :::: field-group  
  ::: field candidates  
  @type array<string>  
  @required  
  训练位的候选干员名单。  
  :::  
  ::::

- `CustomInfrastAssistantNotFound`  
  自定义基建排班中，协助者的候选干员均未命中。`details` 字段默认附带 `facility`（设施名）与 `index`（设施序号），其余内容如下：

  :::: field-group  
  ::: field candidates  
  @type array<string>  
  @required  
  协助者的候选干员名单。  
  :::  
  ::: field working_excluded  
  @type array<string>  
  @optional  
  候选中因正在其他设施工作而被排除的干员名单，仅非空时携带。  
  :::  
  ::: field low_mood_excluded  
  @type array<string>  
  @optional  
  候选中因心情低于阈值而被排除的干员名单，仅非空时携带。  
  :::  
  ::::

- `CustomInfrastRoomGroupsMatchFailed`  
  自定义基建排班中，编组匹配失败。`details` 字段默认附带 `facility`（设施名）与 `index`（设施序号），其余内容如下：

  :::: field-group  
  ::: field reason  
  @type string  
  @required  
  匹配失败原因，取值如下：
  - `group_not_defined`: 引用的编组名均未在 groups 中定义。
  - `all_unavailable`: 所有编组的干员均不可用。
  - `recognition_failed`: 干员列表识别失败。

  :::  
  ::: field groups  
  @type array<string>  
  @optional  
  未定义或不可用的编组名列表，仅在 `group_not_defined`、`all_unavailable` 时携带。  
  :::  
  ::::

- `CopilotPrecheckFile`  
  自动抄作业多作业模式启用 ｢使用一图流数据辅助编队｣ 时，预匹配各作业前上报。`details` 字段内容如下：

  :::: field-group  
  ::: field nav_name  
  @type string  
  @required  
  关卡名。  
  :::  
  ::: field filename  
  @type string  
  @required  
  作业文件名。  
  :::  
  ::::

- `StageInfo`  
  自动作战关卡信息。`details` 字段内容如下：

  :::: field-group  
  ::: field name  
  @type string  
  @required  
  关卡名。  
  :::  
  ::: field size  
  @type number  
  @required  
  地图格点数量。  
  :::  
  ::::

- `StageInfoError`  
  自动作战关卡识别错误。`details` 字段为空。

- `DepotInfo`  
  仓库识别结果。`details` 字段结构如下：
  - `done` (boolean, required): 是否已经识别完了，为 `false` 表示仍在识别中（过程中的数据）。
  - `data` (string, required): JSON 字符串，格式为 `{"物品ID": 数量, ...}`，例如 `{"2001":18000,"31043":317}`。

- `OperBoxInfo`  
  干员识别结果。`details` 字段结构如下：
  - `done` (boolean, required): 是否已经识别完了，为 `false` 表示仍在识别中（过程中的数据）。
  - `all_opers` (array, required): 全干员列表，数组每一项包含：
    - `id` (string, required): 干员 ID。
    - `name` (string, required): 干员名称。
    - `name_en` (string, required): 干员英文名称。
    - `name_jp` (string, required): 干员日文名称。
    - `name_kr` (string, required): 干员韩文名称。
    - `name_tw` (string, required): 干员繁中名称。
    - `own` (boolean, required): 是否拥有。
    - `rarity` (number, required): 干员稀有度 [1, 6]。
  - `own_opers` (array, required): 已拥有干员的详细信息列表，数组每一项包含：
    - `id` (string, required): 干员 ID。
    - `name` (string, required): 干员名称。
    - `own` (boolean, required): 是否拥有。
    - `elite` (number, required): 精英等级 [0, 2]。
    - `level` (number, required): 干员等级。
    - `potential` (number, required): 干员潜能 [1, 6]。
    - `rarity` (number, required): 干员稀有度 [1, 6]。

- `UnsupportedLevel`  
  自动抄作业，不支持的关卡名。`details` 字段内容如下：

  :::: field-group  
  ::: field level  
  @type string  
  @required  
  不支持的关卡名。  
  :::  
  ::::

- `BlackFlowStartRun`  
  黑流树海刷开局（肉鸽模式 30003）的进度。`details` 字段结构如下：
  - `status` (string, required): 当前进度，取值如下：
    - `preparing`: 准备局开始。
    - `target_run`: 目标局开始。
    - `reward_missed`: 选择支援页认出了奖励但没有期望的，放弃该局，重新进行准备局。
    - `reward_picked`: 开启 `blackflow_start_utopia` 时，选择支援页命中期望奖励，已按 `blackflow_start_reward_priority` 选取奖励，进入第一层检查实托邦。
    - `completed`: 命中期望奖励，已退出到主题页并保留该局，任务结束；开启 `blackflow_start_utopia` 时为第一层是实托邦。
    - `reward_unrecognized`: 选择支援页的奖励认不出，停在该页并停止任务。
    - `reward_page_missing`: 目标局没有出现选择支援页，停止任务。
    - `reward_recognition_failed`: 准备局或目标局在选择支援页选择奖励失败，停止任务。
  - `rewards` (`array<string>`, optional): 目标局在选择支援页认出的奖励名，如 `空间租赁`、`金乌`；只随 `reward_missed`、`reward_picked`、`completed`、`reward_unrecognized`、`reward_recognition_failed` 上报；`blackflow_start_rewards` 为 0 且未开启 `blackflow_start_utopia`（不识别奖励），或一项都没认出时省略。

### ReportRequest

该字段主要用于核心模块向 UI 层传递网络请求信息，UI 负责执行具体的 HTTP 上报操作。

:::: field-group  
::: field url  
@type string  
@required  
请求的完整 URL，例如 `https://penguin-stats.io/PenguinStats/api/v2/report`。  
:::  
::: field headers  
@type object  
@required  
请求头键值对（不包含 `Content-Type`，UI 层自行添加）。  
:::  
::: field body  
@type string  
@required  
请求体内容（通常是 JSON 格式的字符串）。  
:::  
::: field subtask  
@type string  
@required  
子任务名称，标识具体上报任务，如 `ReportToPenguinStats`、`ReportToYituliu`。  
:::  
::::
