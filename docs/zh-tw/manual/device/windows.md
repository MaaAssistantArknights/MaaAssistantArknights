---
order: 1
icon: ri:windows-fill
---

# Windows 模擬器

以下模擬器排序為隨機產生，排名不分先後。

<script setup>
import MarkdownIt from 'markdown-it'
import MarkdownItAnchor from 'markdown-it-anchor'

const shuffleArray = (array) => {
    for (let i = array.length - 1; i > 0; i--) {
        const j = Math.floor(Math.random() * (i + 1));
        [array[i], array[j]] = [array[j], array[i]];
    }
    return array;
}

// 依照【支援截圖增強 → 完美支援 → 測試較少】排序
const fullySupport = [
    ...shuffleArray([
        {
            name: 'MuMu 模擬器',
            link: 'https://mumu.163.com/',
            note: '完美支援，且額外支援[截圖增強模式](../connection.html#mumu-截圖增強模式)。已知相容 Hyper-V。\n\n- ｢完成後退出模擬器｣ 功能可能偶爾出現異常，若遇到請向 MuMu 官方回饋。\n- 請勿將 `顯示記憶體使用策略` 設定為 `資源佔用更小`。',
        },
        {
            name: '雷電模擬器',
            link: 'https://www.ldmnq.com/',
            note: '完美支援，且額外支援[截圖增強模式](../connection.html#雷電截圖增強模式)。已知相容 Hyper-V。\n\n- 雷電 9 安裝程式在安裝過程中會在背景自動關閉 Hyper-V，若有相關需求請留意。',
        },
    ]),
    // 藍疊內部保持排序
    {
        name: 'BlueStacks 藍疊模擬器 5',
        link: 'https://www.bluestacks.cn/',
        note: '完美支援。需要在模擬器 `設定` - `引擎設定` 中打開 `允許 ADB 連線`。',
    },
    {
        name: 'BlueStacks 藍疊模擬器 5 國際版',
        link: 'https://www.bluestacks.com/tw/index.html',
        note: '完美支援，需要在模擬器 `設定` - `進階` 中打開 `Android 調試橋 (ADB)`。已知相容 Hyper-V。\n\n- 推薦下載 [離線安裝程式](https://support.bluestacks.com/hc/zh-tw/articles/4402611273485-BlueStacks-5-%E9%9B%A2%E7%B7%9A%E5%AE%89%E8%A3%9D%E7%A8%8B%E5%BC%8F)，避免下載緩慢或綑綁安裝；推薦安裝 [Android 11](https://support.bluestacks.com/hc/zh-tw/articles/4402611273485-BlueStacks-5-%E9%9B%A2%E7%B7%9A%E5%AE%89%E8%A3%9D%E7%A8%8B%E5%BC%8F#:~:text=%E5%AE%89%E8%A3%9D%20BlueStacks%205%20%E7%9A%84%20Android%2011) 版本；解除安裝請使用官方提供的 [解除安裝工具](https://support.bluestacks.com/hc/zh-tw/articles/360057724751-%E5%A6%82%E4%BD%95%E5%BE%9E%E6%82%A8%E7%9A%84%E9%9B%BB%E8%85%A6%E4%B8%8A%E5%AE%8C%E5%85%A8%E7%A7%BB%E9%99%A4-BlueStacks-5-BlueStacks-X-%E5%92%8C-BlueStacks-%E6%9C%8D%E5%8B%99) 以清除殘留。\n- 若 ADB 連接埠號碼不斷無規律變動，每次啟動都不相同，可能是因為您的電腦開啟了 [Hyper-V](https://support.bluestacks.com/hc/zh-tw/articles/4415238471053-BlueStacks-5-%E6%94%AF%E6%8F%B4-Hyper-V-%E7%9A%84-Windows-10-%E5%92%8C-11-%E4%B8%8A%E7%9A%84%E9%9B%BB%E8%85%A6%E8%A6%8F%E6%A0%BC%E9%9C%80%E6%B1%82)。MAA 目前會嘗試自動讀取藍疊模擬器配置檔案內的連接埠號碼，若該功能失效、有分身多開需求或安裝了多個模擬器核心，請參考 [連線設定](../connection.html#bluestacks-藍疊模擬器-hyper-v-每次啟動連接埠都不一樣) 進行修改。由於 Hyper-V 以管理員身分執行，如自動關閉模擬器、自動偵測連線等不涉及 ADB 的操作同樣需要以系統管理員身分執行 MAA。',
    },
    ...shuffleArray([
        {
            name: 'Windows Subsystem for Android™ (WSA)',
            link: 'https://docs.microsoft.com/zh-tw/windows/android/wsa/',
            note: '支援 2211 及更新的 WSA 建置，相容官方 Android 11 / 12L / 13 等 WSA 建置（微軟已於 2025.3.5 停止對 WSA 的支援），以及部分第三方建置。\n\n- 詳細設定見 [自訂連線](../connection.html) 中的 `WSA 視窗截圖增強模式`。\n- 在 `設定` - `連線設定` 中選擇連線類型 `WSA`（或使用 `自動偵測連線`），開啟 `啟用 WSA 視窗截圖增強` 並將 `觸控模式` 設為 `WSA 增強觸控`；WSA 2203 或更舊版本可繼續選擇 `WSA 舊版本`。\n- 連線或操作時若遊戲視窗不是 16:9、處於最大化或低於 `1280x720`，MAA 會自動退出最大化並調整為 `1280x720`（顯示器工作區不足 `1280x720` 時跳過自動調整）；已經是 16:9 且不低於 720p 的視窗會保持原有尺寸。\n- 任務執行過程中請勿最小化遊戲視窗，盡量避免被其他 Android 應用覆蓋。',
        },
        {
            name: '騰訊應用寶',
            link: 'https://sj.qq.com/',
            note: '支援 5.10.56.xx 之後的版本。在 `設定` - `連線設定` 中選擇 `應用寶模擬器` 連線配置。已知相容 Hyper-V。\n\n- ADB 連接埠為 `127.0.0.1:5555`。\n- ADB 路徑範例：`C:\\Program Files\\Tencent\\Androws\\Application\\版本號\\adb.exe`。\n\n- 需要先在應用寶中 [開啟 ADB 除錯](https://sj.qq.com/faq/3878)。',
        },
        {
            name: '夜神模擬器 (NoxPlayer)',
            link: 'https://www.yeshen.com/',
            note: '完美支援，但測試較少。已知相容 Hyper-V。',
        },
        {
            name: '逍遙模擬器',
            link: 'https://www.xyaz.cn/',
            note: '完美支援，但測試較少。',
        },
    ]),
];

const partiallySupport = shuffleArray([
    {
        name: 'MuMu 模擬器 6',
        link: 'https://mumu.163.com/update/win/',
        note: '自 MAA v5.1.0 起放棄支援，網易已於 2023.8.15 停止維護。\n\n- 不再支援自動偵測連線，需使用通用連線配置，並手動設定 ADB 路徑與連線位址。\n- 需要在 `設定` - `連線設定` 中執行 `強制替換 ADB`，才能使用 Minitouch, MaaTouch 等高效觸控模式。\n- 需要使用管理員權限執行 MAA 才能使用 ｢完成後退出模擬器｣ 相關功能。\n- 不支援使用 MuMu 6 預設的幾個特殊解析度，需要改為 `1280x720`、`1920x1080` 等 16:9 比例。\n- MuMu 6 分身多開使用的是同一個 ADB 連接埠，因此無法支援多開的 MuMu 6。',
    },
    {
        name: 'AVD',
        link: 'https://developer.android.com/studio/run/managing-avds',
        note: '理論支援。\n- 從 Android 10 開始，Minitouch 在 SELinux 為 `Enforcing` 模式時不再可用，請切換至其他觸控模式，或將 SELinux **臨時**切換為 `Permissive` 模式。\n- AVD 是為開發除錯而生的，更建議使用其他為遊戲設計的模擬器。',
    },
    {
        name: 'Google Play 遊戲（開發者版本）',
        link: 'https://developer.android.com/games/playgames/emulator?hl=zh-tw',
        note: '理論支援。必須開啟 Hyper-V，且必須登入 Google 帳戶。\n\n- 需要使用 [自訂連線](../connection.html) 的方式來連線，ADB 連接埠為 `6520`。\n- 由於 Android 10 及更新版本的 SELinux 策略，Minitouch 無法正常工作，請切換到其他觸控模式。\n- 每次啟動模擬器後的首次連線都會失敗，需勾選 `連線失敗後嘗試關閉並重啟 ADB`。',
    },
]);

const notSupport = shuffleArray([
    {
        name: 'Google Play 遊戲',
        link: 'https://play.google.com/googleplaygames',
        note: '不支援，[一般玩家版客戶端](https://developer.android.com/games/playgames/pg-emulator?hl=zh-tw#installing-game-consumer)無法連線 ADB。',
    },
]);

const md = new MarkdownIt();
md.use(MarkdownItAnchor);

const fullySupportHtml = md.render(fullySupport.map(simulator => `
### ✅ ${simulator.link ? `[${simulator.name}](${simulator.link})` : simulator.name}
${simulator.note}
`).join(''));
const partiallySupportHtml = md.render(partiallySupport.map(simulator => `
### ⚠️ ${simulator.link ? `[${simulator.name}](${simulator.link})` : simulator.name}
${simulator.note}
`).join(''));
const notSupportHtml = md.render(notSupport.map(simulator => `
### 🚫 ${simulator.link ? `[${simulator.name}](${simulator.link})` : simulator.name}
${simulator.note}
`).join(''));
</script>

## ✅ 完美支援

<ClientOnly><div v-html="fullySupportHtml"></div></ClientOnly>

## ⚠️ 部分支援

<ClientOnly><div v-html="partiallySupportHtml"></div></ClientOnly>

## 🚫 不支援

<ClientOnly><div v-html="notSupportHtml"></div></ClientOnly>
