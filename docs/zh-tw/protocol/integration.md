---
order: 1
icon: bxs:book
---

# 整合文件

## 介面介紹

### `AsstAppendTask`

#### 介面原型

```cpp
AsstTaskId ASSTAPI AsstAppendTask(AsstHandle handle, const char* type, const char* params);
```

#### 介面說明

新增任務。

#### 回傳值

- `AsstTaskId`  
  若新增成功，回傳該任務 ID，可用於後續設定任務參數；  
  若新增失敗，回傳 0。

#### 參數說明

:::: field-group  
::: field handle  
@type AsstHandle  
@required  
執行個體控制代碼 (Handle)  
:::  
::: field type  
@type const char*  
@required  
任務類型  
:::  
::: field params  
@type const char*  
@required  
任務參數，json String  
:::  
::::

##### 任務類型一覽

- `StartUp`  
  開始喚醒

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field client_type  
@type string  
@required  
用戶端版本。
<br>
選項：`Official` | `Bilibili` | `txwy` | `YoStarEN` | `YoStarJP` | `YoStarKR`  
:::  
::: field start_game_enabled  
@type boolean  
@default false  
@optional  
是否自動啟動用戶端。  
:::  
::: field account_name  
@type string  
@optional  
切換帳號，預設不切換。
<br>
僅支援切換至已登入的帳號。依據登入名稱進行搜尋，請確保輸入內容在所有帳號中具有唯一性。
<br>
官服：`123****4567`，可輸入 `123****4567`、`4567`、`123`、`3****4567`
<br>
B 服：`張三`，可輸入 `張三`、`張`、`三`
<br>
繁中服：帳號為 Email，如 `ab****01@gmail.com`，建議填不含星號的明文片段，如 `01@gmail`  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "client_type": "Official",
   "start_game_enabled": true,
   "account_name": "123****4567"
}
```

</details>

- `CloseDown`  
  關閉遊戲

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field client_type  
@type string  
@required  
用戶端版本，若留空則不執行。
<br>
選項：`Official` | `Bilibili` | `txwy` | `YoStarEN` | `YoStarJP` | `YoStarKR`  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "client_type": "Official"
}
```

</details>

- `Fight`  
  理智作戰

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field stage  
@type string  
@optional  
關卡名稱。預設為空，將辨識 `目前/上次` 關卡。不支援在執行中更改設定。  
目前支援導航的關卡包含：

- **全部主線關卡**：可在關卡末尾新增 `-NORMAL` 或 `-HARD` 切換難度：10-14 章對應標準/磨難，15 章及以後對應常規/險地。
- **資源收集**：
  - 常規資源關卡（龍門幣 `CE-1`–`CE-6`、作戰記錄 `LS-1`–`LS-6`、技能書 `CA-1`–`CA-5`、採購憑證 `AP-1`–`AP-5`、碳本 `SK-1`–`SK-5`）：輸入具體編號（如 `CE-5`、`AP-4`）將精確刷取該關；僅輸入無編號前綴（`CE`、`LS`、`CA`、`AP`、`SK`）會自動尋找開放且可代理的最高關卡。
  - 晶片關卡：支援所有關卡，必須輸入完整編號，例如`PR-A-1`。
- **剿滅作戰**：支援以下傳入值（必須使用對應的 Value）：
  - 當期剿滅：`Annihilation`
  - 切爾諾伯格：`Chernobog@Annihilation`
  - 龍門外環：`LungmenOutskirts@Annihilation`
  - 龍門市區：`LungmenDowntown@Annihilation`
- **別傳**：支援 `OF-1` / `OF-F3`。
- **當期 SideStory 活動**：支援全部普通關（第一期關卡）。可存取 [API](https://api.maa.plus/MaaAssistantArknights/api/gui/StageActivityV2.json) 查看當期活動與推薦關卡列表。新活動若未隨本體發版，需額外載入 [tasks.json](https://api.maa.plus/MaaAssistantArknights/api/resource/tasks.json) 中的活動入口導航。
- **復刻 SideStory 活動**：輸入 `SSReopen-<關卡前綴>` ，可一次性刷完該活動的全部普通關，如 `SSReopen-IC`。

:::  
::: field medicine  
@type number  
@default 0  
@optional  
理智藥最大使用量。  
:::  
::: field medicine_expire_days  
@type number  
@default 0  
@optional  
使用過期時間在指定天數內的理智藥，0 表示不使用過期理智藥。  
:::  
::: field expiring_medicine  
@type number  
@default 0  
@optional  
@deprecated  
已棄用，自 v6.8.0 起請使用 `medicine_expire_days` 代替。  
:::  
::: field stone  
@type number  
@default 0  
@optional  
碎石最大數量。  
:::  
::: field times  
@type number  
@default 2147483647  
@optional  
戰鬥次數。  
:::  
::: field series  
@type number  
@default 1  
@optional  
代理倍率，`-1` ~ `10`。
<br>
`-1`：停用自動切換代理倍率。
<br>
`0`：自動切換為當前可用的最大代理倍率（若理智不足以進行最大倍率，則選擇最低可用倍率）。
<br>
`1` ~ `10`：指定固定的代理倍率。
<br>
::: info 伺服器差異  
輸入驗證取決於資源是否存在 `FightSeries-OldMethodFlag`：
<br>

- 新列表（國服 2026/8/1 後主資源，無該 flag）：接受 `-1~10`
- 舊列表（僅繁中服資源仍帶該 flag）：僅接受 `-1~6`，更大值會被拒絕

日服、美服與韓服已於 2026/12/17 的資源更新中改用新列表，上限變為 10。Windows GUI 的代理倍率下拉目前固定提供到 10；繁中服若手動選擇 7~10，任務下發時會被 Core 拒絕。  
:::  
::: field drops  
@type object  
@optional  
指定物品掉落數量，預設不指定。key 為 `item_id`，value 為數量。key 可參考 `resource/item_index.json` 檔案。
<br>
例如：`{ "30011": 10, "30062": 5 }`
<br>
上述所有條件（次數、掉落等）均為 ｢或｣ 的關係，任一條件達成即停止任務。  
:::  
::: field report_to_penguin  
@type boolean  
@default false  
@optional  
是否回報企鵝物流  
:::  
::: field penguin_id  
@type string  
@optional  
企鵝物流回報 ID，預設為空。僅在 `report_to_penguin` 為 `true` 時有效。  
:::  
::: field report_to_yituliu  
@type boolean  
@default false  
@optional  
是否回報一圖流。  
:::  
::: field yituliu_id  
@type string  
@optional  
一圖流回報 ID，預設為空。僅在 `report_to_yituliu` 為 `true` 時有效。  
:::  
::: field server  
@type string  
@default CN  
@optional  
遊戲伺服器，會影響掉落物辨識及數據上傳。
<br>
選項：`CN` | `US` | `JP` | `KR`  
:::  
::: field client_type  
@type string  
@optional  
用戶端版本，預設為空。用於遊戲崩潰後自動重啟並接續任務；若為空則不啟用自動重啟功能。
<br>
選項：`Official` | `Bilibili` | `txwy` | `YoStarEN` | `YoStarJP` | `YoStarKR`  
:::  
::: field DrGrandet  
@type boolean  
@default false  
@optional  
博朗台模式（節省理智碎石模式），僅在產生碎石需求時才起作用。
<br>
在碎石確認介面等待，直到目前理智自動恢復 1 點後，再立刻執行碎石回復，以避免浪費自然恢復。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "stage": "1-7",
   "medicine": 1,
   "medicine_expire_days": 2,
   "stone": 0,
   "times": 10,
   "series": 0,
   "drops": {
      "30011": 10
   },
   "report_to_penguin": true,
   "penguin_id": "123456",
   "report_to_yituliu": true,
   "yituliu_id": "123456",
   "server": "CN",
   "client_type": "Official",
   "DrGrandet": false
}
```

</details>

- `Recruit`  
  公開招募

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field refresh  
@type boolean  
@default false  
@optional  
是否刷新三星 Tags。  
:::  
::: field select  
@type array<number>  
@required  
會被自動點選的 Tag 等級。  
:::  
::: field confirm  
@type array<number>  
@required  
會被自動點選確認的 Tag 等級。若只想計算結果而不實際招募，請設定為空陣列。  
:::  
::: field level3_recruitment_permit_reserve  
@type number  
@default 0  
@optional  
自動確認 3 星時保留的招聘許可數量。目前許可數量小於等於此值時會跳過 3 星招募，4 星以上不受影響；設為 `0` 時停用。啟用後若數量辨識失敗，也會跳過目前的 3 星招募，以避免誤用保留的許可。  
:::  
::: field first_tags  
@type array<string>  
@optional  
首選 Tags，僅在 Tag 等級為 3 時有效，預設為空。
<br>
當 Tag 等級為 3 時，會盡可能多選擇此處設定的 Tags（若有出現），且為強制選擇，會忽略所有 "讓 3 星 Tag 不被選擇" 的設定。  
:::  
::: field extra_tags_mode  
@type number  
@default 0  
@optional  
選擇更多的 Tags。
<br>
`0`：預設行為。
<br>
`1`：選滿 3 個 Tags，即使可能產生衝突。
<br>
`2`：儘可能同時選擇更多高星標籤組合，即使可能產生衝突。  
:::  
::: field oper_priority_mode  
@type number  
@default 0  
@optional  
優先選擇能招到未擁有/未滿潛幹員的 Tag 組合，需要同時提供 `operbox_data_path`。自動刷新、確認、招聘許可保留與招募時長仍以依星級排序的最佳組合為準。
<br>
`0` - 不啟用
<br>
`1` - 保持目前星級：只在與最高保底星級相同的組合中挑選（小車視為 3★ 檔）
<br>
`2` - 直接優先：可以放棄更高星的組合，但不會放棄資深/高級資深幹員 Tag 與 5★ 以上保底
<br>
挑出的組合只選它本身的 Tag，不受 `extra_tags_mode` 影響；挑出 3★ 檔組合時，即使 `select` 不含 3 也會選擇 Tag（與 `first_tags` 相同）。只有 3★ 組合且命中 `first_tags` 時以 `first_tags` 為準；`preserve_tags` 優先於本選項。  
:::  
::: field oper_priority_allow_low_star  
@type boolean  
@default false  
@optional  
`oper_priority_mode` 非 0 時，是否允許為未擁有/未滿潛的 1★ 支援機械（小車）與 2★ 幹員挑選組合（2★ 只在沒有 4★ 以上保底的組合中考慮）。為此挑出的組合不會被自動刷新，即使 `select` 不含對應星級也會選擇 Tag，招募時長縮短為：小車 3:50，2★ 不超過 7:30。為 `false` 時不會主動招募小車與 2★ 幹員。  
:::  
::: field oper_priority_low_star_confirm  
@type boolean  
@default false  
@optional  
`oper_priority_allow_low_star` 為 `true` 時，為小車/2★ 幹員挑出的組合是否自動確認招募，不受 `confirm` 中 3★、4★ 設定影響。為 `false` 時跳過並保留該欄位（不刷新）。`level3_recruitment_permit_reserve` 同樣適用。  
:::  
::: field operbox_data_path  
@type string  
@optional  
幹員辨識資料檔案路徑（格式同幹員辨識回呼中的 `own_opers`，需包含 `id`、`potential`，可選 `own`）。僅在 `oper_priority_mode` 非 0 時使用。已擁有清單為空時視為所有幹員皆未擁有；檔案不存在、不是一般檔案、超過 16 MiB、無法解析或格式錯誤（任一條目缺少有效的 `id`、`potential` 不是 1~6 的整數或 `own` 不是布林值）時該功能本次不生效，其餘公招邏輯照常執行。任務執行中更新本組參數不會生效，下次執行該任務時生效。  
:::  
::: field times  
@type number  
@default 0  
@optional  
招募總次數。若僅需公招計算，請設定為 0。  
:::  
::: field set_time  
@type boolean  
@default true  
@optional  
是否設定招募時限。僅在 `times` 為 0 時才套用。  
:::  
::: field expedite  
@type boolean  
@default false  
@optional  
是否使用加急許可。  
:::  
::: field expedite_times  
@type number  
@optional  
加急次數，僅在 `expedite` 為 `true` 時有效。當前版本已不生效，加急不受次數限制，直至 `times` 達到上限。  
:::  
::: field skip_robot  
@type boolean  
@default true  
@optional  
已棄用，僅用於相容舊參數。
<br>
當未提供 `preserve_tags` 且其值為 `true` 時，會在辨識到 `支援机械` 時跳過；`元素` 不再視為舊版 1 星 Tag。  
:::  
::: field preserve_tags  
@type array<string>  
@optional  
需要保留並跳過目前公招欄位的 Tag 名稱清單。預設為空。
<br>
當辨識到任一指定 Tag 時，MAA 會保留該欄位並跳過本次招募。  
:::  
::: field recruitment_time  
@type object  
@optional  
Tag 等級（大於等於 3）對應的期望招募時限（單位：分鐘）。預設皆為 540 分鐘（即 09:00:00）。
<br>
範例：`{ "3": 540, "4": 540 }`  
:::  
::: field report_to_penguin  
@type boolean  
@default false  
@optional  
是否回報企鵝物流。  
:::  
::: field penguin_id  
@type string  
@optional  
企鵝物流回報 ID，預設為空。僅在 `report_to_penguin` 為 `true` 時有效。  
:::  
::: field report_to_yituliu  
@type boolean  
@default false  
@optional  
是否回報一圖流數據。  
:::  
::: field yituliu_id  
@type string  
@optional  
一圖流回報 ID，預設為空。僅在 `report_to_yituliu` 為 `true` 時有效。  
:::  
::: field server  
@type string  
@default CN  
@optional  
遊戲伺服器，會影響數據上傳。
<br>
選項：`CN` | `US` | `JP` | `KR`  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "refresh": true,
   "select": [5, 4],
   "confirm": [4, 3],
   "level3_recruitment_permit_reserve": 8,
   "first_tags": ["高级资深干员"],
   "extra_tags_mode": 1,
   "times": 4,
   "set_time": true,
   "expedite": false,
   "expedite_times": 0,
   "preserve_tags": ["支援机械"],
   "recruitment_time": {
      "3": 540,
      "4": 540
   },
   "report_to_penguin": false,
   "penguin_id": "123456",
   "report_to_yituliu": false,
   "yituliu_id": "123456",
   "server": "CN"
}
```

</details>

- `Infrast`  
  基建換班

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field mode  
@type number  
@default 0  
@optional  
換班工作模式。
<br>
`0` - `Default`：預設換班模式，自動計算效率較高的設施內及跨設施幹員組合。
<br>
`10000` - `Custom`：自訂換班模式，讀取使用者配置，可參閱 [基建排班協定](./base-scheduling-schema.md)。
<br>
`20000` - `Rotation`：一鍵輪換模式，會跳過控制中樞、發電站、宿舍、辦公室以及回收站；其餘設施不進行換班，但保留基本操作（如使用無人機、會客室邏輯）。  
:::  
::: field facility  
@type array<string>  
@required  
要換班的設施。不支援在執行中更改設定。
<br>
`mode = 0` 時該陣列為啟用集合，順序與重複項不參與調度（換班順序由演算法統一安排）；`mode = 10000` / `20000` 時按陣列順序執行。
<br>
設施名稱：`Mfg` | `Trade` | `Power` | `Control` | `Reception` | `Office` | `Recycle` | `Dorm` | `Processing` | `Training` | `AssistantChange`  
:::  
::: field drones  
@type string  
@default \_NotUse  
@optional  
無人機用途。當 `mode = 10000` 時，此欄位無效。
<br>
選項：`_NotUse` | `Money` | `SyntheticJade` | `CombatRecord` | `PureGold` | `OriginStone` | `Chip`  
:::  
::: field threshold  
@type number  
@default 0.3  
@optional  
工作心情門檻值，取值範圍 [0, 1.0]。
<br>
`mode = 10000` 時，此欄位僅針對 "autofill" 起作用。
<br>
`mode = 20000` 時，此欄位無效。  
:::  
::: field replenish  
@type boolean  
@default false  
@optional  
貿易站 ｢源石碎片｣ 是否自動補貨。  
:::  
::: field dorm_notstationed_enabled  
@type boolean  
@default false  
@optional  
是否啟用宿舍 ｢未進駐｣ 選項。  
:::  
::: field dorm_trust_enabled  
@type boolean  
@default false  
@optional  
是否將宿舍剩餘位置填入信賴值未滿的幹員。  
:::  
::: field fiammetta_targets  
@type array<string>  
@default ["清流", "可露希尔", "但书"]  
@optional  
菲亞梅塔恢復目標名單，換班開始時會將名單中當前心情最低的幹員與菲亞梅塔一同進駐宿舍互換心情。僅 `mode = 0` 且 `fiammetta_recovery_enabled` 為 true 時生效。
<br>
選項：`清流` | `可露希尔` | `但书` | `巫恋` | `龙舌兰` | `歌蕾蒂娅` | `琴柳` | `承曦格雷伊` | `温蒂` | `槐琥` | `至简` | `旅骨`（不在選項內或重複的條目會被忽略）  
:::  
::: field fiammetta_recovery_enabled  
@type boolean  
@default false  
@optional  
是否在換班開始時使用菲亞梅塔為恢復目標恢復心情；關閉時換班將跳過宿舍準備步驟。僅 `mode = 0` 時生效。  
:::  
::: field use_pinus_sylvestris  
@type boolean  
@default false  
@optional  
是否啟用 ｢紅松騎士團｣ 跨設施組合。僅 `mode = 0` 時生效。  
:::  
::: field use_perception_information  
@type boolean  
@default false  
@optional  
是否啟用 ｢感知資訊｣ 跨設施組合，優先度高於 ｢人間煙火｣。僅 `mode = 0` 時生效。  
:::  
::: field use_worldly_plight  
@type boolean  
@default false  
@optional  
是否啟用 ｢人間煙火｣ 跨設施組合。僅 `mode = 0` 時生效。  
:::  
::: field use_abyssal_hunter  
@type boolean  
@default false  
@optional  
是否啟用 ｢深海獵人｣ 跨設施組合。僅 `mode = 0` 時生效，與 ｢紅松騎士團｣ 同時啟用時兩者不會同時參與排班。  
:::  
::: field reception_message_board  
@type boolean  
@default true  
@optional  
是否領取會客室資訊板信用點數。  
:::  
::: field reception_clue_exchange  
@type boolean  
@default true  
@optional  
是否進行線索交流。  
:::  
::: field reception_send_clue  
@type boolean  
@default true  
@optional  
是否贈送線索。  
:::  
::: field filename  
@type string  
@required  
自訂配置路徑。不支援在執行中更改設定。
<br>
<Badge type="warning" text="僅在 mode = 10000 時才適用" />  
:::  
::: field plan_index  
@type number  
@required  
使用配置中的方案序號。不支援在執行中更改設定。`sync_preset_queues` 為 `true` 時忽略此欄位。
<br>
<Badge type="warning" text="僅在 mode = 10000 時才適用" />  
:::  
::: field sync_preset_queues  
@type boolean  
@default false  
@optional  
是否僅將配置中同時設定 `preset_queue` 與固定 `operators` 名單的房間寫入遊戲內預設隊列，不執行一般換班。不支援在執行中更改設定。僅寫入 `facility` 中啟用的工作區設施；含 `use_operator_groups`、`autofill` 或非空 `candidates` 的房間會自動跳過。若不同方案為同一房間的同一隊列設定了不同名單，或名單人數超過上限、同一隊列內有重複幹員，任務將無法啟動。
<br>
<Badge type="warning" text="僅在 mode = 10000 時才適用" />  
:::  
::: field continue_training  
@type boolean  
@default false  
@optional  
訓練室是否繼續未完成的專精訓練。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "mode": 0,
   "facility": ["Mfg", "Trade", "Reception"],
   "drones": "PureGold",
   "threshold": 0.3,
   "replenish": true,
   "dorm_notstationed_enabled": false,
   "dorm_trust_enabled": true,
   "reception_message_board": true,
   "reception_clue_exchange": true,
   "reception_send_clue": true,
   "filename": "schedules/base.json",
   "plan_index": 1
}
```

</details>

- `Mall`  
  領取信用點數及商店購物。  
  會先依據 `buy_first` 清單依序購買；接著由左至右掃描商店，避開 `blacklist` 進行第二輪購買；若信用點數溢出，則會無視黑名單再次由左至右購買，直到信用點數不再溢出為止。

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field visit_friends  
@type boolean  
@default true  
@optional  
是否訪問好友基建以獲得信用點數。  
:::  
::: field shopping  
@type boolean  
@default true  
@optional  
是否執行購物流程。  
:::  
::: field buy_first  
@type array<string>  
@default []  
@optional  
優先購買清單。填入商品名稱，例如 `"招聘許可"`、`"龍門幣"` 等。  
:::  
::: field blacklist  
@type array<string>  
@default []  
@optional  
購物黑名單。填入商品名稱，例如 `"加急許可"`、`"傢俱零件"` 等。  
:::  
::: field force_shopping_if_credit_full  
@type boolean  
@default false  
@optional  
當信用點數溢出時，是否無視黑名單強制購買。  
:::  
::: field only_buy_discount  
@type boolean  
@default false  
@optional  
是否僅購買折扣商品，此設定僅對第二輪購買有效。  
:::  
::: field reserve_max_credit  
@type boolean  
@default false  
@optional  
當信用點數低於 300 時是否停止購買，此設定僅對第二輪購買有效。  
:::  
::: field credit_fight  
@type boolean  
@default false  
@optional  
是否借助戰打一次 `OF-1` 關卡，以便在隔日獲取更多信用點數。  
:::  
::: field formation_index  
@type number  
@default 0  
@optional  
打 `OF-1` 關卡時所使用的編隊欄位編號。
<br>
範圍為 0–4 的整數，其中 0 表示選擇目前編隊，1-4 分別代表第一、二、三、四編隊。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "visit_friends": true,
   "shopping": true,
   "buy_first": ["招聘许可", "龙门币"],
   "blacklist": ["家具零件"],
   "force_shopping_if_credit_full": false,
   "only_buy_discount": true,
   "reserve_max_credit": false,
   "credit_fight": false,
   "formation_index": 0
}
```

</details>

- `Award`  
  領取各種獎勵

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field award  
@type boolean  
@default true  
@optional  
領取 `每日/每週任務獎勵`。  
:::  
::: field mail  
@type boolean  
@default false  
@optional  
領取所有郵件獎勵。  
:::  
::: field recruit  
@type boolean  
@default false  
@optional  
領取 ｢限時尋訪｣ 每日贈送的免費單抽。  
:::  
::: field orundum  
@type boolean  
@default false  
@optional  
領取 ｢幸運牆｣ 的合成玉獎勵。  
:::  
::: field mining  
@type boolean  
@default false  
@optional  
領取 ｢限時開採許可｣ 的合成玉獎勵。  
:::  
::: field specialaccess  
@type boolean  
@default false  
@optional  
領取五週年贈送的月卡獎勵。  
:::  
::: field name="signinevent" type="boolean" optional default="false"  
領取限時簽到活動獎勵（僅支援常見橫向版型）。  
:::  
::: field green_ticket_floor1  
@type boolean  
@default false  
@optional  
購買憑證交易所綠票商店（資質憑證區）第一層的全部物品。不支援在執行中更改設定。  
:::  
::: field green_ticket_floor2_headhunting_permit  
@type boolean  
@default false  
@optional  
購買綠票商店第二層的尋訪憑證。第二層每月需先買空第一層才會解鎖，未解鎖時不購買。不支援在執行中更改設定。  
:::  
::: field green_ticket_floor2_recruitment_permit  
@type boolean  
@default false  
@optional  
購買綠票商店第二層的招聘許可。解鎖條件同上。不支援在執行中更改設定。  
:::  
::: field yellow_ticket_headhunting_permit  
@type boolean  
@default false  
@optional  
購買憑證交易所黃票商店（高級憑證區）的尋訪憑證（含十連），每月買空共需 258 張高級憑證，不足 258 張（單抽已買完時為 190 張）時不購買。不保留黃票餘額。不支援在執行中更改設定。  
:::  
::: field yellow_ticket_module_data_block  
@type boolean  
@default false  
@optional  
購買黃票商店的模組數據塊，每個 20 張高級憑證，每月最多 4 個（共 80 張）。與 `yellow_ticket_headhunting_permit` 同時啟用時，尋訪憑證買空後才會購買。不保留黃票餘額，憑證不足時能買幾個買幾個。不支援在執行中更改設定。  
:::  
::: field red_ticket_module_data_block  
@type boolean  
@default false  
@optional  
購買憑證交易所紅票商店（採購憑證區）的模組數據塊，每月限購 4 個，憑證不足時能買幾個買幾個。不支援在執行中更改設定。  
:::  
::::

每次執行依綠票、黃票、紅票的順序進入已啟用的商店。商店啟用的物品全部售罄時會觸發 `SubTaskCompleted`，其 `details.task` 分別為 `MonthlyGreenTicketCompleted`、`MonthlyYellowTicketCompleted`、`MonthlyRedTicketCompleted`。呼叫方可據此分別記錄各商店的完成狀態，當月略過已完成的商店。憑證不足時，請保留對應選項供下次繼續兌換。

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "award": true,
   "mail": true,
   "recruit": true,
   "orundum": false,
   "mining": true,
   "specialaccess": false,
   "signinevent": false,
   "green_ticket_floor1": true,
   "green_ticket_floor2_headhunting_permit": true,
   "green_ticket_floor2_recruitment_permit": true,
   "yellow_ticket_headhunting_permit": false,
   "yellow_ticket_module_data_block": false,
   "red_ticket_module_data_block": false
}
```

</details>

- `SwitchTheme`  
  更換遊戲主介面主題

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field themes  
@type string[]  
@required  
候選主題名稱列表，需與遊戲內主題列表中顯示的名稱一致；包含多個時每次執行隨機選擇一個，為空陣列時跳過本任務。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "themes": ["夜間", "銀淞"]
}
```

</details>

- `Roguelike`  
  無限刷肉鴿

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field theme  
@type string  
@default Phantom  
@optional  
主題。
<br>
`Phantom` - 傀影與猩紅孤鑽
<br>
`Mizuki` - 水月與深藍之樹
<br>
`Sami` - 探索者的銀淞止境
<br>
`Sarkaz` - 薩卡茲的無終奇語
<br>
`JieGarden` - 歲的界園誌異
<br>
`BlackFlow` - 黑流樹海  
:::  
::: field mode  
@type number  
@default 0  
@optional  
模式。
<br>
`0` - 刷分 / 獎勵點數：盡可能穩定地打更多層數。
<br>
`1` - 刷源石錠：第一層投資完後立即退出。
<br>
`2` - <Badge type="danger" text="已移除" /> 原兼顧模式 0 與 1，當前版本傳入會被拒絕。
<br>
`3` - <Badge type="danger" text="未開放" /> 傳入會被拒絕。
<br>
`4` - 凹開局：先在難度 0 下到達第三層後重啟，再到指定難度下凹開局獎勵。若未獲得 ｢熱水壺｣ 或 ｢希望｣ 則回到難度 0 重新開始。在 Phantom 主題下則不切換難度，僅在目前難度下嘗試到達第三層、重開、凹開局。
<br>
`5` - 刷坍縮範式：僅適用於 Sami 主題；透過戰鬥漏怪等方式加快累積坍縮值。若遇到的首個坍縮範式存在於 `expected_collapsal_paradigms` 清單中則停止任務，否則重啟。
<br>
`6` - 刷月度小隊獎勵：依目前小隊的任務調整，`DeployOperator`、`DeployOperatorSummon` 任務完成本場部署後放棄戰鬥，`ReachThirdFloor` 任務進入第三層時結束本次探索（`monthly_squad_check_comms` 為 true 且通訊未全部解鎖時繼續探索），Sarkaz 主題不使用構想刷新作戰節點；其餘邏輯同模式 0。月度小隊使用遊戲預設的開局職業組與幹員，忽略 `roles`、`core_char_list` 與舊版 `core_char` 參數。
<br>
`7` - 刷深入調查獎勵：除了模式適配外，其餘邏輯同模式 0。
<br>
`10001` - 快速通過第一層；僅適用於 Sarkaz 主題。
<br>
`20001` - 刷常樂節點，第一層進洞，找不到需要的節點就重開；僅適用於 JieGarden 主題，需配合 `find_playTime_target`。
<br>
`30001` - 刷襁褓動物；僅適用於 BlackFlow 主題。
<br>
`30003` - 刷開局，先打準備局，再開目標局。準備局取得 `blackflow_start_animals` 要求的襁褓動物並進入第三層後放棄；目標局在選擇支援頁命中 `blackflow_start_rewards` 中任意一項時不做選擇，退出到主題頁並保留該局，任務結束。準備局使用 `collectible_mode_squad`，`difficulty` 不為 `-1` 時在 0 難度下進行；目標局使用 `squad` 與 `difficulty`，到選擇支援頁即結束；`roles` 與開局幹員用於準備局，提供 `collectible_mode_roles`、`collectible_mode_core_char_list` 時準備局改用這兩項。開啟 `blackflow_start_utopia` 時目標局選取獎勵後進入第一層，見該欄位。僅適用於 BlackFlow 主題，需配合 `blackflow_start_animals` 與 `blackflow_start_rewards`。  
:::  
::: field squad  
@type string  
@default 指挥分队  
@optional  
開局分隊名稱。  
:::  
::: field roles  
@type string  
@default 取长补短  
@optional  
開局職業組合。  
:::  
::: field core_char  
@type string  
@optional  
開局幹員名稱。僅支援單個幹員的**中文名稱**（不分遊戲伺服器）；若留空或設定為空字串 `""` 則根據練度自動選擇。等價於 `core_char_list` 的第 1 順位，僅為向下相容保留。  
:::  
::: field core_char_list  
@type array<object>  
@optional  
開局幹員列表。每項為 `{ "name": 幹員名稱, "use_support": 是否借助戰 }`，幹員名稱同樣僅支援**中文名稱**（不分遊戲伺服器）；按陣列順序對應開局第 1、2、3 次招募，三個位置的幹員職業不能相同。招募只在前幾頁內翻找指定幹員，希望消耗低的幹員可能因排位靠後而找不到，某位置未招募到指定幹員（自有與助戰均未出現）時按預設優先順序進行，因此建議將希望消耗高的幹員排在前面；與 `core_char` 同時傳入時以本欄位為準。  
:::  
::: field use_support  
@type boolean  
@default false  
@optional  
開局幹員是否使用助戰幹員。等價於 `core_char_list` 第 1 順位的借助戰標記，僅為向下相容保留。  
:::  
::: field use_nonfriend_support  
@type boolean  
@default false  
@optional  
是否接受非好友助戰幹員。全域開關，作用於所有借助戰的開局幹員位置。  
:::  
::: field starts_count  
@type number  
@default 2147483647  
@optional  
開始探索的次數上限。達到後自動停止任務。  
:::  
::: field difficulty  
@type number  
@default -1  
@optional  
指定難度等級，`-1` 表示不指定難度。若指定難度未解鎖，則會選擇目前已解鎖的最高難度。  
:::  
::: field stop_at_final_boss  
@type boolean  
@default false  
@optional  
是否在第 5 層 ｢險路惡敵｣ 節點前停止任務。僅適用於 **Phantom 以外**的主題。  
:::  
::: field stop_at_max_level  
@type boolean  
@default false  
@optional  
是否在肉鴿等級刷滿後停止任務。  
:::  
::: field investment_enabled  
@type boolean  
@default true  
@optional  
是否進行源石錠投資。  
:::  
::: field investments_count  
@type number  
@default 2147483647  
@optional  
投資源石錠的次數上限。達到後自動停止任務。  
:::  
::: field stop_when_investment_full  
@type boolean  
@default false  
@optional  
是否在投資到達上限後停止任務。  
:::  
::: field investment_with_more_score  
@type boolean  
@default false  
@optional  
是否在投資後嘗試購物。僅適用於模式 1。  
:::  
::: field start_with_elite_two  
@type boolean  
@default false  
@optional  
是否在凹開局的同時凹幹員精二直升。僅適用於模式 4。  
:::  
::: field only_start_with_elite_two  
@type boolean  
@default false  
@optional  
是否只凹精二直升而忽略其他開局條件。僅在模式為 4 且 `start_with_elite_two` 為 `true` 時有效。  
:::  
::: field refresh_trader_with_dice  
@type boolean  
@default false  
@optional  
是否消耗骰子刷新商店以購買特殊商品。僅適用於 Mizuki 主題（用於刷指路鱗）。  
:::  
::: field first_floor_foldartal  
@type string  
@optional  
希望在第一層 ｢遠見｣ 階段獲得的密文板。僅適用於 Sami 主題（不限模式）；若成功凹到則停止任務。  
:::  
::: field start_foldartal_list  
@type array<string>  
@default []  
@optional  
凹開局時希望在開局獎勵階段獲得的密文板清單。僅在主題為 Sami 且模式為 4 時有效。
<br>
開局獎勵階段，需擁有清單中所有的密文板才算凹開局成功。
<br>
請注意，此參數須與 ｢生活至上分隊｣ 同時使用，其他分隊在開局獎勵階段不會獲得密文板。  
:::  
::: field collectible_mode_start_list  
@type object  
@optional  
凹開局時期望的獎勵，預設全為 `false`。僅在模式為 4 時有效。
<br>
`hot_water`：熱水壺獎勵，常用於觸發燒水機制（通用）。
<br>
`shield`：護盾獎勵，約等於額外生命值（通用）。
<br>
`ingot`：源石錠獎勵（通用）。
<br>
`hope`：希望獎勵（通用，請注意：JieGarden 主題下無此獎勵）。
<br>
`random`：隨機獎勵選項，指遊戲中的 "消耗所有源石錠換一個隨機收藏品"（通用）。
<br>
`key`：鑰匙獎勵，僅在 Mizuki 主題時有效。
<br>
`dice`：骰子獎勵，僅在 Mizuki 主題時有效。
<br>
`ideas`：2 構想獎勵，僅在 Sarkaz 主題時有效。
<br>
`ticket`：票券獎勵，僅在 JieGarden 主題時有效。  
:::  
::: field use_foldartal  
@type boolean  
@optional  
是否使用密文板。僅適用於 Sami 主題。模式 5 預設為 `false`，其餘模式為 `true`。  
:::  
::: field check_collapsal_paradigms  
@type boolean  
@optional  
是否偵測獲得的坍縮範式。模式 5 預設為 `true`，其餘模式為 `false`。  
:::  
::: field double_check_collapsal_paradigms  
@type boolean  
@default true  
@optional  
是否執行坍縮範式偵測的防漏措施。僅在 Sami 主題且 `check_collapsal_paradigms` 為 true 時才適用。模式 5 下預設值 `true`，其他模式下預設值 `false`。  
:::  
::: field expected_collapsal_paradigms  
@type array<string>  
@default ['目空一些', '睁眼瞎', '图像损坏', '一抹黑']  
@optional  
希望觸發的坍縮範式。僅在主題為 Sami 且模式為 5 時有效。  
:::  
::: field monthly_squad_auto_iterate  
@type boolean  
@optional  
是否啟用月度小隊自動切換。  
:::  
::: field monthly_squad_check_comms  
@type boolean  
@optional  
是否將月度小隊通訊狀態作為切換依據。  
:::  
::: field deep_exploration_auto_iterate  
@type boolean  
@optional  
是否啟用深入調查自動切換。  
:::  
::: field collectible_mode_shopping  
@type boolean  
@default false  
@optional  
｢燒水｣ 時是否啟用購物。  
:::  
::: field collectible_mode_squad  
@type string  
@optional  
燒水時使用的分隊。預設與 `squad` 同步；若 `squad` 為空且未指定 `collectible_mode_squad` 時，則預設為 ｢指揮分隊｣ 。
<br>
黑流樹海模式 30003 中為準備局使用的分隊。  
:::  
::: field start_with_seed  
@type string  
@optional  
使用種子刷錢時填入固定種子，留空則不啟用。
<br>
僅在 Sarkaz 主題中的 Investment 模式，且為 ｢點刺成錠分隊｣ 或 ｢後勤分隊｣ 時生效。  
:::  
::: field blackflow_strategy  
@type string  
@optional  
黑流樹海主題的策略；留空時按 `mode` 與 `investment_enabled` 推斷。
<br>
`baby_animal` - 第一層檢查普通商店，第二、三層探索並進入秘境行商培育種子，需配合 `blackflow_cultivation_target`
<br>
`investment` - 第一層以戰鬥次數最少、預計時間最短的完整路線抵達固定普通商店
<br>
`burn_with_investment` - 第一層完成投資後盡快抵達第三層，到達即重開
<br>
`burn` - 盡快抵達第三層，到達即重開
<br>
`ending1` - 以第一結局為目標推進刷等級
<br>
`ending2` - 以第二結局為目標推進刷等級
<br>
`ending3` - 以第三結局為目標推進刷等級
<br>
以上取值僅適用於刷等級模式（mode 0），對應結局是否開放以遊戲內為準；指定結局後，開局照常招募幹員。
<br>
模式 30003 不讀取此項。有動物要求時，準備局按 `baby_animal` 的路線培育；沒有動物要求時，準備局盡快抵達第三層，`investment_enabled` 為 true 時先在第一層投資。準備局的開局幹員為機械師、`collectible_mode_squad` 為特勤分隊或堡壘戰術分隊、準備局的職業組為穩紮穩打或堅不可摧時，視為滿天賦機械師開局，自帶結構性原理：準備局招到機械師後放棄其餘開局招募，路線按需用結構性原理移動；沒有動物要求時，第二層直接用它飛向出口。  
:::  
::: field blackflow_cultivation_target  
@type string  
@default swaddled_cat  
@optional  
刷襁褓動物模式的目標。可選值：`swaddled_cat` | `swaddled_feathered_serpent` | `swaddled_dog` | `swaddled_cerberus`；僅在 `blackflow_strategy` 為 `baby_animal` 時使用。  
:::  
::: field blackflow_start_animals  
@type array<string>  
@optional  
模式 30003 準備局要培育的襁褓動物，0 至 2 項，可重複，羽蛇最多一項。可選值：`swaddled_cat` | `swaddled_dog` | `swaddled_cerberus` | `swaddled_feathered_serpent`。各項按數量同時滿足，例如兩項 `swaddled_cat` 要求至少兩隻貓，多出的其他動物不影響；培育結束仍未湊齊時放棄該局，重新進行準備局。為空陣列時準備局只需進入第三層。模式 30003 下必填。  
:::  
::: field blackflow_start_rewards  
@type number  
@optional  
模式 30003 目標局期望的開局獎勵，位元遮罩，範圍 0 至 4095。模式 30003 下必填。
<br>
`1` 未編號物；`2` 調查預付款；`4` 空間租賃；`8` 退行補償；`16` 林間代步；`32` 巢寄生；`64` 襁褓天馬；`128` 襁褓駿鷹；`256` 襁褓巨龍；`512` 襁褓九頭蛇；`1024` 襁褓白澤；`2048` 襁褓金烏。後六項是羽蛇帶來的藍色獎勵，只在 `blackflow_start_animals` 含羽蛇時生效，否則忽略。
<br>
目標局在選擇支援頁先辨識出頁面上的全部獎勵再判斷：命中任意一項時完成；辨識出了獎勵但沒有期望的，放棄該局，重新進行準備局；一項都沒辨識出，或要求了羽蛇獎勵卻讀不出藍色獎勵時，停在選擇支援頁並停止任務，截圖儲存到 `debug/roguelike`。為 0 且未開啟 `blackflow_start_utopia` 時，進入選擇支援頁即完成。進度透過 `SubTaskExtraInfo` 的 `BlackFlowStartRun` 回呼，見 [回呼訊息協定](./callback-schema.md)。  
:::  
::: field collectible_mode_roles  
@type string  
@optional  
模式 30003 準備局的職業組，不提供時準備局用 `roles`。  
:::  
::: field collectible_mode_core_char_list  
@type array<object>  
@optional  
模式 30003 準備局的開局幹員順位，格式同 `core_char_list`，不提供時準備局用 `core_char_list`。  
:::  
::: field blackflow_start_utopia  
@type boolean  
@default false  
@optional  
模式 30003 目標局凹第一層實托邦。為 true 時，目標局在選擇支援頁命中 `blackflow_start_rewards`（為 0 時不要求）後，依 `blackflow_start_reward_priority` 選取獎勵，帶襁褓三頭犬可選兩次時再選一張；之後用 `roles` 與開局幹員開局並進入第一層，第一層是實托邦時退出到主題頁並保留該局，任務結束，否則放棄該局，重新進行準備局。實托邦依第一層層名的位置判斷，難度 6 以上才會出現，`difficulty` 由呼叫方選擇。  
:::  
::: field blackflow_start_reward_priority  
@type array<string>  
@optional  
模式 30003 凹第一層實托邦時目標局選取獎勵的先後順序，`blackflow_start_utopia` 為 true 時必填，不可為空，不可重複。可選值：`unnumbered_item` 未編號物；`survey_advance` 調查預付款；`space_lease` 空間租賃；`regression_compensation` 退行補償；`forest_ride` 林間代步；`nest_parasitism` 巢寄生；`pegasus` 襁褓天馬；`hippogriff` 襁褓駿鷹；`dragon` 襁褓巨龍；`hydra` 襁褓九頭蛇；`bai_ze` 襁褓白澤；`golden_crow` 襁褓金烏。不凹實托邦時，目標局命中後停在選擇支援頁保留該局，不選取獎勵，不讀取此項。凹實托邦時，目標局要進入第一層，必須在選擇支援頁選卡：命中 `blackflow_start_rewards` 後，選取優先順序列表中排在最前且頁面上存在的一張，帶襁褓三頭犬可選兩次時再選一張。此時後六項羽蛇獎勵照樣參與排序，與 `blackflow_start_animals` 是否含羽蛇無關：準備局沒有要求羽蛇也可能帶上，目標局照樣會出藍色獎勵。這和 `blackflow_start_rewards` 不同，那裡的後六項是命中條件，只在要求了羽蛇時生效。列出的獎勵都不在頁面上時，依策略的預設順序選一張普通獎勵。  
:::  
::: field find_playTime_target  
@type number  
@optional  
刷常樂節點模式的目標常樂節點。`1` - 令（擲地有聲）；`2` - 黍（種因得果）；`3` - 年（三缺一）。僅在主題為 JieGarden 且模式為 20001 時使用，該模式下必填；不填或其他值會導致任務參數設定失敗。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "theme": "Sami",
   "mode": 5,
   "squad": "指挥分队",
   "roles": "稳扎稳打",
   "core_char_list": [
      { "name": "维什戴尔", "use_support": true },
      { "name": "古米", "use_support": false },
      { "name": "史都华德", "use_support": false }
   ],
   "use_nonfriend_support": false,
   "starts_count": 3,
   "difficulty": 8,
   "stop_at_final_boss": false,
   "stop_at_max_level": false,
   "investment_enabled": true,
   "investments_count": 2,
   "stop_when_investment_full": false,
   "investment_with_more_score": false,
   "start_with_elite_two": false,
   "only_start_with_elite_two": false,
   "refresh_trader_with_dice": false,
   "first_floor_foldartal": "",
   "start_foldartal_list": [],
   "collectible_mode_start_list": {
      "hot_water": true,
      "shield": false,
      "ingot": false,
      "hope": true,
      "random": false,
      "key": false,
      "dice": false,
      "ideas": false
   },
   "use_foldartal": true,
   "check_collapsal_paradigms": true,
   "double_check_collapsal_paradigms": true,
   "expected_collapsal_paradigms": ["目空一些", "睁眼瞎"],
   "monthly_squad_auto_iterate": false,
   "monthly_squad_check_comms": false,
   "deep_exploration_auto_iterate": false,
   "collectible_mode_shopping": false,
   "collectible_mode_squad": "",
   "start_with_seed": ""
}
```

</details>

刷坍縮範式功能，具體請參閱 [肉鴿輔助協定](./integrated-strategy-schema.md#薩米肉鴿——坍縮範式)

- `Copilot`  
  自動抄作業

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field filename  
@type string  
單一作業 json 檔案路徑。與 `copilot_list` 二選一（必填），支援相對路徑與絕對路徑。  
:::  
::: field copilot_list  
@type array`<object>`  
作業列表。與 `filename` 二選一（必填）。若兩者同時存在，將忽略 `copilot_list`。此參數起作用時，僅可執行 `set_params` 一次。
<br>
每個物件包含：
<br>

- `filename`：作業 json 檔案路徑（相對或絕對路徑均可）。
  <br>
- `nav_name_override`：導航用關卡名稱，可選；未提供或為 `null` 時會自動從作業檔案推導
  <br>
- `is_raid`：是否切換為突襲模式，選填，預設為 `false`。

:::  
::: field loop_times  
@type number  
@default 1  
@optional  
循環次數。僅在指定 `filename` 的單一作業模式下有效；此參數起作用時，僅可執行 `set_params` 一次。  
:::  
::: field use_sanity_potion  
@type boolean  
@default false  
@optional  
是否允許在理智不足時自動使用理智藥。  
:::  
::: field formation  
@type boolean  
@default false  
@optional  
是否執行自動編隊。  
:::  
::: field formation_index  
@type number  
@default 0  
@optional  
自動編隊所使用的編隊欄位編號。僅在 `formation` 為 `true` 時才有效。
<br>
範圍為 0–4 的整數，其中 0 表示選擇目前編隊，1-4 分別代表第一、二、三、四編隊。  
:::  
::: field user_additional  
@type array`<object>`  
@default []  
@optional  
自訂追加幹員清單。僅在 `formation` 為 `true` 時有效。
<br>
每個物件包含：
<br>

- `name`：幹員名稱，選填，預設為空字串，若留空則忽略此幹員。
  <br>
- `skill`：指定攜帶技能，選填，預設為 0，即遵從遊戲內的預設技能選擇。範圍為 1–3 的整數，若超出範圍也遵照遊戲內的預設技能。

:::  
::: field add_trust  
@type boolean  
@default false  
@optional  
是否在自動編隊時，以信賴值升序自動填充剩餘空位。僅在 `formation` 為 `true` 時有效。  
:::  
::: field ignore_requirements  
@type boolean  
@default false  
@optional  
是否在自動編隊時忽略幹員屬性要求。僅在 `formation` 為 `true` 時有效。  
:::  
::: field support_unit_usage  
@type number  
@default 0  
@optional  
助戰幹員使用模式。範圍為 0–3 的整數，僅在 `formation` 為 `true` 時有效。
<br>
`0`：不使用助戰幹員。
<br>
`1`：若恰好缺少一名幹員，則嘗試尋找助戰幹員補齊；若無缺失則不使用助戰幹員。
<br>
`2`：若恰好缺少一名幹員，則嘗試尋找助戰幹員補齊；若無缺失則使用指定助戰幹員。
<br>
`3`：若恰好缺少一名幹員，則嘗試尋找助戰幹員補齊；若無缺失則使用隨機助戰幹員。  
:::  
::: field support_unit_name  
@type string  
@optional  
指定助戰幹員名稱。僅在 `support_unit_usage` 為 2 時有效。  
:::  
::::

作業 json 請參閱 [戰鬥流程協定](./copilot-schema.md)

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "filename": "copilot/1-7.json",
   "loop_times": 2,
   "use_sanity_potion": false,
   "formation": true,
   "formation_index": 1,
   "user_additional": [
      {
         "name": "能天使",
         "skill": 3
      }
   ],
   "add_trust": true,
   "ignore_requirements": false,
   "support_unit_usage": 2,
   "support_unit_name": "艾雅法拉"
}
```

</details>

- `SSSCopilot`  
  自動抄保全派駐作業

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field filename  
@type string  
@required  
單一作業 json 檔案路徑。支援絕對或相對路徑。不支援在執行中更改設定。  
:::  
::: field loop_times  
@type number  
@optional  
循環執行次數。  
:::  
::::  
保全派駐作業 json 請參考 [保全派駐協定](./sss-schema.md)

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "filename": "sss/plan.json",
   "loop_times": 1
}
```

</details>

- `ParadoxCopilot`
  自動抄悖論模擬作業

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field filename  
@type string  
@required  
單一作業 json 檔案路徑。支援絕對或相對路徑。不支援在執行中更改設定。與 `list` 二選一（必填）。  
:::  
::: field list  
@type array`<object>` | array`<string>`  
@required  
作業列表。不支援在執行中更改設定。與 `filename` 二選一（必填）。
<br>
陣列元素支援兩種形式：物件形式包含 `id`（作業標識，會原樣透傳至 `CopilotListLoadTaskFileSuccess` 回呼）與 `filename`（作業 json 檔案路徑，支援絕對或相對路徑）；也可直接使用作業路徑字串。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "filename": "paradox/exusiai.json",
   "list": []
}
```

</details>

- `Depot`  
  倉庫辨識

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true
}
```

</details>

- `OperBox`  
  幹員 box 辨識

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true
}
```

</details>

- `Reclamation`  
  生息演算

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field theme  
@type string  
@default Tales  
@optional  
主題。
<br>
`Fire` - _沙中之火_（已關閉）
<br>
`Tales` - _沙洲遺聞_
<br>
`RelaunchAnchor` - _重啟錨點_  
:::  
::: field mode  
@type number  
@default 0  
@optional  
模式。不同主題支援的模式不同：
<br>
**Tales（沙洲遺聞）：**
<br>
`0` - 無存檔，透過進出關卡刷生息點數。
<br>
`1` - 有存檔，透過組裝支援道具刷生息點數。
<br>
**RelaunchAnchor（重啟錨點）：**
<br>
`16` (`RA1`) - RA-1，自動執行精耕細作、建設、交付資源、結算循環。
<br>
`32` (`RA15`) - RA-15，用聖聆初雪完成 60 殺任務。
<br>
`48` (`RA4`) - RA-4，使用籌劃經營策略給予的赤金解鎖區域，使用維什戴爾完成擊殺 boss 任務。  
:::  
::: field tools_to_craft  
@type array<string>  
@default []  
@optional  
自動製造的物品清單。建議填寫名稱關鍵字即可，留空則不製造。僅 Tales 主題的有存檔模式（mode = 1）有效。  
:::  
::: field clear_store  
@type boolean  
@default false  
@optional  
任務完成後是否購買（清空）商店商品。僅 Tales 主題的無存檔模式（mode = 0）有效。  
:::  
::: field increment_mode  
@type number  
@default 0  
@optional  
點擊類型。僅 Tales 主題有效。
<br>
`0`：連點
<br>
`1`：長按  
:::  
::: field num_craft_batches  
@type number  
@default 16  
@optional  
單次製造輪數上限。僅 Tales 主題有效。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "theme": "Fire",
   "mode": 1,
   "tools_to_craft": ["荧光棒", "发电机"],
   "increment_mode": 0,
   "num_craft_batches": 12
}
```

</details>

- `StrongholdProtocol`  
  呼叫 `AsstAppendTask` 時，將 `type` 設為 `StrongholdProtocol`，並以 `params.mode` 選擇刷分或刷角標。各模式的起始畫面請見[衛戍協議使用說明](../manual/introduction/tools.md#衛戍協議)。

刷分只需傳入以下 `params`，任務便會直接執行刷分流程。

```json
{ "mode": "score" }
```

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field mode  
@type string  
@default badge  
@optional  
`score` 表示刷分（放生速通），`badge` 表示刷角標（完整通關）。`theme`、`target`、`runs` 和 `attempts` 僅在刷角標時生效。  
:::  
::: field theme  
@type string  
@default Regulation  
@optional  
`Regulation` 為第 3 期 ｢規程｣。第 2 期 ｢盟約｣（`Alliance`）尚未開放，指定此值仍可新增任務，執行時會直接結束。  
:::  
::: field target  
@type number  
@default 3  
@optional  
每個策略需達到的累計通過次數。`3` 為金色角標，`6` 為彩色角標。若確認所有策略都已達標，任務會提前結束。  
:::  
::: field runs  
@type number  
@default 60  
@optional  
本次任務的目標勝場數，須為正整數。每通關一局計一場，達到目標後結束。  
:::  
::: field attempts  
@type number  
@default 0  
@optional  
本次任務最多嘗試的局數，須為非負整數。勝負均計入，`0` 表示不限。達到上限時任務正常結束，即使勝場數尚未達到 `runs`。  
:::  
::::

若 `mode` 的值無效，`AsstAppendTask` 會回傳 `0`。在 `badge` 模式下，指定未知的 `theme`，或為 `Regulation` 指定超出上述範圍的 `target`、`runs` 或 `attempts`，也會回傳 `0`。

- `Custom`  
  自訂任務

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field task_names  
@type array<string>  
@required  
執行清單中第一個符合的任務名稱（及其後續的 `next` 任務等）。若想依序執行多個任務，可將 `sequential` 設為 `true`，或多次 append Custom task。  
支援秘密前線（`MiniGame@SecretFront`）拼接形式：`MiniGame@SecretFront@Begin@Ending[A-E](@事件名)?`，事件名可選（支援作戰平台 / 遊俠 / 詭影迷蹤），例如 `MiniGame@SecretFront@Begin@EndingA@支援作戰平台`。  
:::  
::: field sequential  
@type boolean  
@default false  
@optional  
是否依陣列順序執行 `task_names` 中的每個任務。設為 `true` 時，各任務在同一任務鏈內依序執行，任一項失敗時中止後續任務；為 `false` 時僅執行第一個符合的任務。不支援執行中修改。  
:::  
::: field params  
@type object  
@optional  
任務附加參數。目前像素畫任務（`MiniGame@PixelPaint@Begin`）、自動提升潛能任務（`MiniGame@AutoRaisePotential@Begin`）與活動商店兌換任務（`SS@Store@Begin`）使用：

- `params.pixel_paint.groups`：按色分組點列。`color` 為色板序號（0~~39，與遊戲右側色板順序一致），`points` 為 `[x, y]` 格子座標陣列（0~~23，左上為原點）。
- `params.pixel_paint.swipe`（bool，可選，預設 true）：同色同行的連續格用拖動一次畫完，更快但部分觸控模式可能異常。
- `params.pixel_paint.grid_delay`（int，可選，預設 0）：每格額外等待（ms）。點擊後 sleep，拖動時長按格累加。各觸控方式內建基礎間隔，一般無需調整。相容舊鍵 `grid_click_delay`。
- `params.auto_raise_potential.use_normal_token`（bool，可選，預設 false）：中堅信物不足時確認彈窗預設點 × 放棄提升；設為 true 時改點 √，消耗普通信物繼續提升。
- `params.event_shop.blacklist`（string 陣列，可選）：活動商店兌換任務（`SS@Store@Begin`）購買時的商品名黑名單。辨識出的商品名包含任一條目即跳過該商品，滑動翻頁繼續購買其餘商品；為空時不生效。

:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "task_names": ["StartUp", "Infrast", "Fight"]
}
```

```json
{
   "enable": true,
   "task_names": ["MiniGame@PixelPaint@Begin"],
   "params": {
      "pixel_paint": {
         "groups": [
            { "color": 7, "points": [[0, 1], [3, 4]] }
         ]
      }
   }
}
```

</details>

- `SingleStep`  
  單步任務（目前僅支援戰鬥）

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field type  
@type string  
@default copilot  
@required  
任務類型。目前僅支援 `"copilot"`。  
:::  
::: field subtype  
@type string  
@required  
子任務類型。
<br>
`stage`：設定關卡名稱，格式為 `"details": { "stage_name": "xxxx" }`。
<br>
`start`：開始作戰，無需設定 `details`。
<br>
`action`：單步作戰操作，`details` 須為作戰協議中的單一動作（action），例如：`"details": { "name": "史尔特尔", "location": [ 4, 5 ], "direction": "左" }`，詳情請參閱 [戰鬥流程協定](./copilot-schema.md)。  
:::  
::: field details  
@type object  
@optional  
子任務的詳細參數。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "type": "copilot",
   "subtype": "stage",
   "details": {
      "stage_name": "1-7"
   }
}
```

</details>

- `VideoRecognition`  
  影片辨識（目前僅支援作業 / 作戰影片）

:::: field-group  
::: field enable  
@type boolean  
@default true  
@optional  
是否啟用本任務。  
:::  
::: field filename  
@type string  
@required  
影片檔案路徑。支援絕對或相對路徑。不支援在執行中更改設定。  
:::  
::::

<details>
<summary>Example</summary>

```json
{
   "enable": true,
   "filename": "videos/copilot.mp4"
}
```

</details>

### `AsstSetTaskParams`

#### 介面原型

```cpp
AsstBool ASSTAPI AsstSetTaskParams(AsstHandle handle, AsstTaskId id, const char* params);
```

#### 介面說明

設定任務參數。

#### 回傳值

- `AsstBool`  
  回傳是否設定成功。

#### 參數說明

:::: field-group  
::: field handle  
@type AsstHandle  
@required  
實例控制代碼（Handle）。  
:::  
::: field id  
@type AsstTaskId  
@required  
任務 ID，為 `AsstAppendTask` 介面的回傳值。  
:::  
::: field params  
@type const char\*  
@required  
任務參數，json 字串，格式與 `AsstAppendTask` 介面相同。  
未標註 ｢不支援在執行中更改設定｣ 的欄位皆支援即時修改；若該欄位不支援且目前任務正在執行，將忽略該欄位的變更。  
:::  
::::

### `AsstSetStaticOption`

#### 介面原型

```cpp
AsstBool ASSTAPI AsstSetStaticOption(AsstStaticOptionKey key, const char* value);
```

#### 介面說明

設定行程級（Process-level）全域參數。

#### 回傳值

- `AsstBool`  
  回傳是否設定成功。

#### 參數說明

:::: field-group  
::: field key  
@type AsstStaticOptionKey  
@required  
鍵（Key）。  
:::  
::: field value  
@type const char\*  
@required  
值（Value）。  
:::  
::::

##### 鍵值一覽

:::: field-group  
::: field Invalid  
@type number  
@default 0  
@optional  
無效佔位。列舉值：0。  
:::  
::: field CpuOCR  
@type boolean  
@optional  
使用 CPU 進行 OCR。值不參與解析。資源載入後不支援切換。列舉值：1。  
:::  
::: field GpuOCR  
@type string  
@optional  
使用 GPU 進行 OCR。值為 GPU 裝置序號（整數），Windows 上使用 DirectML，其他平台回退 CPU；也可顯式指定後端：`webgpu:<裝置序號>`（實驗性，Windows / macOS / Linux）、`directml:<裝置序號>`（僅 Windows）。Windows 上 DirectML 還支援 `luid:<十六進制 LUID>`。資源載入後不支援切換。列舉值：2。  
:::  
::::

### `AsstSetInstanceOption`

#### 介面原型

```cpp
AsstBool ASSTAPI AsstSetInstanceOption(AsstHandle handle, AsstInstanceOptionKey key, const char* value);
```

#### 介面說明

設定實例級（Instance-level）參數。

#### 回傳值

- `AsstBool`  
  回傳是否設定成功。

#### 參數說明

:::: field-group  
::: field handle  
@type AsstHandle  
@required  
實例控制代碼（Handle）。  
:::  
::: field key  
@type AsstInstanceOptionKey  
@required  
鍵（Key）。  
:::  
::: field value  
@type const char\*  
@required  
值（Value）。  
:::  
::::

##### 鍵值一覽

:::: field-group  
::: field Invalid  
@type number  
@default 0  
@optional  
無效佔位。列舉值：0。  
:::  
::: field MinitouchEnabled  
@type boolean  
@optional  
已棄用。原為是否啟用 Minitouch；"1" 開，"0" 關。請注意設備可能不支援。列舉值：1（已棄用）。  
:::  
::: field TouchMode  
@type string  
@default minitouch  
@optional  
觸控模式設定。可選值：minitouch | maatouch | adb | MacPlayTools | MumuExtras | ModAvdExtras | WsaExtras | MaaFw（`MaaFwAdb` 已棄用，傳入時自動回退至 `maatouch`）。選擇 MaaFw 時必須相應呼叫 `AsstSetConnectionExtras`；選擇 MumuExtras 或 ModAvdExtras 時啟用增強觸控需呼叫 `AsstSetConnectionExtras`，未設定或不可用時分別自動降級為 `minitouch` / `maatouch`；Windows 下選擇 WsaExtras 並搭配 `WSA` 連線配置時啟用 WSA 視窗截圖與自由視窗觸控，可透過 `AsstSetConnectionExtras` 傳入 `WSA` 參數。預設為 minitouch。列舉值：2。  
:::  
::: field DeploymentWithPause  
@type boolean  
@optional  
是否暫停下幹員，同時影響抄作業、肉鴿、保全派駐。可用值："1" 或 "0"。列舉值：3。  
:::  
::: field AdbLiteEnabled  
@type boolean  
@optional  
是否使用 AdbLite。可用值："0" 或 "1"。列舉值：4。  
:::  
::: field KillAdbOnExit  
@type boolean  
@optional  
退出時是否結束 ADB。可用值："0" 或 "1"。列舉值：5。  
:::  
::: field ClientType  
@type string  
@optional  
客戶端類型（遊戲渠道）。大多數連線設定不需要設定。僅當傳給 `AsstConnect` / `AsstAsyncConnect` 的 `config` 在連線階段命令中使用 `[PackageName]` 時，才需要在連線前呼叫 `AsstSetInstanceOption(..., ClientType, ...)`。目前內建設定中僅 `Androws`、`WSA` 與 `WSAOld` 依賴該值。此選項不取代 StartUp / CloseDown 等任務參數中的 `client_type`。列舉值：6。  
:::  
::::

### `AsstSetConnectionExtras`

#### 介面原型

```cpp
void ASSTAPI AsstSetConnectionExtras(const char* name, const char* extras);
```

#### 介面說明

設定額外連線參數（行程級）

#### 回傳值

- `void`

#### 參數說明

:::: field-group  
::: field name  
@type const char*  
@required  
鍵  
:::  
::: field extras  
@type const char*  
@required  
JSON 值  
:::  
::::

##### 鍵值一覽

- `MuMuEmulator12`  
  MuMu 模擬器截圖增強與觸控增強參數

  請參考 [MuMu12Extra.cs](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/src/MaaWpfGui/Models/EmulatorConnectionExtra/MuMu12Extra.cs)

- `LDPlayer`  
  雷電模擬器截圖增強參數

  請參考 [LDPlayerExtra.cs](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/src/MaaWpfGui/Models/EmulatorConnectionExtra/LDPlayerExtra.cs)

- `ModAVD`  
  ModAVD 截圖增強與觸控參數

  請參考 [ModAvdExtra.cs](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/src/MaaWpfGui/Models/EmulatorConnectionExtra/ModAvdExtra.cs)

- `WSA`  
  Windows 下 WSA 視窗截圖增強與宿主輸入參數（僅在連線配置為 `WSA` 且觸控模式為 `WsaExtras` 時生效）

  請參考 [WsaExtra.cs](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/src/MaaWpfGui/Models/EmulatorConnectionExtra/WsaExtra.cs)

- `ARPS`  
  ARPS 截圖參數

  請參考 [ArpsExtra.cs](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/dev-v2/src/MaaWpfGui/Models/EmulatorConnectionExtra/ArpsExtra.cs)

- `MaaFw`  
  MaaFw 觸控模式參數

  :::: field-group  
  ::: field control_unit  
  @type string  
  @required  
  控制單元動態函式庫名稱。可選值：`MaaAndroidNativeControlUnit` | `MaaLinuxControlUnit`。  
  :::  
  ::: field target_is_pc  
  @type boolean  
  @default false  
  @optional  
  啟用 PC 端最佳化（截圖前先移動滑鼠到不影響辨識的位置）。  
  :::  
  ::::

  - 僅在 `control_unit = MaaAndroidNativeControlUnit` 時生效：

    :::: field-group  
    ::: field ...  
    @type object  
    @required  
    Android Native 控制器配置 JSON，參見 [MaaAndroidNativeControllerCreate](https://maafw.com/docs/2.2-IntegratedInterfaceOverview#maaandroidnativecontrollercreate)  
    :::  
    ::::

  - 僅在 `control_unit = MaaLinuxControlUnit` 時生效：

    :::: field-group  
    ::: field ...  
    @type object  
    @required  
    Linux 控制器配置 JSON，參見 [MaaLinuxControllerCreate](https://maafw.com/docs/2.2-IntegratedInterfaceOverview#maalinuxcontrollercreate)  
    :::  
    ::::

::: info MaaFw 觸控模式與 `AsstConnect`  
MaaFw 觸控模式下的所有控制單元都會無視傳遞給 `AsstConnect` 的參數。  
:::

<details>
<summary>Example</summary>

- `MaaLinuxControlUnit`

```cpp
AsstSetInstanceOption(handle, 2 /* TouchMode */, "MaaFw");
AsstSetConnectionExtras("MaaFw",
    R"({
        "control_unit": "MaaLinuxControlUnit",
        "target_is_pc": true,
        "screencap_method": 1,
        "input_method": 1,
        "wlr_socket_path": "/run/user/1000/wayland-1"
    })");
AsstConnect(handle, "N/A", "N/A", "N/A");
```

</details>
