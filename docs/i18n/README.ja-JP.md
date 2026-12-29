# OpenMailStudio — 無料の OST・PST ビューアー兼 OST から PST への変換ツール

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · [繁體中文](../../docs/i18n/README.zh-TW.md) · **日本語** · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio は Windows x64 向けの**完全無料のオープンソース**メールビューアー兼 OST・PST 変換ツールです。Outlook のインストール、メールアカウントへのログイン、ファイルのアップロードは不要です。OST、PST、MSG、EML をオフラインで開けます。

[プライバシー](../../store/windows/privacy.md) · [問題を報告](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ OpenMailStudio の開発を支援する（任意） · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![HTML メールのプレビュー](../../docs/screenshots/02-message.png)

## Exchange アカウントを削除した後も OST や古い PST バックアップを開けますか？

はい。Outlook や元のアカウントは不要です。手元のコピーを直接開いてください。Unicode OST（4 KiB ページの v36 を含む）と Unicode PST（512 バイトページの v23）に対応しています。旧形式の ANSI PST や、サーバーにしか残っていないメールは読めません。

メールのエクスポート件数に制限はありません。添付ファイルの上限は 1 件あたり 150 MiB です。 [検索とエクスポートの実測結果（英語）](../verification.md#what-did-the-tests-show) · [コマンドライン変換ツール OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## 使い始めるには

ZIP をすべて展開し、**OpenMailStudio.exe** を実行します。画面の表示には Microsoft Edge WebView2 Runtime が必要です。バックアップを取り、アーカイブのコピーを開いてください。画面例はすべて英語版で、架空のデータを使用しています。

## すべての機能が無料ですか？

はい。全機能が完全に無料で、今後も有料化の予定はありません。試用期限、有料機能、サブスクリプションはなく、製品アカウントも不要です。寄付は任意です。ローカル MCP サーバーも無料です。

## Outlook なしで何を表示できますか？

表や埋め込み画像を含む HTML の返信を読み、添付メールを別ウィンドウで開き、連絡先、グループ、予定、会議を確認できます。画像を拡大し、Windows のローカル OCR で文字をコピーできます。認識言語はインストール済みの言語パックによって異なります。

### 従来版 Outlook と比べてメールの表示はどう違いますか？

OpenMailStudio が引き継いだ表示エンジンの開発時に、3 回のテストで延べ **6,100 件**のメールを従来版 Outlook と比較しました。ローカルの画像認識モデルが **9,257 組**のスクリーンショットを、順序を入れ替えて 2 回ずつ確認しました。長いメールは分割され、同じメールを別の回でも使うことがあるため、この集計から表示の一致率は算出できません。

[4 組の比較画像と過去のテスト結果を見る（英語）](../verification.md#classic-outlook-rendering-tests)

## 複数の OST と PST をまとめて検索するには？

**複数メールボックス検索**にアーカイブを追加します。差出人、宛先、件名のほか、本文も検索できます。フォルダー、日付、既読状態、添付ファイル名で絞り込み、条件を保存して再利用できます。オフラインキャッシュが不完全な場合は、確認できなかった件数もご覧ください。

## メールを EML、MSG、PDF として保存するには？

メールを 1 通以上選んで右クリックします。個別に保存するか、まとめて 1 つの PDF にできます。読み取れる添付ファイルも PDF に埋め込まれるため、共有前に確認してください。フォルダーを右クリックすると、サブフォルダーを含めるか選んで EML または MSG に書き出せます。

[![名前を付けて保存](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## 重複を除いて添付ファイルを一括保存できますか？

**添付ファイルセンター**で `*.pdf -draft` と入力すると、名前に draft を含む PDF を除外できます。種類、差出人、日付で絞り込み、元のメールを開けます。差出人別の分類、名前の変更、同一内容のスキップ、一覧の CSV 出力に対応します。検索対象はファイル名とメールのメタデータです。上限は 1 ファイルあたり 150 MiB です。

[![添付ファイルセンター](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## OST を無料で PST に変換するには？

メールボックス全体、またはフォルダー、日付、差出人、キーワードで選んだメールを新しい PST に書き出し、レポートを確認します。再開する場合は作業ファイルを残し、入力、設定、出力先を変えないでください。キャッシュにないメールは復元できません。

## PST の検査、修復、分割、結合はできますか？

読み取り専用で検査できます。破損した PST をスキャンして検証済みのメールを新しい PST に保存できますが、すべてを復元できるとは限りません。日付、フォルダー、サイズで分割したり、重複を除いて結合したりできます。書き込み前に計画を確認できます。

## Outlook を使わずに破損した OST や PST からメールを復元できますか？

ホーム画面で [**PST / OST 復元**](../usage.md#recover-messages-to-a-new-pst) を開き、ファイルのコピーを選びます。すべての復元機能は無料です。スキャンは端末内で行われ、元のファイルを変更せずに結果を新しい PST に保存できます。

- **厳密な修復 · PST** は、検証できたインデックスの参照をたどります。PST が破損している場合は、まずこのモードを試してください。
- **詳細復元** は、インデックスが破損または消失した OST や PST から、読み取れるデータブロックを探します。関連付けを推定したという通知が出たら、フォルダーと添付ファイルを確認してください。

### OST や PST から削除したメールを復元できますか？

**削除メールの復元** は、現在のフォルダーに表示されないメールを探して `Possibly deleted` フォルダーに分けます。古いコピーが含まれる場合もあります。上書きされたデータや、OST に一度も保存されなかったメールは、そのファイルから復元できません。不完全なメールは、添付ファイルと受信者テーブルを除いて読める本文だけを別に保存することもできます。

### 詳細復元の結果は OST/PST Studio と比べてどうですか？

**31 件のテスト**（PST 25 件、OST 6 件）で出力ファイルを開き直し、元のメールと照合しました。[ソースからビルドした版](../verification.md#source-build-retest)で一致したメール数は OST/PST Studio より **11 件**で多く、**20 件**で同数でした。公開版 1.1.0 の結果は別に示します。

| 各テストで元のメールと一致した範囲 | OpenMailStudio · ソースからビルド · 詳細復元 | OpenMailStudio 1.1.0 · 詳細復元 | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| すべて一致 | 31 | 25 | 20 |
| 一部一致 | 0 | 6 | 6 |
| 一致なし | 0 | 0 | 5 |

テストには 4 つの元ファイルから作成した対照用データと、異なる箇所を破損させたコピーを使用しました。削除したメールの復元率は、この結果からは推定できません。 [全 31 件の結果とテスト方法（英語）](../verification.md#ost-and-pst-recovery-comparison)

## AI アシスタントから検索できますか？

[AI の設定手順と会話例（英語）](../mcp-local.md)

> OpenMailStudio で `D:\Mail\sample.pst`から先月受信した PDF 添付ファイルを探して、まずは件数だけ教えてください。

MCP で Codex、Claude Desktop、DeepSeek Harness を個別に承認すると、検索、結果の出力、ジョブの確認、承認の取り消しができます。承認済みのクライアントは開いていないアーカイブにもアクセスでき、提供元にデータを送る場合があります。通常の閲覧と変換は AI を使わずローカルで行えます。

## 外部の AI サービスには料金がかかりますか？

OpenMailStudio の利用に AI は不要です。AI クライアントを接続する場合、提供元が月額料金やトークン使用料を請求することがあります。AI の利用枠は付属しません。

## 画面例

| メールの横断検索 | 添付ファイルの横断検索 |
| --- | --- |
| [![メールの横断検索](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![添付ファイルの横断検索](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| 一括出力 | フォルダーの出力 |
| --- | --- |
| [![一括出力](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![フォルダーの出力](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| PDF と画像の検索 | 添付ファイルの重複を除いて保存 |
| --- | --- |
| [![PDF と画像の検索](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![添付ファイルの重複を除いて保存](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST から PST へ変換 | PST 修復 |
| --- | --- |
| [![OST から PST へ変換](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![PST 修復](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| ホーム | 検索条件 |
| --- | --- |
| [![ホーム](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![検索条件](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## ビルドとテスト

Visual Studio 2022 または 2026 の C++ デスクトップ開発ツール、Windows SDK、CMake、Python 3.11 以上、Node.js 22.12 以上、WebView2 Runtime をインストールします。Microsoft.Web.WebView2 NuGet SDK を下記の場所に展開し、リポジトリのルートから PowerShell で実行します。

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[使い方](../../docs/usage.md) · [MCP 設定](../../docs/mcp-local.md) · [MCP ツール](../../docs/mcp-server.md) · [開発](../../DEVELOPMENT.md) · [変換エンジン](../../engine/README.md)

## ライセンス

アプリケーションと内蔵エンジンは GPL-3.0-only の下で無保証で提供されます。 [GPL-3.0-only](../../LICENSE) · [第三者の権利表示](../../THIRD_PARTY_NOTICES.txt)
