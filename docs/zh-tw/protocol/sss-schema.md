---
order: 7
icon: game-icons:prisoner
---

# 保全派駐協定

::: tip  
請注意，json 檔案不支援註解。文件中的註解僅供說明參考，請勿直接複製使用。  
:::

```json
{
    "type": "SSS", // 協定類型，SSS 表示保全派駐，必填，不可修改
    "stage_name": "多索雷斯在建地塊", // 保全派駐地圖名稱，必填
    "minimum_required": "v4.9.0", // 最低要求 MAA 版本號，必填
    "doc": {
        // 描述，選填
        "title": "低練度高成功率作業",
        "title_color": "dark",
        "details": "對練度要求很低之類的……", // 建議在這裡寫上您的名字！（作者名稱）、參考的影片攻略連結等
        "details_color": "dark"
    },
    "buff": "自適應補給元件", // 開局導能元件選擇，選填
    "equipment": [
        // 開局裝備選擇，橫著數，選填
        "A",
        "A",
        "A",
        "A",
        "B",
        "B",
        "B",
        "B"
    ],
    "strategy": "优选策略", // 或者 "自由策略"，選填（JSON 取值請使用簡體中文）
    "opers": [
        // 指定核心幹員，自動編隊時按 requirements 校驗練度，選填
        {
            "name": "棘刺",
            "skill": 3,
            "skill_usage": 1
        }
    ],
    "groups": [
        // 幹員編組，選填，用法同 copilot 協議中的 groups，actions 中的 name 可以填編組名
        {
            "name": "地面阻擋",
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
        // 剩餘所需各職業工具人數量，自動編隊時按職業選取，必選
        // 按列表預設順序（等級從高到低）選擇精一 55 級以上或精二任意等級的幹員，連續遇到 3 名低於精一 55 級的幹員時停止該職業選取
        // 寫整數時按該職業預設位置選取：先鋒/近衛/重裝/特種預設只選地面，狙擊/術師/醫療/輔助預設只選高台
        "Pioneer": 10,
        "近卫": 2, // 支援簡體中文與英文
        "Medic": 2,
        // 也可以按職業內嵌套物件分別指定地面、高台與不限位置的數量（ground/high/any，也相容 地面/高台/任意）
        // any 不區分地面與高台，在允許高台幹員部署在地面的地圖（ranged_on_ground 為 true）下可用於補充任意位置的工具人
        // 選人時優先消耗與幹員位置匹配的 ground/high 名額，用盡後才消耗 any 名額；若該職業在遊戲內不存在對應部署位幹員（如狙擊寫 ground），解析會報錯
        "Special": {
            "ground": 1,
            "high": 2,
            "any": 1
        }
    },
    "tool_men_priority": {
        // 工具人優先級，選填
        // 按職業指定優先編入的工具人及其技能（1/2/3，不填則使用遊戲預設技能）；工具人模組固定使用預設
        // 也可以在指定幹員下面寫子職業（如 { "name": "执旗手" }），用於決定指定幹員之外的工具人選擇優先級
        // 子職業條目不能指定技能，固定使用遊戲預設技能
        // 優先級幹員和子職業同樣受黑名單限制：黑名單中的幹員名稱、職業名稱或子職業名稱與工具人優先級重合時黑名單優先生效，命中黑名單的幹員不會被選為工具人
        // 例如黑名單寫 ｢桃金娘｣、優先級寫子職業 ｢執旗手｣ 時，會優先選擇除桃金娘以外的執旗手
        // 若優先級幹員不存在、練度不足或無法選擇指定技能，則跳過該幹員並回退選擇其他符合條件的非黑名單幹員；若可用工具人仍不足則編隊失敗
        "Pioneer": [
            {
                "name": "桃金娘",
                "skill": 1
            },
            {
                "name": "执旗手"
            }
        ],
        // 幹員組合優先級，選填，優先於按職業優先級選人
        // 每個組合由 name、count、ordered（選填，預設 false）、required、optional 組成；required 中的幹員必須全部滿足
        // ordered 為 false（預設）時，optional 不限順序，優先計入已在核心中的成員，其餘按練度由高到低補足到 count 人；ordered 為 true 時，optional 嚴格按從上到下書寫順序補足到 count 人
        // 組合成員可來自待選工具人或已在核心幹員中的幹員（核心幹員直接計入組合人數，不佔用工具人名額）
        // 組合成員作為工具人時同樣受黑名單限制；組合整體必須滿足 tool_men 的各職業數量限制與工具人練度限制，否則跳過該組合，回退正常選人
        "combos": [
            {
                "name": "天有四时",
                "count": 4,
                "ordered": false, // 選填，預設 false；需嚴格按 optional 書寫順序選取時設為 true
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
        // 戰鬥開始時和戰鬥中途，招募幹員、獲取裝備優先級
        "空弦",
        "能天使", // 支援幹員名稱、職業名稱
        "先锋", // 職業名稱支援簡體中文與英文
        "Support",
        "無需增調幹員", // 不招人
        "重整導能組件", // 支援裝備名稱
        "反制導能組件",
        "戰備激活閥", // 關卡中途的可選裝備，也放這裡
        "改派發訊器"
    ],
    "blacklist": [
        // 黑名單，選填。在 drops 裡不會選這些人，編隊時也不會選為工具人
        // 支援幹員名稱、職業名稱（如 Pioneer / 先锋 / Special / 特种）以及子職業分支名稱（各語言本地化名稱如 處決者 / Executor / 執行者，或英文 subProfessionId 如 executor / stalker / lord / bearer）
        // 若黑名單中的幹員名稱、職業名稱或子職業名稱與工具人優先級重合，黑名單優先生效，可在子職業優先級中用於排除特定幹員（如黑名單寫 ｢桃金娘｣ 可排除子職業 ｢執旗手｣ 中的桃金娘）
        "夜半",
        "梅尔",
        "处决者",
        "狙击"
    ],
    "stages": [
        {
            "stage_name": "蜂擁而上", // 單層關卡名稱，必填
            // 支援 name, stageId, levelId，推薦 stageId 或 levelId
            // 請勿使用 code（例如 LT-1），因為會與其他保全關卡衝突
            "strategies": [
                // 必填
                // 每次檢查都會從頭自上而下依次進行，並跳過執行完畢的策略
                // 若當前策略的工具人已經部署完畢
                //      若沒有 core，則認為此策略執行完畢
                //      若有 core 且可以部署，則部署 core 並認為策略執行完畢
                //      若有 core 正在轉費用，則等待並跳過後續策略
                // 若當前策略的工具人還未部署完畢
                //      若部署區沒有所需工具人，則檢查下一條策略
                //      若部署區存在所需工具人
                //          若沒有能立即部署的，則等待
                //          若存在能立即部署的，則優先部署費用少的
                // 對於同一格的策略：
                //      若沒有 core，則允許在待部署區沒有所需工具人時（不論費用是否轉好），繼續檢查同一格後續策略
                //      若有 core，則未執行完畢時忽略同一格後續策略
                // 同一格可以寫多個幹員 core，非最靠後的幹員 core 在其策略執行完畢後等效過牌（不計入工具人）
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
            "draw_as_possible": true, // ｢調配幹員｣ 按鈕，是否好了就用，必選
            "ranged_on_ground": false, // 地圖機制允許高台幹員部署在地面，選填；顯式 false 嚴格攔截，未填寫時常規部署位幹員若未拆分該職業目標地形配額則在無嚴格匹配候選時告警放行
            "actions": [
                // 選填
                // 基本複用抄作業的邏輯，可參考 protocol/copilot-schema.md
                // 符合 action 的條件就執行 action，否則執行上面的 strategies 邏輯
                {
                    "type": "調配幹員" // 新 type， ｢調配幹員｣ 按鈕，點一下，在 "draw_as_possible" 為 true 時無效
                },
                {
                    "type": "CheckIfStartOver", // 新 type，檢查幹員在不在，不在就結束重開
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
            "retry_times": 3 // 戰鬥失敗重試次數，選填，預設為 0，超過次數直接放棄整局
        },
        {
            "stage_name": "見者有份"
            // ...
        }
        // 寫幾關打幾關，例如只寫到第 4 關，則打完 4 關自動重開
    ]
}
```

## 範例檔案

<https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/resource/copilot/>
