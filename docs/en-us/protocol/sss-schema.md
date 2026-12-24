---
order: 7
icon: game-icons:prisoner
---

# Stationary Security Service Schema

::: tip  
Please note that JSON files do not support comments. The comments in this document are for demonstration purposes only. Do not copy them directly into your JSON files.  
:::

```json
{
    "type": "SSS", // Protocol type, SSS indicates Stationary Security Service, required, cannot be modified
    "stage_name": "多索雷斯在建地块", // Map name, required ("多索雷斯在建地块" = "Dossoles Under Construction")
    "minimum_required": "v4.9.0", // Minimum required MAA version, required
    "doc": {
        // Description, optional
        "title": "低练度高成功率作业", // ("低练度高成功率作业" = "Low-investment high-success rate operation")
        "title_color": "dark",
        "details": "对练度要求很低balabala……", // Recommend adding your name (author), reference video links, etc. here ("对练度要求很低balabala……" = "Very low level requirements etc...")
        "details_color": "dark"
    },
    "buff": "自适应补给元件", // Starting navigation element selection, optional ("自适应补给元件" = "Adaptive Supply Component")
    "equipment": [
        // Starting equipment selection, read horizontally, optional
        "A",
        "A",
        "A",
        "A",
        "B",
        "B",
        "B",
        "B"
    ],
    "strategy": "优选策略", // Or "自由策略" ("Free strategy"), optional
    "opers": [
        // Specified core operators; requirements are checked during auto-formation, optional
        {
            "name": "棘刺", // ("棘刺" = "Thorns")
            "skill": 3,
            "skill_usage": 1
        }
    ],
    "groups": [
        // Operator groups, optional, used the same way as groups in the copilot protocol; the name in actions can be a group name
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
        // Remaining required tool operators by profession, selected automatically by profession, required
        // Picks operators at Elite 1 Level 55+ or any Elite 2 operator in default list order (level descending);
        // stops selecting that profession after encountering 3 consecutive operators below Elite 1 Level 55
        // When given an integer, uses the profession's default position: Pioneer/Warrior/Tank/Special select ground only by default, Sniper/Caster/Medic/Support select high ground only by default
        "Pioneer": 10,
        "近卫": 2, // Both Chinese and English supported ("近卫" = "Guard")
        "Medic": 2,
        // You can also nest an object under a profession to specify ground, high-ground, and position-agnostic counts separately (ground/high/any; Chinese 地面/高台/任意 also accepted)
        // any does not distinguish ground from high ground; it is useful on maps where ranged operators can be deployed on the ground (ranged_on_ground is true)
        // When picking operators, ground/high quotas matching the operator's position are consumed first; any is used only after those are exhausted. Specifying a position that no operator of that profession supports (e.g. ground for Sniper) fails config parsing
        "Special": {
            "ground": 1,
            "high": 2,
            "any": 1
        }
    },
    "tool_men_priority": {
        // Tool operator priority, optional
        // Specifies preferred tool operators and their skills by profession (1/2/3; omitted means the game default skill);
        // tool operator modules always use the default
        // Sub-professions can also be written below the specified operators (e.g. { "name": "执旗手" }), to set the priority for selecting tool operators other than the specified ones
        // Sub-profession entries cannot specify a skill and always use the game default skill
        // Priority operators and sub-professions are also subject to the blacklist: if an operator name, profession name, or sub-profession name in the blacklist overlaps with tool_men_priority, the blacklist takes precedence and blacklisted operators will not be selected as tool operators
        // For example, if the blacklist contains 桃金娘 and the priority contains sub-profession 执旗手, other 执旗手 operators excluding 桃金娘 will be preferred
        // If a priority operator is missing, under-leveled, or cannot use the specified skill, skip it and fall back to other eligible non-blacklisted operators; formation fails only if there are still not enough eligible tool operators
        "Pioneer": [
            {
                "name": "桃金娘",
                "skill": 1
            },
            {
                "name": "执旗手"
            }
        ],
        // Operator combo priority, optional, evaluated before per-profession priorities
        // Each combo has name, count, ordered (optional, default false), required, optional: all required operators must be available
        // When ordered is false (default), optional order is not enforced: core members are counted first and remaining slots are filled by descending investment until count members are reached; when ordered is true, optional operators are strictly picked in top-to-bottom order
        // Combo members can come from tool operator candidates or operators already in the core formation (core operators count toward the combo directly without consuming tool operator quota)
        // Combo members selected as tool operators are also subject to the blacklist; the whole combo must fit within tool_men profession quotas and tool operator level requirements, otherwise the combo is skipped and normal selection continues
        "combos": [
            {
                "name": "天有四时",
                "count": 4,
                "ordered": false, // Optional, default false; set to true to strictly follow the optional list order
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
        // Priority for operator recruitment and conductive component selection between battles
        // Operator selection screen (Choose an Operator): only entries above ｢无需增调干员｣ are used, matched by operator name, class name, or sub-profession branch name; falls back to ｢无需增调干员｣ when nothing matches
        // Conductive component selection screen: entries below are used as equipment names to match; falls back to the first candidate when nothing matches
        "空弦", // ("空弦" = "Archetto")
        "能天使", // Supports operator names, class names, and sub-profession branch names ("能天使" = "Exusiai")
        "先锋", // Class names in Chinese or English ("先锋" = "Vanguard")
        "Support",
        "处决者", // Sub-profession branch names in any localized name or English subProfessionId ("处决者" = "Executor")
        "无需增调干员", // Don't recruit anyone ("无需增调干员" = "No recruitment needed"); entries above are for operator recruitment, entries below are for conductive component selection
        "重整导能组件", // Supports equipment names ("重整导能组件" = "Reorganization Navigation Component")
        "反制导能组件" // ("反制导能组件" = "Counter Navigation Component")
    ],
    "blacklist": [
        // Blacklist, optional. These won't be selected in drops or as tool operators during formation.
        // Supports operator names, profession names (e.g., Pioneer / 先锋 / Special / 特种), and sub-profession branch names (localized names such as 处决者 / Executor / 執行者, or English subProfessionId such as executor / stalker / lord / bearer)
        // If operator names, profession names, or sub-profession names in the blacklist overlap with tool_men_priority, the blacklist takes precedence; this can be used to exclude specific operators from a sub-profession priority (e.g., blacklisting 桃金娘 excludes 桃金娘 from sub-profession 执旗手)
        "夜半", // ("夜半" = "Nightingale")
        "梅尔", // ("梅尔" = "Mayer")
        "处决者",
        "狙击"
    ],
    "stages": [
        {
            "stage_name": "蜂拥而上", // Single stage name, required ("蜂拥而上" = "Swarming Advance")
            // Supports name, stageId, levelId; recommend stageId or levelId
            // Don't use code (e.g., LT-1) as it conflicts with other SSS stages
            "strategies": [
                // Required
                // Each check processes from top to bottom in sequence, skipping completed strategies
                // If current strategy's tool operators are fully deployed:
                //     If no core, consider strategy complete
                //     If core exists and can be deployed, deploy core and consider strategy complete
                //     If core is converting DP, wait and skip subsequent strategies
                // If current strategy's tool operators aren't fully deployed:
                //     If deployment area has no required tool operators, check next strategy
                //     If deployment area has required tool operators:
                //         If none can be deployed immediately, wait
                //         If some can be deployed immediately, prioritize lower cost ones
                // For strategies at same location:
                //     If no core, allows checking subsequent strategies at same location when needed tool operators unavailable
                //     If core exists, ignores subsequent strategies at same location until current one completes
                // Multiple core operators can be written for same location; non-last core operators act as passthrough after strategy completes
                {
                    "core": "棘刺", // ("棘刺" = "Thorns")
                    "tool_men": {
                        "Pioneer": 1, // Both Chinese and English supported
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
                    "core": "泥岩", // ("泥岩" = "Mudrock")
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
                    // No core field, can be used to deploy auxiliary passthrough operators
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
            "draw_as_possible": true, // "Deploy Operator" button, whether to use when ready, required
            "ranged_on_ground": false, // Map mechanic allows ranged operators to be deployed on ground tiles, optional; explicit false strictly blocks, omitted falls back with a warning to usual-location operators when no strict match exists and the profession does not split quota for the target tile type
            "actions": [
                // Optional
                // Reuses copywriting logic, refer to protocol/copilot-schema.md
                // Executes action when conditions met, otherwise executes strategies logic above
                {
                    "type": "调配干员" // New type, "Deploy Operator" button, clicks once, ineffective when "draw_as_possible" is true ("调配干员" = "Deploy Operator")
                },
                {
                    "type": "CheckIfStartOver", // New type, checks if operator is present, exits and restarts if not
                    "name": "棘刺" // ("棘刺" = "Thorns")
                },
                {
                    "name": "桃金娘", // ("桃金娘" = "Myrtle")
                    "location": [
                        4,
                        5
                    ],
                    "direction": "左" // ("左" = "Left")
                },
                {
                    "kills": 10,
                    "type": "撤退", // ("撤退" = "Retreat")
                    "name": "桃金娘" // ("桃金娘" = "Myrtle")
                }
            ],
            "retry_times": 3 // Battle failure retry count, optional, default is 0, abandons entire run if exceeded
        },
        {
            "stage_name": "见者有份" // ("见者有份" = "Share the Spoils")
            // ...
        }
        // Write as many stages as you want to play, e.g., if only up to stage 4 is written, automatically restarts after completing stage 4
    ]
}
```

## Example Files

<https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/copilot/>
