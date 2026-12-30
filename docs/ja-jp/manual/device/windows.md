---
order: 1
icon: ri:windows-fill
---

# Windows でのエミューレータ

以下のシミュレーターの順番は、ランダムに生成されたものであり、順不同である。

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

// Sort by [support for screenshot enhancement → perfect support → less testing].
const fullySupport = [
    ...shuffleArray([
        {
            name: 'MuMu Player',
            link: 'https://www.mumuplayer.com/',
            note: 'サポートされています、[スクリーンショット強化モード](../connection.html#mumu-スクリーンショット強化モード)の追加サポートもあります。 Hyper-Vとの互換性が確認されています。\n\n- “完了後にエミュレータを終了する”機能に異常が発生する場合がありますので、その場合はMuMu公式までご連絡ください。\n- 複数のインスタンスを開くには、MuMu Multiple OpenerのADBボタンから対応するインスタンスのポート情報を確認し、MAA設定-接続設定の接続アドレスのポート番号を対応するポートに変更する必要があります。\n- `ビデオメモリ使用ポリシー`を`リソース使用量が少ない`に設定しないでください。',
        },
        {
            name: 'LDPlayer',
            link: 'https://www.ldplayer.net/',
            note: 'サポートされています、[スクリーンショット強化モード](../connection.html#ldplayer-スクリーンショット強化モード)の追加サポートもあります。 Hyper-Vとの互換性が確認されています。\n\n- LDPlayer 9のインストーラーは、インストールプロセス中に自動的にHyper-Vをサイレントで無効にしますので、必要な場合は注意してください。',
        },
    ]),
    // keep internal sorting for bluestacks.
    {
        name: 'Bluestacks 5',
        link: 'https://www.bluestacks.com/ja/index.html',
        note: 'サポートされています。エミュレーターの `設定` - `上位設定` で `Android Debug Bridge`をONにする必要があります。\n\n- ネットワーク環境が悪い場合は [オフラインパッケージ](https://support.bluestacks.com/hc/zh-tw/articles/4402611273485-BlueStacks-5-%E9%9B%A2%E7%B7%9A%E5%AE%89%E8%A3%9D%E7%A8%8B%E5%BC%8F)をダウンロードしてください。\n- adbポート番号が不規則に変化し続け、起動するたびに同じでない場合は、お使いのコンピュータが [Hyper-V](https://support.bluestacks.com/hc/ja/articles/4415238471053-BlueStacks-5-Hyper-V%E3%81%8C%E6%9C%89%E5%8A%B9%E3%81%AB%E3%81%AA%E3%81%A3%E3%81%A6%E3%81%84%E3%82%8BWindows-10%E3%81%A8Windows-11%E3%81%AB%E3%81%8A%E3%81%91%E3%82%8B%E3%82%B7%E3%82%B9%E3%83%86%E3%83%A0%E8%A6%81%E4%BB%B6)を有効にしている可能性があります，\nこのような状況に対して、MAAはポート番号を自動的に取得する小さなバックドアを提供しています。この機能がは動作しません/複数のエミュレータが必要/複数のエミュレータコアがインストールされているの場合は [接続設定](../connection.html#bluestacksシミュレータ-hyper-v-起動ごとにポート番号が異なります) を参照して変更してください。Hyper-V は管理者として実行されるため、エミュレーターの自動シャットダウンや接続の自動検出など、adb を伴わない操作でも MAA を管理者として実行する必要があります。',
    },
    ...shuffleArray([
        {
            name: 'Windows Subsystem for Android™ (WSA)',
            link: 'https://learn.microsoft.com/ja-jp/windows/android/wsa/',
            note: '2211 以降の WSA ビルドに対応し、公式の Android 11 / 12L / 13 などの WSA ビルド（Microsoft は 2025年3月5日に WSA のサポートを終了）および一部のサードパーティビルドと互換性があります。\n\n- 詳細な手順は [カスタム接続](../connection.html) の `WSA ウィンドウスクリーンショット強化モード` を参照してください。\n- `設定` - `接続設定` で `接続構成` に `WSA` を選択し（または `接続自動認識` を使用）、`WSA ウィンドウスクリーンショット強化を有効にする` をオンにして `タッチモード` を `WSA タッチ` に設定してください。WSA 2203 以前の場合は `WSA (旧バージョン)` を選択してください。\n- 接続時または操作時にゲームウィンドウが最大化されている場合、16:9 ではない場合、または `1280x720` 未満の場合は自動的に `1280x720` へ調整されます（モニターの作業領域が `1280x720` 未満の場合は自動調整をスキップします）。すでに 16:9 かつ 720p 以上のウィンドウは元のサイズを維持します。\n- タスク実行中はゲームウィンドウを最小化せず、他の Android アプリに覆われないようにしてください。',
        },
        {
            name: 'テンセントアプリストア',
            link: 'https://sj.qq.com/',
            note: 'バージョン 5.10.56.xx 以降をサポートしています。`設定` - `接続設定` で `Androws` 接続設定を選択してください。Hyper-V との互換性が確認されています。\n\n- ADB ポートは `127.0.0.1:5555` です。\n- ADB パス例：`C:\\Program Files\\Tencent\\Androws\\Application\\バージョン番号\\adb.exe`。\n\n- 事前にアプリストアで [ADB デバッグを有効化](https://sj.qq.com/faq/3878) する必要があります。',
        },
        {
            name: 'NOX',
            link: 'https://www.yeshen.com/',
            note: 'サポートされています。',
        },
        {
            name: 'Nemu',
            link: 'https://www.xyaz.cn/',
            note: 'サポートされていますが、テストはあまり行われていません。',
        },
    ]),
];

const partiallySupport = shuffleArray([
    {
        name: 'MuMu エミュレーター 6',
        link: 'https://mumu.163.com/update/win/',
        note: 'MAAは v5.1.0 以降サポートを終了し、NetEaseによるメンテナンスも2023年8月15日をもって終了しました。\n\n- 自動接続検出がサポートされなくなり、汎用接続設定を使用し、ADBパスと接続アドレスを手動で設定する必要があります。\n- `設定` - `接続設定` で `ADBを強制的に置き換える` を実行する必要があり、Minitouch、MaaTouchなどの効率的なタッチモードを使用できます。\n- MAAを管理者権限で実行しないと、 ｢エミュレーター終了後に退出｣ 関連機能を使用できません。\n- MuMu 6のデフォルトの奇妙な解像度はサポートされておらず、`1280x720`、`1920x1080` などの16:9比率に変更する必要があります。\n- MuMu 6のマルチ起動は同じADBポートを使用しているため、マルチ起動のMuMu 6はサポートされていません。',
    },
    {
        name: 'AVD',
        link: 'https://developer.android.com/studio/run/managing-avds',
        note: '理論的なサポートされています。\n\n- Android 10 以降、SELinux が`Enforcing`モードの場合、Minitouch は使用できません、別のタッチモードに切り替えてください。または SELinux を **一時的に** `Permissive`モードに切り替え。\n- AVD はデバッグ用に構築されており、ゲーム用に設計された他のエミュレーターを使用することをおすすめします。',
    },
    {
        name: 'Google Play ゲーム（開発者）',
        link: 'https://developer.android.com/games/playgames/emulator?hl=zh-cn',
        note: '理論上サポートされています。Hyper-Vを有効にし、Googleアカウントにログインする必要があります。\n\n- [カスタム接続](../connection.html)を使用して接続する必要があり、ADBポートは `6520` です。\n- Android 10以降のSELinuxポリシーにより、Minitouchは正常に動作しないため、他のタッチモードに切り替えてください。\n- エミュレーターを起動した後の初回接続は毎回失敗するため、`接続失敗後にADBプロセスの再起動を試みる`をチェックする必要があります。',
    },
]);

const notSupport = shuffleArray([
    {
        name: 'Google Play Games',
        link: 'https://play.google.com/googleplaygames',
        note: 'サポートされていません。[消費者クライアント](https://developer.android.com/games/playgames/pg-emulator?hl=zh-cn#installing-game-consumer)は adb ポートを開きません。',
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

## ✅ 完全サポート

<ClientOnly><div v-html="fullySupportHtml"></div></ClientOnly>

## ⚠️ 一部分のみサポート

<ClientOnly><div v-html="partiallySupportHtml"></div></ClientOnly>

## 🚫 未サポート

<ClientOnly><div v-html="notSupportHtml"></div></ClientOnly>
