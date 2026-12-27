---
order: 9
icon: mdi:expansion-card
---

# OpenVINO 加速バックエンド（実験的）

MAA は Intel OpenVINO をオプションの推論バックエンドとしてサポートし、ONNX セッションと OCR を高速化できます。Windows x64 では CPU、NPU、Hybrid モードを利用できます。Linux x64 では現在、CPU モードのみをサポートしています。

## モード

- CPU：OCR と ONNX セッションの両方を OpenVINO CPU で実行
- NPU：両方を Intel NPU で実行。動作する NPU ドライバーが必要
- Hybrid（CPU+NPU）：OCR は OpenVINO CPU、ONNX セッションは NPU で実行。NPU は ONNX セッションのみを加速し、全体を加速するわけではありません

## 有効化

｢設定 - パフォーマンス設定｣ で推論バックエンドを OpenVINO にし、デバイスを選択します。起動時にデバイス能力を検出し、選択したバックエンドが利用できない場合は利用可能な推論バックエンドにフォールバックします。拡張パックが未導入の場合、OpenVINO 項目は一覧に表示されたまま無効（グレーアウト）となり、拡張パック未検出の案内が表示されます。拡張パックが存在しても `manifest.json` の欠落・破損、ABI の不一致、ランタイムコンポーネントの読み込み失敗がある場合は利用不可として扱われ、自動的にフォールバックします。詳細はログに記録されます。

## 依存関係と拡張パック

MAA を終了し、バージョンとプラットフォームに合う公式パッケージをインストールしてください。拡張は MAA のプロセス内で実行されます。

メインのリリースには OpenVINO ランタイムが含まれず、`MaaCore` および `onnxruntime_maa` にも OpenVINO / TBB への依存はありません。GitHub Release から独立した拡張パック `MAA-OpenVINO-<tag>-<platform>.zip`（Linux では `.tar.gz`）を入手してください：

1. アーカイブを MAA のルートディレクトリに展開し、`MaaCore.dll`（Linux は `libMaaCore.so`）と同階層に `extensions/openvino/` が配置されるようにします
2. MAA を再起動します

拡張パックには `MaaOpenVino.dll`（`libMaaOpenVino.so`）、`manifest.json`、`plugins.xml` および最小構成の CPU/NPU + ONNX ランタイム（`openvino.dll`、`openvino_onnx_frontend.dll`、`openvino_intel_cpu_plugin.dll`、`openvino_intel_npu_plugin.dll`、`openvino_intel_npu_compiler.dll`、`tbb12.dll`、`tbbbind_2_5.dll`）のみが含まれます。リリーススクリプトは `*.pdb` などのデバッグファイルを除外します。`MaaCore.dll` や `onnxruntime_maa.dll` を上書きすることはありません。メインパッケージの完全更新では、管理対象の `extensions/openvino` ディレクトリを削除して置き換えるため、古い拡張がメインプログラムとバージョン不一致のまま残ることはありません。`extensions/` 配下の他のバックエンドディレクトリは保持されます。メインパッケージには OpenVINO 拡張が含まれないため、完全更新後は更新後のメインプログラムに合う拡張パックを再インストールしてください。OTA 更新は `extensions/` を変更しません。

Linux では、拡張とランタイムに `libMaaOpenVino.so`、`libopenvino.so*`、`libopenvino_onnx_frontend.so*`、`libopenvino_intel_cpu_plugin.so*`、`libopenvino_intel_npu_plugin.so*`、`libopenvino_intel_npu_compiler.so*`、`libtbb.so*`、`libtbbbind*.so*` という共有ライブラリ名を使用します。Linux の manifest では `preload` を空配列にします。

`MaaOpenVino` は独立した `EXCLUDE_FROM_ALL` ビルドターゲットであり、メインパッケージの `cmake --install` では `extensions/openvino` を生成しません。拡張パックはリリースパイプラインが明示的にビルドして個別にパッケージします。

## 制限事項

- NPU および Hybrid モードには Intel NPU ドライバーが必要です。WSL2 の NPU プレビュー機能には現在対応していません。
- 実験的：一部のモデルやドライバーバージョンでは互換性がなく、CPU にフォールバックする場合があります
- プローブがタイムアウトした場合、または破棄された NPU オブジェクトがしきい値に達した場合、プロセスは NPU を無効化して CPU にフォールバックします
- CPU は動的バッチを使用し、複数の候補を一度に推論できます。NPU は固定バッチ 1 のため、候補を 1 件ずつ推論します
