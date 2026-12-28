## v6.24.0-beta.1

### Highlights

#### ｢小工具｣ 新增 ｢牛币｣ 教程关卡

｢小工具｣ 新增 ｢牛币｣ 页签，内置 12 个覆盖日常常用功能的交互式练习关卡，包括理智作战、备选关卡优先级、指定掉落、目标库存、芯片全套、定时启动、跨日重连、仅一次定时、公招保留 ｢支援机械｣、导出日志、设置搜索与拖拽更新。所有关卡均在独立沙盒中运行，不影响现有任务队列与设置，支持按难度和通关状态筛选。通关可获得 ｢牛牛币｣ 并解锁 ｢模拟空间奖章｣ 成就，获得的 ｢牛牛币｣ 可在 ｢牛牛币商城｣ 兑换 ｢凝视｣ ｢帕拉斯的凝视｣ ｢群友｣ 交互式动态背景，并在商城或 ｢设置 - 背景设置｣ 中随时切换。

#### 支持自动刷取最高可代理资源关与当期 SideStory 全部普通关

重构了常规资源收集关卡与 SideStory 的关卡导航。｢理智作战｣ 中的资源关下拉选项现改为 ｢龙门币｣ ｢经验｣ ｢技能｣ ｢红票｣ ｢碳｣，在 ｢手动输入关卡名｣ 中仅输入前缀（`CE`、`LS`、`CA`、`AP`、`SK`）时效果相同，MAA 会自动前往当天开放且可代理的最高关卡，既有配置会自动迁移；输入具体编号（如 `CE-5`、`AP-4`）则会精确刷取对应关卡，覆盖 `CE-1`–`CE-6`、`LS-1`–`LS-6`、`CA-1`–`CA-5`、`AP-1`–`AP-5` 与 `SK-1`–`SK-5`。此外，当期 SideStory 活动现支持导航全部第一期普通关，除界面列出的常用关卡外，其余同前缀普通关均可手动输入。

#### ｢性能设置｣ 新增 OCR 兼容性离线测试

｢设置｣ > ｢性能设置｣ 新增 ｢测试 OCR 兼容性｣ 按钮，可在独立进程中使用内置测试图片离线检验当前所选 GPU 与推理后端（DirectML、WebGPU、CPU）的 OCR 识别结果。仅测试无需重启 MAA，测试完成后可查看各用例明细并复制诊断信息；实际推理切换 GPU 或推理后端仍需重启 MAA 后生效。

#### v6.24.0 将移除旧版配置 `gui.json` 自动迁移

MAA 已于 v6.15.0 统一改用新版配置文件 `gui.new.json`。v6.24.0 正式版将移除旧版配置 `gui.json` 的自动迁移逻辑，后续公测版也可能提前移除；届时 `gui.json` 不会被删除，但程序不再读取该文件，尚未迁移的任务队列、配置档案与各项设置均不会带入。已在 v6.15.0 及以上版本正常使用过的用户无需操作，直接升级即可；仍在使用低于 v6.15.0 版本的用户，请先备份 `config` 目录，先升级至 v6.15.0 及以上且早于 v6.24.0 的任意版本并启动一次，确认配置正常载入后再升级。

<details>
<summary><b>English</b></summary>

#### New "Newbie" tutorial levels in Toolbox

Toolbox now includes a "Newbie" tab with 12 interactive practice levels covering common features: Combat, Candidate Stage Priority, Specified Drops, Inventory Target, Full Chip Stock, Scheduled Start, Overnight Reconnect, One-Time Timer, preserving the Robot tag in Recruitment, Export Logs, Settings Search, and Drag & Drop Update. Every level runs in an isolated sandbox without affecting your existing task queue or settings, and the list can be filtered by difficulty and completion status. Clearing levels awards Moo Coins and progresses the Simulation Space Medal achievements; Moo Coins can be redeemed in the Moo Coin Shop for interactive backgrounds ("The Gaze", "Pallas's Gaze", and "Group Buddy"), which can be switched anytime in the shop or under Settings > Background Setting.

#### Automatic highest auto-deployable supply stage and full SideStory normal stage navigation

Navigation for regular supply stages and SideStory events has been redesigned. In Combat, the supply stage dropdown options are now `CE`, `LS`, `CA`, `AP`, and `SK` (matching prefix-only entries in "Manual entry of stage names"). MAA automatically runs the highest open auto-deployable stage for the selected prefix, and existing configurations are migrated automatically. Entering a specific stage code such as `CE-5` or `AP-4` targets that exact stage across `CE-1`–`CE-6`, `LS-1`–`LS-6`, `CA-1`–`CA-5`, `AP-1`–`AP-5`, and `SK-1`–`SK-5`. For active SideStory events, MAA now supports navigating to all first-phase normal stages; common stages appear in the dropdown, while any other normal stage with the same prefix can be entered manually.

#### Offline OCR compatibility test in Performance settings

A "Test OCR Compatibility" button has been added under Settings > Performance. It runs built-in sample images in an isolated process to check OCR recognition for the selected GPU and inference backend (DirectML, WebGPU, or CPU). Running the test does not require restarting MAA, and you can inspect per-case details and copy diagnostic info once it finishes. Switching the GPU or inference backend for actual runs still requires restarting MAA.

#### Upcoming removal of legacy `gui.json` auto-migration in v6.24.0

MAA completed migrating all settings to the new `gui.new.json` format in v6.15.0. Starting with the v6.24.0 stable release (and possibly earlier in subsequent beta builds), MAA will remove automatic migration from legacy `gui.json`. The old `gui.json` file will not be deleted, but MAA will no longer read it, so unmigrated task queues, profiles, and settings will not be carried over. Users already running v6.15.0 or later need no action and can upgrade directly. If you are still on a version earlier than v6.15.0, back up your `config` directory, upgrade to any release from v6.15.0 through v6.23.x and launch it once to confirm your settings load properly, then upgrade to v6.24.0 or later.

</details>

----

以下是详细内容：

<details open>
<summary><b>v6.24.0-beta.1 (2026-12-28)</b></summary>

### 新增 | New

* ｢小工具｣ 新增 ｢牛币｣ 教程关卡页签，内置 12 个沙盒练习关卡（覆盖理智作战、备选关卡优先级、指定掉落、目标库存、芯片全套、定时启动、跨日重连、仅一次定时、公招保留 ｢支援机械｣、导出日志、设置搜索与拖拽更新），支持按难度与通关状态筛选、发放 ｢牛牛币｣ 及解锁 ｢模拟空间奖章｣ 成就；｢牛牛币商城｣ 上架 ｢凝视｣ ｢帕拉斯的凝视｣ ｢群友｣ 3 款交互式动态背景，支持在商城或 ｢设置 - 背景设置｣ 中切换启用并联动莫奈取色 ([#19168](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19168), [#19802](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19802), [#19829](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19829)) @ABA2396
* ｢领取奖励｣ 新增凭证交易所月度兑换，支持绿票商店（第一层全部购买、第二层寻访凭证与招聘许可）、黄票商店（寻访凭证、模组数据块；同时勾选时先买空寻访凭证，黄票不足以买空寻访凭证时两种均不兑换）与红票商店（模组数据块），按任务记录当月完成状态并适配外服，`Award` 任务接口同步新增对应参数；｢小工具 - 牛杂｣ 新增 ｢黄票商店模组数据块｣ 与 ｢红票商店｣，原 ｢黄票商店｣ 更名为 ｢黄票商店寻访凭证｣ ([#19627](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19627)) @qiyi71w @Daydreamer114
* ｢设置 - 性能设置｣ 新增 ｢测试 OCR 兼容性｣ 离线测试功能，在独立进程中使用内置测试图片验证当前所选 GPU 与推理后端（DirectML、WebGPU、CPU）的 OCR 兼容性并支持查看明细与复制诊断信息，仅测试无需重启，实际推理切换 GPU 或推理后端仍需重启生效；新增 `AsstEvalOcr` 接口，原 ｢使用软件渲染｣ 更名为 ｢界面使用软件渲染｣ ([#19735](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19735)) @ABA2396
* 重做 Windows 下 WSA 支持：新增 ｢WSA｣ 连接配置（保留 ｢WSA 旧版本｣ 兼容早期 WSA）、｢启用 WSA 窗口截图增强｣（支持自动检测与定位多开窗口，仅在 ｢WSA 增强触控（实验功能）｣ 下生效）与 ｢WSA 增强触控（实验功能）｣（支持自由窗口触控与宿主输入兜底）。测试功能，遇到问题请通过 ｢设置 - 问题反馈｣ 反馈 ([#19463](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19463), [#19809](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19809)) @JasonHuang79 @ABA2396
* 整合 MaaFw 系列控制器为统一的 `MaaFwController`，新增 Linux 控制单元（`MaaLinuxControlUnit`）支持与截图耗时回调（集成者可通过 `AsstSetConnectionExtras` 指定 `control_unit` 与 `target_is_pc`），同步升级 MaaFramework 至 v5.13.0；移除 ｢MaaFwAdb（实验功能）｣ 触控模式并自动迁移旧配置，切换至 ｢ADB Input｣ 或雷电模拟器搭配 ｢MaaTouch｣ 时新增风险提示弹窗 ([#19455](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19455), [#19809](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19809)) @litwak913 @horror-proton @satgo1546 @ABA2396
* ｢设置 - 性能设置｣ 的 GPU 下拉框置灰禁用并标注已知存在兼容性问题或不可用的显卡，键盘与滚轮切换时自动跳过禁用项；新建配置自动跳过不可选的默认 GPU，系统默认 GPU 不可选时改用 CPU 推理并提示 ([#19687](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19687)) @ABA2396
* 自动更新移动文件或启动期读取配置遇到文件占用时，通过 Windows Restart Manager 展示占用软件名称与 PID，并优化错误弹窗的异常分类与启动配置占用保护 @ABA2396
* ｢设置 - 运行设置｣ 中的 ｢开始前脚本｣ 与 ｢结束后脚本｣ 新增复选框开关，旧配置自动迁移保持原启用状态 ([#19697](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19697)) @Kagura-Nanaa @ABA2396
* 刷理智关卡提示支持活动搓玉效率字段（`OrundumEfficiency`）的五语言本地化展示 ([#19758](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19758)) @ABA2396
* 支持外服黑流树海地图节点名本地化替换、非中文界面路由日志显示本地化节点名，以及肉鸽按主题区分战斗关卡名替换规则 ([#19760](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19760)) @HX3N @weirj2016-ai
* YostarKR add support for the BlackFlow Integrated Strategies theme ([#19744](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19744)) @HX3N

### 改进 | Improved

* 重构 SideStory 与常规资源关导航：支持手动输入全部常规资源收集关卡（`CE-1`–`CE-6`、`LS-1`–`LS-6`、`CA-1`–`CA-5`、`AP-1`–`AP-5`、`SK-1`–`SK-5`）与当期 SideStory 全部第一期普通关；｢理智作战｣ 下拉列表中的资源关改为 ｢龙门币｣ ｢经验｣ ｢技能｣ ｢红票｣ ｢碳｣，仅输入前缀（`CE`、`LS`、`CA`、`AP`、`SK`）或选择下拉项时自动前往当天开放且可代理的最高关卡，旧配置自动迁移 ([#19726](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19726)) @ABA2396 @Saratoga-Official
* 优化 Android ncnn OCR 推理性能与内存占用，改为多框外层并行识别、冷启动探测阶段使用临时内存池并优化 CTC 解码，识别结果与桌面端保持一致 ([#19727](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19727)) @Aliothmoon
* 优化关卡掉落数量识别，复用已命中物品的模板匹配结果并改为局部区域裁剪，减少重复匹配与全图拷贝 ([#19770](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19770)) @Aliothmoon
* 优化模板匹配与颜色计数（`RGBCount` / `HSVCount`），消除冗余色彩空间转换、空掩码分配与临时矩阵 ([#19783](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19783)) @Aliothmoon
* 优化 `BattleDataConfig` 按名查询与 `TemplResource` 模板路径索引，减少线性扫描与目录遍历开销 ([#19728](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19728)) @Aliothmoon
* 合并并精简资源加载与头像缓存链路日志为按阶段汇总，修正跨盘符相对路径日志为空的问题 ([#19751](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19751)) @ABA2396
* 统一全局按钮组（`ButtonGroup`）的半透明样式 ([#19802](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19802)) @ABA2396

### 修复 | Fix

* 修复非宿舍基建自定义排班候补选人（含训练室协助者）与回收站补位误排本设施现任干员的问题，正在本设施工作且心情达标的干员保持可选，训练室未选中协助者候补时维持原协助者；同步更新五语言基建排班协议文档 ([#19776](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19776)) @ABA2396
* 修复基建副手换班受干员 ｢特别关注｣ 筛选影响导致换人错误的问题，选人前自动关闭 ｢特别关注｣ 并优化进入状态判断 @status102
* 补齐 WebGPU 与 DirectML（覆盖 OCR、战斗模型与黑流树海地图感知链路）的 GPU 推理设备失效检测，显卡驱动重置或设备丢失时停止剩余队列并提示重启，同时在准备阶段失败时复位肉鸽运行状态 ([#19771](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19771)) @ABA2396
* 修复肉鸽 `StartActionReCheck` 与 `InBattleFlagReCheck` 超过重试上限后未报错的问题，改为上报任务出错并支持插件在回调中标记任务失败 ([#19808](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19808)) @Saratoga-Official
* 修复干员与仓库识别进行中切换语言导致列表重复并在公招读取潜能时异常崩溃的问题，改为原地刷新展示名与状态提示；修复帕拉斯语言物品表缺失导致清空 ｢理智作战｣ 与 ｢库存保持｣ 材料配置的问题 ([#19757](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19757)) @ABA2396
* 修复干员识别与仓库识别异步滑动翻页时的 `TaskData` 缓存与插件回调并发竞态 ([#19731](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19731)) @Aliothmoon
* 修复生息演算 ｢重启锚点｣ 在画面存在轻微拉伸或偏移时无法识别二倍速按钮导致卡住的问题 ([#19736](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19736)) @Aliothmoon
* 修复限时签到进入活动页但未识别到签到弹窗时未关闭页面导致后续更换主题报错的问题，并为更换主题入口补充关闭公告与活动弹窗分支 ([#19755](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19755)) @ABA2396
* 扩展五服控制中枢模板掩码覆盖完整版本号区域，并调整识别阈值与 ROI ([#19725](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19725)) @ABA2396
* 修复 ｢牛杂｣ 任务运行期间说明区域无法滚动的问题 ([#19723](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19723)) @inverteum
* 修复任务出错提示未显示队列中自定义任务名的问题 ([#19715](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19715)) @glycerol0193-blip
* 修复部分邮箱客户端深色模式下通知邮件外围出现白边的问题 ([#19710](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19710)) @CodingAQ
* 修复更新下载总大小未知时仍显示异常百分比的问题 ([#19705](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19705)) @cangercat
* 修复导航到 11-18 时误点塔楼骑士之书的问题 ([#19690](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19690)) @noirz607
* 移动基建设施左下角按钮的点击位置以避开屏幕边缘 ([#19701](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19701)) @moranfanhua
* 略微降低战前剧情跳过按钮的匹配阈值 ([#19699](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19699)) @moranfanhua
* 修复任务参数校验失败时误修改任务原有启用状态的问题 ([#19734](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19734)) @ABA2396
* 修复黑流树海开局奖励确认后将正在离场的卡片误识别为待选卡片的问题 @ZiyinLin
* 修复黑流树海快速起飞说明文案过长时不换行被截断的问题 ([#19767](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19767)) @HX3N
* 移除小房子快捷切换（`QuickSwitch@Base`）的 `maskRange` 并恢复默认匹配阈值 0.8 @ABA2396
* 补充狙击干员 ｢阵地射手｣ 分支枚举 ([#19738](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19738)) @yfeng1714
* 修复 ｢自动战斗｣ 页面切换作业后关卡页签高亮指示条错位的问题 ([#19817](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19817)) @Qingying828
* 修复五语言全量更新提示弹窗中目录结构示例缺失反斜杠的问题 ([#19828](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19828)) @dss1222
* 修复国服干员识别将 ｢赤刃明霄陈｣ 误识别为 ｢赤刃明雪陈｣ 的问题 ([#19827](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19827)) @guapisolo
* 修复肉鸽技能选择识别在初始化图像前设置任务信息触发空图像报错日志的问题，并为各图像识别分析器补齐空图像判断与警告日志 @status102
* 修复多处任务资源配置问题（`MiniGame@PV@19` 继承缺失、萨卡兹与界园路由节点 `roi` 缺失、肉鸽招募与同名装置职业冲突），并严格校验 OCR `text` 字段类型为字符串数组 ([#19741](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19741)) @ABA2396
* YostarEN fix invalid `text` type in `BattleQuickFormationSkillPage` ([#19741](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19741)) @ABA2396
* YostarEN fix Fang the Fire-Sharpened OCR replacement rule, remove duplicate `THRM-EX` rule, and update resolution prompt to `1920x1080` @Constrat
* YostarKR add missing `roi` to startup and account-switch tasks ([#19741](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19741)) @ABA2396
* YostarKR fix character and item name OCR replacement rules that never matched ([#19818](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19818)) @dss1222

### 文档 | Docs

* 模拟器和设备支持目录页改为列出 Windows、Mac、Linux、Android 平台入口 ([#19446](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19446)) @Artoria2e5
* 更新五语言集成协议文档中连战代理倍率的服务器差异，日、英、韩服已改用新列表 ([#19737](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19737)) @ABA2396
* 更新族谱（将五语言安装文档中的 MAA-Meow 链接更新至文档站）([#19826](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19826)) @JasonHuang79
* 修正集成战略协议文档中 `promotion_rarity` 的字段说明 ([#19773](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19773)) @dss1222
* Add missing fields to the Korean integrated strategy schema documentation ([#19772](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19772)) @dss1222
* Fix broken command, typo, and incomplete touch mode descriptions in Korean documentation ([#19798](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19798)) @dss1222

### 其他 | Other

* 补齐 MaaWpfGui 静默与缺少异常对象的 catch 日志，并避免 `MallTask` 计算属性在配置反序列化时触发 `ConfigFactory` 重入 ([#19706](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19706)) @ABA2396 @XXLC
* 优化资源同步工作流的并发控制、推送重试与 hotfix 差异检测 ([#19733](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19733)) @ABA2396
* 修复 `ResourceUpdater` 在非 Windows 系统下检查游戏数据目录路径不兼容正斜杠的问题 ([#19779](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19779)) @HX3N
* `tools/ResourceUpdater` 新增适配 CMake 的游戏数据仓库克隆脚本 @Constrat
* 升级 CI 依赖 `softprops/action-gh-release` 至 3.1.0、`marocchino/sticky-pull-request-comment` 至 4 ([#19703](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19703), [#19788](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19788)) @dependabot
* 更新仓库内置 AI skills @ABA2396

</details>
