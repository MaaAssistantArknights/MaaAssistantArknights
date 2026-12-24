---
name: side-story-navigation
description: 新增或更新 MAA SideStory（别传）活动的关卡导航和本地 StageActivityV2 测试配置。仅在用户明确要求同步活动时才操作 MaaRelease。
---

# SideStory 活动导航 Skill

新增或更新一个 SideStory 活动的关卡导航，涉及多个文件的联动修改。

## 用户输入格式

典型输入是一行式：活动 wiki 链接 + 关卡号与掉落物名称粘着的配对（搓玉关如有一并给出）：

```text
https://prts.wiki/w/昨日海 6全新装置 7转质盐组 8液化高能气体
```

- wiki 链接用 WebFetch 抓取，提取：活动全名、关卡开放起止时间、分期章节名（二期/三期章节名及其开放时间）。**关卡前缀（关卡代号形如 `YW-N`）在 wiki 活动主页通常没有**，可靠路径是从关卡子页面确认（如直接访问 `https://prts.wiki/w/<XX>-1` 验证页面存在），拿不准就向用户要。
- `<关卡号><材料名>` 配对：材料名在 `resource/item_index.json` 按 `name` 字段反查 key，得 Drop 的 item ID；掉落配对只给材料名，关卡固定掉落的当期活动代币不作 Drop。
- 选章三件套（方式、识别内容、roi 坐标）与进活动等待时间不在输入里，需另行向用户收集。

## 必需信息清单

先从用户输入与 wiki 链接提取；仍缺的向用户收集，列出缺少的项目。

| # | 信息项 | 来源 | 说明 | 示例 |
| --- | -------- | ------ | ------ | ------ |
| 1 | 活动前缀代号 XX | wiki/用户 | 两字母关卡前缀；wiki 活动主页通常无关卡代号，从关卡子页面确认（访问 `prts.wiki/w/<XX>-1` 验证）或直接问用户 | `TO` |
| 2 | 活动全名 | wiki | 填入 StageActivityV2 的 Tip/StageName | `昨日海` |
| 3 | OpenOcr 识别文字 | wiki | 活动名、二期章节名、三期章节名（如有），见 §2.4 | `昨日海, 我们的伊比利亚` |
| 4 | 关卡编号列表 | 用户输入 | 通常后三关 + 可选搓玉关 | `6, 7, 8` 或 `4, 6, 7, 8` |
| 5 | 各关卡掉落物名称（非搓玉关） | 用户输入 | 用于查 `item_index.json` 取 ID | `全新装置、转质盐组、液化高能气体` |
| 6 | 搓玉效率（如有搓玉关） | 用户 | 填入 `OrundumEfficiency` 数值（每理智合成玉数），不查表；过渡期可保留 `Drop` 供旧版回退，后续直接省略 `Drop` | `0.98` |
| 7 | 关卡开放时间 | wiki | 起止时间，**用关卡关闭时间，勿用商店截止时间**（见 §3.2） | `10.9 12:00 — 10.23 03:59` |
| 8 | 选章方式 | 用户 | OCR 文字 / 模板图 | OCR ｢伊比利亚｣ 或模板图 |
| 9 | 选章识别内容 | 用户 | OCR 文字或模板图文件名；基本是第一期章节名（或其局部），但具体措辞与能否被 OCR 识别无法预判，须由用户从活动内截图确认 | `伊比利亚` |
| 10 | 选章 roi 坐标 | 用户 | 用户可能用 `[x, y, w, h]` 或 `x+w y+h` 两种格式之一 | `[870, 560, 120, 50]` 或 `x870+120 y560+50` |
| 11 | 进活动后等待时间 | 用户 | postDelay 毫秒数，默认 5000 | `5000`（等 5 秒） |

> 若选章方式为模板图，还需额外提醒用户提供模板图片，并准备修改 `MinimumRequired` 版本号。

## 0. 术语

| 简称 | 含义 |
| ------ | ------ |
| **XX** | 活动前缀代号，如 `TD`、`TO`、`AT`，取自关卡名 `XX-7` 的前半 |
| **tasks 导航文件** | `resource/tasks/Stages/XX.json` |
| **StageActivityV2** | `build/bin/Debug/cache/gui/StageActivityV2.json`（主仓库的缓存副本） |
| **MaaRelease** | 上级目录 `../MaaRelease/MaaAssistantArknights/api/` 下的镜像文件 |

## 1. 涉及的文件

| # | 文件路径 | 必需性 | 作用 |
| --- | ---------- | -------- | ------ |
| 1 | `resource/tasks/Stages/XX.json` | ✅ 必须 | 活动入口与选章任务定义（`XX-OpenOpt`、`XX-Open`、`XX-OpenOcr`、`XXChapterToXX`）；第一期普通关找关由 `StageNavigationTask` 自动复用通用定向寻关，无需逐关手写 |
| 2 | `build/bin/Debug/cache/gui/StageActivityV2.json` | ✅ 本地测试 | 本地构建缓存，客户端运行时从远程 API（`gui/StageActivityV2.json`）拉取，改此文件用于本地测试 |
| 3 | MaaRelease 的 `api/gui/StageActivityV2.json` | 授权同步时 | 客户端线上读取的源文件 |
| 4 | MaaRelease 的 `api/resource/tasks.json` | 授权同步时 | 精简导航任务覆盖层 |

## 2. tasks 导航文件结构（`resource/tasks/Stages/XX.json`）

参考往期活动（如 `AT.json`、`ME.json`、`DS.json`）。

### 2.1 关卡范围与通用导航机制

- `resource/tasks/Stages/XX.json` **只需定义活动入口与选章**，Core（`StageNavigationTask`）会对匹配 `^[A-Za-z]{2}-\d{1,2}$` 且存在 `XX-OpenOpt`（且未声明 `XX-CustomStageNavFlag`）的关卡自动执行 ｢`XX-OpenOpt` 进图 + 按关卡序号定向寻关｣，因此常规活动的第一期全部普通关（包含后三关与搓玉关）天然可用。
- `StageActivityV2.json` 的 `Stages` 数组仍登记常用刷取关卡（后三关 + 可选搓玉关）以供下拉列表展示与掉落提示；活动开服初期未登记搓玉关时，用户手动输入同前缀普通关也会按当期活动开放时间放行。
- 仅在以下特例时才需要额外补充配置：
  - **前缀 OCR 误识别**（如 `SR-` 被误认成 `5R-`）：往 `resource/tasks/hotfix/ocr_replace.json`（及日服同名文件）的 `ClickStageNameHotfix` / `ClickedCorrectStageHotfix` 补一条前缀纠错规则，随 ｢资源更新｣ 分发；
  - **单关点击偏移**（如 `PV-10` 避开旁侧入口）：在 `XX.json` 中补充一条 `XX-N@ClickStageName` 覆写 `rectMove`；
  - **纵向或反向滚动地图**（如 `IS` 纵向滚动）：在 `XX.json` 中覆写 `XX@StageNavigationSwipeToPrev`（使视口向小编号方向滚动）与 `XX@StageNavigationSwipeToNext`（使视口向大编号方向滚动；注意手指滑动方向与视口滚动方向相反），即可直接复用通用定向寻关与 `SSReopen-XX`；纵向滚动覆写时须同时覆盖 `specialParams` 中的 `extra_swipe`（改为垂直于纵向滚动的 `3` 向左、`4` 向右或 `0` 关闭，避免继承水平基类的 `1` 向上），若选关页带侧边抽屉列表还可通过 `XX@CloseStageDetail` 覆写收起详情后的界面恢复动作；
  - **特殊艺术字或异形样式无法 OCR 的关卡**（如 `TD`，以及日后补全模板图的 `DT`）：在 `resource/template/StageNavigation/SideStory/XX/` 放置按序号命名的 `XX-N.png`，`SideStoryStageNavigator` 会自动切换模板定向寻关；若将既有旧异形活动（如 `DT`）迁入模板分支，须同步移除 `XX-CustomStageNavFlag` 与精确逐关任务，并将 `XXChapterToXX.next` 改为 `["#self", "Stop"]`；
  - **多子图板块、非两位前缀或暂缺模板截图的旧异形活动**（如 `SN` 多子图、`AveMujica` 长前缀、`DT` 暂用菜名识别）：按旧格式写精确任务名 `XX-N`，Core 会优先走直接任务分支；入口仍统一命名 `XX-OpenOpt`，其中两位前缀活动（如 `SN`、`DT`）通过声明 `XX-CustomStageNavFlag`（`{"algorithm": "JustReturn"}`）显式隔离通用定向寻关与 `SSReopen-XX`。

### 2.2 任务定义模板

```jsonc
{
    "XX-OpenOpt": {
        "algorithm": "JustReturn",
        "next": ["XX-OpenOcr", "XX-Open"]
    },
    "XX-Open": {
        "baseTask": "SS-Open",
        "postDelay": 5000,              // 进活动后等待时间，按需调整
        "template": ["StageSideStory.png", "StageActivity.png"],
        "next": ["XXChapterToXX"]
    },
    "XX-OpenOcr": {
        "baseTask": "SS-OpenOcr",
        "text": [...],                   // 见下方 OCR 文本规则
        "postDelay": 5000,
        "next": ["XXChapterToXX"]
    },
    "XXChapterToXX": {
        // 方式 A：OCR 识别（章节名可被 OCR 时优先使用）
        "algorithm": "OcrDetect",
        "action": "ClickSelf",
        "text": ["章节名"],
        "roi": [x, y, w, h],
        "postDelay": 2000,
        "next": ["#self", "Stop"]
    }
}
```

### 2.3 `XXChapterToXX` 选章任务的两种方式

| 方式 | 适用场景 | algorithm |
| ------ | ---------- | ------------ |
| **A. OCR** | 章节名是可识别的文字 | `OcrDetect` |
| **B. 模板图** | 章节名不可 OCR（特殊字体/图标） | `MatchTemplate` |

方式 B 示例：

```jsonc
"XXChapterToXX": {
    "action": "ClickSelf",
    "template": "XXChapterToXX.png",
    "roi": [x, y, w, h],
    "postDelay": 2000,
    "next": ["#self", "Stop"]
}
```

> ⚠️ **使用模板图时的联动操作**：需要新增 `XXChapterToXX.png` 模板图片到 `resource/template/StageNavigation/SideStory/XX/` 目录，并且 **必须修改 StageActivityV2.json 中的 `MinimumRequired`**（详见 §3.3）。

### 2.4 OCR 文本规则

- `text` 依次列出：**活动名、二期章节名、三期章节名（如有）**，新增活动默认先写整词。
  - 示例：`"text": ["昨日海", "我们的伊比利亚"]`
  - 活动入口横幅随分期开放变化：第一期显示活动名，后续章节开放后变为对应章节名，须提前从 wiki/公告把各期章节名写全。
  - **按需切短词与保留既有容错**：新活动常规常用字默认直接写整词即可；若实机遇到生僻字或 OCR 难以整词命中的长名，可按需切短词或配置 `ocrReplace`。维护既有活动配置时，不要擅自合并或删减原本已有的容错切词。
  - **text 不允许含标点**：活动名/章节名自带标点时，优先按标点拆成无标点片段，或在需要整词匹配时通过 `ocrReplace` 剥离标点（注意不要把 `ocr_config.json` 中的等价类成员如空格写进 `[...]` 字符类，避免展开后污染字符类，拆成单字符规则或使用非捕获分组）。
  - **禁止写入不带活动特征的泛词**：不得在 `XX-OpenOcr` 的 `text` 中填入 ｢已开放｣ ｢关卡已开放｣ ｢复刻｣ ｢活动｣ 等通用提示词，否则当期多活动并存时会误进其他活动。

### 2.5 roi 坐标

由用户提供截图坐标。格式为 `[x, y, width, height]`。

- `XXChapterToXX` 的 roi 通常由用户指定形如 `x1040+150 y420+50`，即 `[1040, 420, 150, 50]`。

## 3. StageActivityV2.json

### 3.1 位置

- 本地测试缓存：`build/bin/Debug/cache/gui/StageActivityV2.json`（客户端运行时从远程 API 拉取到本地缓存，修改此文件用于本地测试）
- 线上源文件是 MaaRelease 的 `api/gui/StageActivityV2.json`。本地调试不修改该仓库；只有明确要求同步时才让两处内容一致。提交和推送仍须按用户授权执行。

### 3.2 替换规则

将旧活动条目整体替换为新活动。实际文件分三层，顶层键为客户端名（Official/YoStarJP/YoStarKR/YoStarEN/txwy），其下的 `sideStoryStage` 对象以活动前缀为键（如 `"TO"`），同级另有 `resourceCollection`、`miniGame`。下例展示的是单个活动条目本身：

```jsonc
"TO": {
    "MinimumRequired": "v6.11.0",       // 见 §3.3 版本号规则
    "Activity": {
        "Tip": "SideStory ｢活动全名｣",
        "StageName": "活动全名",
        "UtcStartTime": "2026/08/01 12:00:00",
        "UtcExpireTime": "2026/08/22 03:59:59",
        "TimeZone": 8
    },
    "Stages": [
        { "Display": "TO-9", "Value": "TO-9", "Drop": "31033" },
        { "Display": "TO-8", "Value": "TO-8", "Drop": "31013" },
        { "Display": "TO-7", "Value": "TO-7", "Drop": "30023" },
        { "Display": "TO-4", "Value": "TO-4", "OrundumEfficiency": 0.98 } // 过渡期可按需保留 "Drop" 供旧版回退，后续直接省略
    ]
}
```

> ⚠️ **时间取关卡开放周期，不取商店周期**：`UtcStartTime` = 活动关卡开放时刻（如 `12:00:00`），`UtcExpireTime` = **关卡关闭时刻**（通常开放日起第 14 天的 `03:59:59`）。活动商店兑换通常比关卡多开约一周（如关卡 10/23 03:59 关、商店 10/30 03:59 关），wiki/公告里两个时间并列时勿拿商店截止时间当 `UtcExpireTime`，因为该字段控制关卡导航在 GUI 的有效期。

### 3.3 MinimumRequired 版本号规则

| `XXChapterToXX` 方式 | 版本号处理 |
| ---------------------- | ------------ |
| **A. OCR**（精简格式只下发入口与选章） | 不低于支持 SideStory 通用导航的客户端版本；已达该下限时沿用旧活动的值 |
| **B. 模板图**（需新增模板） | 必须改为**当前最新 tag 的下一个版本** |

模板图方式的具体操作：

1. 查看当前最新版本号（如 `git describe --tags` 得到 `v6.15.1`）。
2. 将 `MinimumRequired` 改为下一个 patch 版本（如 `v6.15.2`）。
3. **通知用户复查**该版本号是否正确，因为新模板图片需要随新版本客户端分发。

### 3.4 排列顺序规则

> **StageActivityV2 的 Stages 数组按编号从大到小排列。**

高难关卡（高掉落价值）排在前面，搓玉等低关卡排在后面。

### 3.5 Drop 与 OrundumEfficiency 字段

| 关卡类型 | 字段写法 | 获取方式 |
| ---------- | ---------- | ---------- |
| 后三关（常规掉落） | `"Drop": "31033"`（`item_index.json` 的 item ID） | 在 `resource/item_index.json` 中按材料名查表取 key；活动关卡掉落为当期代币 + 材料，代币不写入 Drop，只取材料掉落 |
| 搓玉关 | `"OrundumEfficiency": 0.98`（每理智合成玉数值） | 客户端按界面语言自动本地化（如 ｢0.98 合成玉/理智｣），不查表、不计入库存维持预设；过渡期可同时保留 `"Drop"` 文本供旧版回退，后续直接省略 `Drop` |
| 其他特殊说明关 | `"Drop": "<描述文案>"` | **直接使用用户提供的描述，不查表** |

> 💡 **知识**：个别关卡可能有独立的 `MinimumRequired`（如某关卡需要更新版本才能解锁），可单独加到该关卡的条目中：`{ "Display": "XX-4", "Value": "XX-4", "OrundumEfficiency": 0.98, "MinimumRequired": "v6.16.0" }`。但用户通常不会指定，不需要主动询问。

## 4. MaaRelease 仓库同步（可选）

仅当用户明确要求同步 MaaRelease 时才进入本节。邻仓存在不代表授权；只做主仓库导航时不拉取或修改 MaaRelease。

### 4.1 前置检查

确认 MaaRelease checkout 的位置和目标分支；保护已有改动，别在不干净的工作区直接 `git pull`。找不到对应 checkout 时说明缺项，不把路径示例当作唯一目录。

### 4.2 需要同步的文件

| 文件 | 操作 |
| ------ | ------ |
| `api/gui/StageActivityV2.json` | 与主仓库缓存保持一致 |
| `api/resource/tasks.json` | 将新活动导航任务放文件**开头**（`BlackFlowTemporary` 之前），**并删除被替换旧活动的整块任务**；选章为模板图时不写入新活动任务，仅删除旧活动整块（见 §4.3） |

### 4.3 tasks.json 追加规则

- MaaRelease 的 `tasks.json` 是精简覆盖层，**只放活动入口与选章任务本身**，不放依赖项（`SS-Open`、`SS-OpenOcr`、`ClickStageName`、`StageNavigationSwipeToPrev`、`StageNavigationSwipeToNext`、`StageDetailOpened`、`CloseStageDetail` 等基础任务由客户端本地资源提供）。
- 新内容放**文件开头**（`{` 之后、第一个已有 key 之前），不是末尾。
- **同时删除被替换旧活动的全部任务块**（包括旧前缀 `<旧XX>-` 开头的所有键、`<旧XX>@` 开头的覆写键，以及 `<旧XX>ChapterTo<旧XX>` 等对应 `Stages/<旧XX>.json` 内的全部自定义选章键）：覆盖层只保留现役活动导航，与 StageActivityV2 旧条目整体替换的语义对齐。
- 内容与主仓库 `resource/tasks/Stages/XX.json` 完全一致。
- **选章为模板图时不同步新活动任务**：模板图随客户端版本分发，未达 MinimumRequired 的旧客户端拿不到模板图，覆盖层下发的导航任务无法执行；达标的客户端已自带新版 Stages 文件，覆盖层冗余。此情况下仍删除被替换旧活动的整块任务，覆盖层不保留过期导航。

## 5. 完整操作清单

0. ✅ 解析用户输入：WebFetch wiki 链接提取活动名/前缀/关卡时间（关卡关闭时刻）/各期章节名；材料名查 `item_index.json` 反查 Drop ID；仍缺的选章信息向用户收集
1. ✅ 创建/修改 `resource/tasks/Stages/XX.json`（仅含活动入口与选章任务，无需手写单关节点；常规活动 `XXChapterToXX` 结尾为 `["#self", "Stop"]`）
2. ✅ 修改 `build/bin/Debug/cache/gui/StageActivityV2.json`（本地测试缓存，替换活动，关卡按编号从大到小排列，常规关 Drop 查表，搓玉关写 OrundumEfficiency）
   - 若 `XXChapterToXX` 用模板图：修改 `MinimumRequired` 为下一个版本，通知用户复查
3. 🔶 仅在明确要求同步 MaaRelease 时，确认 checkout 并按第 4 节修改相应文件。
