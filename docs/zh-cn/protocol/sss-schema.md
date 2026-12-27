---
order: 7
icon: game-icons:prisoner
---

# 保全派驻协议

::: tip  
请注意 JSON 文件是不支持注释的，文本中的注释仅用于演示，请勿直接复制使用  
:::

```json
{
    "type": "SSS", // 协议类型，SSS 表示保全派驻，必选，不可修改
    "stage_name": "多索雷斯在建地块", // 保全派驻地图名，必选
    "minimum_required": "v4.9.0", // 最低要求 maa 版本号，必选
    "doc": {
        // 描述，可选
        "title": "低练度高成功率作业",
        "title_color": "dark",
        "details": "对练度要求很低balabala……", // 建议在这里写上你的名字！（作者名）、参考的视频攻略链接等
        "details_color": "dark"
    },
    "buff": "自适应补给元件", // 开局导能元件选择，可选
    "equipment": [
        // 开局装备选择，横着数，可选
        "A",
        "A",
        "A",
        "A",
        "B",
        "B",
        "B",
        "B"
    ],
    "strategy": "优选策略", // 或者 自由策略，可选
    "opers": [
        // 指定核心干员，自动编队时按 requirements 校验练度，可选
        {
            "name": "棘刺",
            "skill": 3,
            "skill_usage": 1
        }
    ],
    "groups": [
        // 干员编组，可选，用法同 copilot 协议中的 groups，actions 中的 name 可以填编组名
        {
            "name": "地面阻挡",
            "opers": [
                {
                    "name": "棘刺",
                    "skill": 3
                },
                {
                    "name": "泥岩",
                    "skill": 2
                }
            ]
        }
    ],
    "tool_men": {
        // 剩余所需各职业工具人数量，自动编队时按职业选取，必选
        // 按列表默认顺序（等级从高到低）选择精一 55 级以上或精二任意等级的干员，连续遇到 3 名低于精一 55 级的干员时停止该职业选取
        // 写整数时按该职业默认位置选取：先锋/近卫/重装/特种默认只选地面，狙击/术师/医疗/辅助默认只选高台
        "Pioneer": 10,
        "近卫": 2, // 中英文均可
        "Medic": 2,
        // 也可以按职业内嵌套对象分别指定地面、高台与不限位置的数量（ground/high/any，也兼容 地面/高台/任意）
        // any 不区分地面与高台，在允许高台干员部署在地面的地图（ranged_on_ground 为 true）下可用于补充任意位置的工具人
        // 选人时优先消耗与干员位置匹配的 ground/high 名额，用尽后才消耗 any 名额；若该职业在游戏内不存在对应部署位干员（如狙击写 ground），解析会报错
        "Special": {
            "ground": 1,
            "high": 2,
            "any": 1
        }
    },
    "tool_men_priority": {
        // 工具人优先级，可选
        // 按职业指定优先编入的工具人及其技能（1/2/3，不填则使用游戏默认技能）；工具人模组固定使用默认
        // 也可以在指定干员下面写子职业（如 { "name": "执旗手" }），用于决定指定干员之外的工具人选择优先级
        // 子职业条目不能指定技能，固定使用游戏默认技能
        // 优先级干员和子职业同样受黑名单限制：黑名单中的干员名、职业名或子职业名与工具人优先级重合时黑名单优先生效，命中黑名单的干员不会被选为工具人
        // 例如黑名单写 ｢桃金娘｣、优先级写子职业 ｢执旗手｣ 时，会优先选择除桃金娘以外的执旗手
        // 若优先级干员不存在、练度不足或无法选择指定技能，则跳过该干员并回退选择其他符合条件的非黑名单干员；若可用工具人仍不足则编队失败
        "Pioneer": [
            {
                "name": "桃金娘",
                "skill": 1
            },
            {
                "name": "执旗手"
            }
        ],
        // 干员组合优先级，可选，优先于按职业优先级选人
        // 每个组合由 name、count、ordered（可选，默认 false）、required、optional 组成；required 中的干员必须全部满足
        // ordered 为 false（默认）时，optional 不限顺序，优先计入已在核心中的成员，其余按练度从高到低补足到 count 人；ordered 为 true 时，optional 严格按从上到下书写顺序补足到 count 人
        // 组合成员可来自待选工具人或已在核心干员中的干员（核心干员直接计入组合人数，不占用工具人名额）
        // 组合成员作为工具人时同样受黑名单限制；组合整体必须满足 tool_men 的各职业数量限制与工具人练度限制，否则跳过该组合，回退正常选人
        "combos": [
            {
                "name": "天有四时",
                "count": 4,
                "ordered": false, // 可选，默认 false；需严格按 optional 书写顺序选取时设为 true
                "required": [
                    {
                        "name": "黍",
                        "skill": 1
                    }
                ],
                "optional": [
                    {
                        "name": "年",
                        "skill": 2
                    },
                    {
                        "name": "夕",
                        "skill": 2
                    },
                    {
                        "name": "令",
                        "skill": 2
                    },
                    {
                        "name": "重岳",
                        "skill": 2
                    },
                    {
                        "name": "余",
                        "skill": 2
                    },
                    {
                        "name": "望",
                        "skill": 2
                    }
                ]
            }
        ]
    },
    "drops": [
        // 战斗开始时和战斗中途，招募干员、获取装备优先级
        "空弦",
        "能天使", // 支持干员名、职业名
        "先锋", // 职业名中英文均可
        "Support",
        "无需增调干员", // 不招人
        "重整导能组件", // 支持装备名，全写一起.jpg
        "反制导能组件",
        "战备激活阀", // 关卡中途的可选装备，也放这里
        "改派发讯器"
    ],
    "blacklist": [
        // 黑名单，可选。在 drops 里不会选这些人，编队时也不会选为工具人。
        // 支持干员名、职业名（如 Pioneer / 先锋 / Special / 特种）以及子职业分支名（各语言本地化名称如 处决者 / Executor / 執行者，或英文 subProfessionId 如 executor / stalker / lord / bearer）
        // 若黑名单中的干员名、职业名或子职业名与工具人优先级重合，黑名单优先生效，可在子职业优先级中用于排除特定干员（如黑名单写 ｢桃金娘｣ 可排除子职业 ｢执旗手｣ 中的桃金娘）
        "夜半",
        "梅尔",
        "处决者",
        "狙击"
    ],
    "stages": [
        {
            "stage_name": "蜂拥而上", // 单层关卡名，必选
            // 支持 name, stageId, levelId，推荐 stageId 或 levelId
            // 请勿使用 code（例如 LT-1），因为会和其他保全关卡冲突
            "strategies": [
                // 必选
                // 每次检查都会从头自上而下依次进行，并跳过执行完毕的策略
                // 若当前策略的工具人已经部署完毕
                //     若没有 core，则认为此策略执行完毕
                //     若有 core 且可以部署，则部署 core 并认为策略执行完毕
                //     若有 core 正在转费用，则等待并跳过后续策略
                // 若当前策略的工具人还未部署完毕
                //     若部署区没有所需工具人，则检查下一条策略
                //     若部署区存在所需工具人
                //         若没有能立即部署的，则等待
                //         若存在能立即部署的，则优先部署费用少的
                // 对于同一格的策略，
                //     若没有 core，则允许在待部署区没有所需工具人时（不论费用是否转好），允许继续检查同一格后续策略
                //     若有 core，则没有执行完毕时忽略同一格后续策略
                // 同一格可以写多个干员 core，非最靠后的干员 core 在其策略执行完毕后等效过牌（不计入工具人）
                {
                    "core": "棘刺",
                    "tool_men": {
                        "Pioneer": 1, // 中英文均可
                        "Warrior": 1,
                        "Medic": 1
                    },
                    "location": [
                        10,
                        1
                    ],
                    "direction": "Left"
                },
                {
                    "core": "泥岩",
                    "tool_men": {
                        "Pioneer": 1,
                        "Warrior": 1,
                        "Medic": 1
                    },
                    "location": [
                        2,
                        8
                    ],
                    "direction": "Left"
                },
                {
                    // 不填写 core，可以用于部署辅助过牌的之类的
                    "tool_men": {
                        "Support": 100
                    },
                    "location": [
                        2,
                        8
                    ],
                    "direction": "Left"
                }
            ],
            "draw_as_possible": true, // “调配干员”按钮，是否好了就用，必选
            "ranged_on_ground": false, // 地图机制允许高台干员部署在地面，可选；显式 false 严格拦截，未填写时常规部署位干员若未拆分该职业目标地形配额则在无严格匹配候选时告警放行
            "actions": [
                // 可选
                // 基本复用抄作业的逻辑，可参考 protocol/copilot-schema.md
                // 符合 action 的条件就执行 action，否则执行上面的 strategies 的逻辑
                {
                    "type": "调配干员" // 新 type，“调配干员” 按钮，点一下，在 "draw_as_possible" 为 true 时无效
                },
                {
                    "type": "CheckIfStartOver", // 新 type，检查干员在不在，不在就退出重开
                    "name": "棘刺"
                },
                {
                    "name": "桃金娘",
                    "location": [
                        4,
                        5
                    ],
                    "direction": "左"
                },
                {
                    "kills": 10,
                    "type": "撤退",
                    "name": "桃金娘"
                }
            ],
            "retry_times": 3 // 战斗失败重试次数，可选，默认为 0，超过了直接放弃整局
        },
        {
            "stage_name": "见者有份"
            // ...
        }
        // 写几关打几关，比如只写到了 4，则打完 4 自动重开
    ]
}
```

## 示例文件

<https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/copilot/>
