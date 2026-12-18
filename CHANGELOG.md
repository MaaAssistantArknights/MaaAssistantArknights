## v6.23.5

### Highlights

#### macOS 27.3 用户请切换至 ｢系统屏幕捕捉｣

由于 macOS 27.3 的系统权限变更，PlayTools 的 ｢默认兼容模式｣ 和 ｢优化加速模式｣ 截图可能失效。Mac 版现已将 ｢系统屏幕捕捉｣ 设为 PlayTools 的默认截图方式，并提升了其稳定性。建议 macOS 27.3 用户在 ｢设置｣ > ｢连接设置｣ > ｢截图模式｣ 中改用 ｢系统屏幕捕捉｣。首次使用需在 ｢系统设置｣ > ｢隐私与安全性｣ > ｢录屏与系统录音｣ 中允许 MAA 访问。运行期间请勿将游戏设为全屏、最小化或移动到其他显示器。

#### Linux / macOS 支持实验性 WebGPU 推理

Linux 版现已支持基于 Vulkan 的 WebGPU 推理，加上此前已支持的 macOS（Metal），Linux 与 macOS 均可使用 GPU 加速识别。macOS 用户可在 ｢设置｣ > ｢系统设置｣ 中开启 ｢使用WebGPU（实验功能）｣，修改后需重启 MAA。WebGPU 仍为测试功能，初始化失败时会自动回退到 CPU 推理，如遇问题请在 GitHub 提交 issue 反馈。

#### 卫戍协议极速模拟支持刷角标

MAA 现支持在国服卫戍协议第 3 期 ｢规程｣ 中自动刷取金色或彩色策略角标。在 ｢小工具｣ 的 ｢牛杂｣ 页签选择 ｢卫戍协议｣，将模式设为 ｢刷角标（完整通关）｣。使用活动默认皮肤，手动放弃已有存档后，从有 ｢极速模拟｣ 入口的活动主界面启动。MAA 会选择尚未达标的策略，购买并部署干员，直到达到设定的胜场数，或所有策略均已达标。

#### 适配 26.12.2 新版装扮面板的主题切换

已适配游戏 26.12.2 新版装扮面板，按名称切换主题与自动切回日间主题现可正常使用。

<details>
<summary><b>English</b></summary>

#### macOS 27.3 users: switch to System Screen Capture

Due to system permission changes in macOS 27.3, the PlayTools screenshot modes "Default Compatible" and "Optimized Acceleration" may stop working. The Mac app now uses "System Screen Capture" as the default PlayTools screenshot mode and makes it more reliable. macOS 27.3 users are advised to switch to "System Screen Capture" in Settings > Connection Settings > Screenshot Mode. On first use, allow MAA in System Settings > Privacy & Security > Screen & System Audio Recording. While running, do not put the game in full screen, minimize it, or move it to another display.

#### Experimental WebGPU inference on Linux and macOS

Linux builds now support WebGPU inference on Vulkan. Together with the existing macOS (Metal) support, GPU-accelerated recognition is now available on both Linux and macOS. On macOS, turn on "使用WebGPU（实验功能）" (Use WebGPU, experimental) in Settings > System Settings, then restart MAA. WebGPU is still experimental and falls back to CPU inference if it fails to initialize. If you run into problems, please open an issue on GitHub.

#### Farm strategy badges in Stronghold Protocol

On the CN server, MAA can now farm gold or colored strategy badges in Stronghold Protocol Season 3 (Regulation). In Toolbox, open Stronghold Protocol and select “Farm badges (full clear)”. Use the default event skin, abandon any saved run, and start from the event screen that offers Express Simulation. MAA selects strategies that still need clears and plays until it reaches the requested number of wins or every strategy has earned the target badge.

#### Theme switching adapted for the new outfit panel

Adapted to the redesigned in-game outfit panel so switching themes by name and automatically returning to the daytime theme work properly.

</details>

----

以下是详细内容：

<details open>
<summary><b>v6.23.5 (2026-12-18)</b></summary>

### 新增 | New

* 繁中服新增 ｢泡影蒼霆｣ 活动关卡导航 ([#19646](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19646)) @momomochi987
* 繁中服新增 ｢陣地足球錦標賽｣ 小游戏的入口模板 ([#19648](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19648)) @amasoiD

### 改进 | Improved

* 重新设计 SMTP 邮件通知模板，按任务完成、出错、停滞显示带颜色的状态标签，日志配色适配暗色模式，图片资源内嵌；新增 ｢任务完成但含错误｣ 的通知类型，按完成通知的策略发送 ([#19578](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19578)) @ArsvineZhu
* 复刻的 SS 活动输入 `SSReopen-<关卡前缀>` 可一次性刷完该活动的全部普通关 ([#19642](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19642)) @Nenieco-001
* 减少 WPF GUI 启动阶段重复的 GPU 检测 ([#19261](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19261)) @GoldenSection0618
* 减少带掩码模板匹配的内存占用与计算量 ([#19636](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19636)) @Aliothmoon
* 更新保全作业，新增多索雷斯商业地块与自走机械搏斗场保全作业 @Saratoga-Official

### 修复 | Fix

* 修复基建换班进入已识别的发电站失败时换班流程直接结束的问题，现会返回总览并从该房间重试 ([#19643](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19643)) @baochennum1
* 修复多作业自动战斗结算时博士等级提升界面遮挡三星区域导致任务出错停止的问题 ([#19625](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19625)) @qiyi71w
* 修复带掩码的模板匹配在纯色区域被判为满分的问题 ([#19636](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19636)) @Aliothmoon
* 修复界园通宝 ｢衡-雾凇｣ 识别错误 @ABA2396
* 修复界园事件 ｢应“蕴”而生｣ 识别失败的问题 ([#19689](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19689)) @noirz607
* YostarEN/JP/KR adapt the series list to the updated in-game layout ([#19673](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19673)) ([#19675](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19675)) @Manicsteiner @HX3N @Constrat
* YostarEN tighten OCR replacement rules to exact match and fix misplaced apostrophes @Constrat
* YostarEN fix the JieGarden encounters "Money-Minded Liu" being misread as "Liu'er" and "Memorial Hall Entrance" failing on accented text ([#19640](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19640)) @baochennum1 @Constrat
* YostarJP fix the OCR replacement rule for 雕伥 (彫像器鬼) ([#19673](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19673)) @Manicsteiner
* YostarJP relax the OCR replacement rule for 焔狐竜オーキッド (焰狐龙梓兰) ([#19688](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19688)) @Ronnoc

### 其他 | Other

* MaaDeps 升级至 v2.15.2 ([#19610](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19610)) @Aliothmoon
* WPF GUI 加群链接添加 platform=windows 参数 ([#19635](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19635)) @Aliothmoon
* 移除不再维护的 MaaUnified 子模块及相关 CI ([#19684](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19684)) @SherkeyXD
* 重新压缩部分模板图 @Constrat

</details>

<details>
<summary><b>v6.23.4 (2026-12-13)</b></summary>

### 新增 | New

* 库存保持新增 ｢活动结束前 48H 吃当周过期理智药｣，当前活动剩余不足 48 小时时会使用本周内过期的理智药，对未设药剂预算的关卡同样生效 @ABA2396
* 新增面向实体机的 ARPS 截图后端（实验性），在连接设置中选择 ｢ARPS（实验性）｣ 使用；选择后会自动隐藏并回退不兼容的 MaaFwAdb 触控。测试功能，可能存在未发现的问题，遇到问题请通过 ｢设置 - 问题反馈｣ 反馈 ([#17138](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/17138)) @VisoTC @Aliothmoon
* Linux 支持 WebGPU（Vulkan 后端）推理 ([#19223](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19223)) @dragove
* 新增 DS 活动关卡导航 ([#19492](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19492)) @jinghero

### 改进 | Improved

* macOS 版完善 ｢系统屏幕捕捉｣（MacSCK）截图并设为 PlayTools 默认截图方式：按 60 FPS 判定缓存帧是否有效，必要时等待新帧；初始化与等待加入超时，失败时正确清理；捕捉流失效时自动重建并校验截图尺寸；新增 `AsstReleaseScreencap` 接口，任务结束后释放捕捉流 ([#19574](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19574)) @hguandl
* 更新各肉鸽主题中莫菲丝的招募逻辑 @Saratoga-Official
* 关卡导航 OCR 改为只保留字母、数字和连字符，并放宽 OPERATION 标签匹配 @ABA2396

### 修复 | Fix

* 修复库存保持在带难度后缀的关卡（如 `10-6-Hard`、`12-17-HARD`）上查不到理智消耗，导致理智不足时仍进入关卡的问题 ([#19600](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19600)) @xiaohuang114 @status102
* 修复肉鸽 ｢月度小队｣ 的第三层退出流程：水月退出时不再卡在追忆弹窗，傀影第三层退出前先处理通讯，通讯未全部解锁时抵达第三层的任务继续探索 ([#19507](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19507)) @ZiyinLin @moranfanhua
* 调整界园 ｢月度小队｣ 切换的点击范围，避免误点进干员详情 ([#19567](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19567)) @ZiyinLin
* 修复公开招募无法识别 999+ 招聘许可数量的问题 @ABA2396
* 修正 ｢作战日报｣ 的关卡代号识别，外服剿灭关卡名含空格时不再误读连字符 @ABA2396
* 缩小访问好友的点击范围 ([#19573](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19573)) @noirz607
* 将 BlackFlow 地图感知的 Json 解析统一迁移至 meojson，可选字段存在时恢复严格类型校验 ([#19592](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19592)) @Aliothmoon
* yj 怎么喜欢在莫名其妙的地方加个点（关卡名 OCR 忽略多余的引号） @ABA2396
* YostarJP relax the OCR replacement rule for Ch'en the Dawnstreak (赤刃明霄チェン) ([#19554](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19554)) @an4misery

### 其他 | Other

* 自动关闭未使用模板的 issue，并移除 blank issue 入口 ([#19438](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19438)) @Saratoga-Official
* 精简 AGENTS.md 的格式化说明，收窄技能触发条件与排查流程 ([#19605](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19605)) ([#19606](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19606)) @MistEO
* 升级 CI 依赖 softprops/action-gh-release 至 3.0.5 ([#19538](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19538)) @dependabot

### MaaMacGui

#### 新增 | New

* PlayTools 截图模式默认改为 ｢系统屏幕捕捉｣；macOS 27.3 及以上仍使用 ｢默认兼容模式｣ 或 ｢优化加速模式｣ 时，启动时弹出兼容性提示，可直接前往设置或选择不再提示；任务结束后释放屏幕捕捉流，连接期间跳过释放 @hguandl
* 基建换班添加回收站和副手换人选项 ([#185](https://github.com/MaaAssistantArknights/MaaMacGui/pull/185)) @HosamaJJF @hguandl

</details>

<details>
<summary><b>v6.23.3 (2026-12-02)</b></summary>

### 新增 | New

* 肉鸽 ｢月度小队｣ 模式支持按各小队奖励任务自动适配策略，覆盖傀影、水月、萨米、萨卡兹和界园主题，支持抵达第三层、部署指定干员、部署召唤物和使用指定技能，开局固定为指挥分队；开启 ｢月度小队通讯｣ 且奖励已领取时自动回退常规探索以推进通讯 ([#18225](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/18225)) @moranfanhua @ZiyinLin
* YostarJP/KR add CF stage navigation @Manicsteiner @HX3N

### 修复 | Fix

* 适配新版装扮面板的主题切换，支持按名称切换与自动切回日间主题，保留旧版兼容，并拦截未解锁主题的确认按钮 ([#19488](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19488)) @jinghero
* 修复肉鸽自动部署尝试将 ｢风雪之眼｣ 部署到空地块的问题 ([#19449](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19449)) @ZiyinLin
* YostarJP broaden the OCR replacement rule for Vina Victoria (ヴィーナ・ヴィクトリア) ([#19427](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19427)) @an4misery
* YostarEN improve OCR recognition for "Orders Acquired" in Infrastructure at 720p @Constrat
* YostarEN tighten the OCR replacement rule for Blitz to exact match @Constrat

</details>

<details>
<summary><b>v6.23.2 (2026-11-25)</b></summary>

### 修复 | Fix

* 修复黑流树海秘境行商买卖时点击商品偶尔不弹出确认框的问题，改为点击商品名称下方的卡片，确认框未出现时自动补点；交易中止时停止任务并提示具体原因 ([#19409](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19409), [#19407](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19407)) @ZiyinLin
* 修复国服刷理智 ｢代理倍率｣ 设为 AUTO 时，使用理智药后所选倍率可能超过 ｢指定次数｣ 剩余次数的问题 @status102
* 修正界园肉鸽自动战斗作业中引用了未定义干员组的问题 ([#19413](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19413)) @temple-dian
* YostarEN/JP/KR add entry templates for the "PF" minigame @Constrat @Manicsteiner @HX3N
* YostarJP/KR update the localized name of the "PF" minigame @Manicsteiner @HX3N
* YostarJP add an OCR replacement for the Japanese name of 凯尔希·思衡托 @Manicsteiner

### 文档 | Docs

* 更新 ｢卫戍协议｣ 与生息演算 ｢重启锚点｣ 的任务说明，｢卫戍协议｣ 需使用卫戍默认主题 UI，PC 端连接时提示关闭 ｢特殊玩法键位｣ 的快捷键显示，｢重启锚点｣ RA-4 需保持 60 帧 ([#19415](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19415)) @Saratoga-Official

### 其他 | Other

* 升级 HandyControls 至 3.7.0 ([#19416](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19416)) @Aliothmoon
* 新增 PC 端 Issue 反馈模板 ([#19379](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19379)) @Saratoga-Official

</details>

<details>
<summary><b>v6.23.1 (2026-11-23)</b></summary>

### 改进 | Improved

* ｢OS-喀兰贸易技术研发部｣ 小游戏在当前关卡已达成时自动进入下一关，领取奖励后自动继续 ([#19360](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19360)) @Daydreamer114 @ABA2396
* 调整各肉鸽主题辅助干员的招募与晋升优先级，令、稀音、冻河和电弧不再作为开局优先招募 @Saratoga-Official

### 修复 | Fix

* 修复肉鸽自动战斗中待部署区域的召唤物查询部署策略错误的问题 @status102
* YostarJP 修复公招标签 ｢範囲攻撃｣ 偶发被识别为 ｢範囲攻擊｣ 导致同页少识别一个标签的问题 ([#19364](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19364)) @Or1a

### MaaMacGui

#### 新增 | New

* 新增 ｢卫戍协议｣ 小游戏 @hguandl

</details>

<details>
<summary><b>v6.23.0 (2026-11-21)</b></summary>

### 新增 | New

* 国服卫戍协议第 3 期 ｢规程｣ 新增 ｢刷角标（完整通关）｣ 模式，每个策略累计通关 3 次可获金色角标，6 次可获彩色角标。`StrongholdProtocol` 任务接口支持通过 `mode` 选择刷分或刷角标 ([#19325](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19325)) @ABA2396

### 改进 | Improved

* 调整各肉鸽主题的招募与晋升优先级，将塔露拉、克莱门莎、冻河和结城理加入开局优先招募名单 ([#19164](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19164)) @Saratoga-Official
* 同一张截图上，使用相同区域、模型和检测模式的候选任务可复用 OCR 结果。区域识别只处理所需范围的掩码 ([#19300](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19300)) @Aliothmoon
* Android 原生 OCR 共用文本检测模型，在两次识别之间释放空闲内存，K70U 实测常驻内存减少约 240 MB。OCR 线程改由系统调度，并缩短了线程忙等时间 ([#19334](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19334), [#19333](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19333)) @Aliothmoon

### 修复 | Fix

* 修复自动战斗关卡名复核偶发不通过的问题 @status102
* 修复保全派驻抽卡按钮在可用时识别不到的问题，改为按调配图标的启用状态识别 ([#19340](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19340)) @Or1a
* 肉鸽战斗前点击 ｢快捷编队｣ 未打开面板时会自动重试，并修正繁中、日、韩服的按钮点击区域 ([#19322](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19322)) @momomochi987
* 修复更换主题时偶尔找不到 ｢梦乡｣ 的问题 ([#19332](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19332)) @noirz607
* 修复 macOS 系统截图在游戏窗口较小时缩放错误的问题 ([#19327](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19327)) @Or1a
* 修复 Windows 下调试截图文件名的编码错误 ([#19324](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19324)) @youzibigg
* 修复繁中服萨米肉鸽在 ｢密靜林地｣ 因区域名识别错误而无法切换策略的问题 ([#19307](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19307)) @momomochi987
* Update Integrated Strategies relic and encounter names on YostarKR, and handle JieGarden encounters that share a Korean name ([#19310](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19310)) @HX3N
* Ignore spaces when recognizing event sign-in pop-ups on YostarKR @HX3N

### 文档 | Docs

* 在贡献指南和 Issue 模板中补充使用 AI 撰写 PR、提交信息和 Issue 的注意事项 @dantmnf
* 修正繁体中文 README 中 MaaX 的 TypeScript 接口链接 ([#19297](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19297)) @farisbasha

</details>
