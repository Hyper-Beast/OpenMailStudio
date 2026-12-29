# OpenMailStudio — 免費 OST、PST 檢視器與 OST 轉 PST 工具

[English](../../README.md) · [简体中文](../../docs/i18n/README.zh-CN.md) · **繁體中文** · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio 是一款**完全免費、開放原始碼**的 Windows x64 郵件檢視器與 OST 轉 PST 工具。無須安裝 Outlook、登入信箱或上傳檔案，即可離線開啟 OST、PST、MSG 和 EML。

[隱私權說明](../../store/windows/privacy.md) · [回報問題](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ 自願贊助 OpenMailStudio 的開發 · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![預覽 HTML 郵件](../../docs/screenshots/02-message.png)

## 原本的 Exchange 帳戶已刪除，還能開啟 OST 或舊的 PST 備份嗎？

可以。直接用 OpenMailStudio 開啟本機副本，無須安裝 Outlook 或登入原帳戶。支援 Unicode OST（含 4 KiB 分頁的 v36）和 Unicode PST（512 位元組分頁的 v23），不支援舊式 ANSI PST。只能讀取本機已有的內容，無法取回僅存於伺服器的郵件。

匯出郵件沒有數量配額，單一附件上限為 150 MiB。 [搜尋與匯出實測（英文）](../verification.md#what-did-the-tests-show) · [命令列轉換工具 OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## 快速入門

完整解壓縮 ZIP，執行 **OpenMailStudio.exe**。介面需要 Microsoft Edge WebView2 Runtime。請保留備份並開啟封存檔的副本。所有螢幕擷取畫面皆使用英文介面和虛構資料。

## 所有功能都免費嗎？

是的。所有功能完全免費，未來也沒有收費計畫。沒有試用期限、付費解鎖或訂閱，無須註冊產品帳號。贊助完全自願。本機 MCP 服務也免費。

## 沒有 Outlook 能預覽哪些內容？

閱讀含表格和內嵌圖片的 HTML 回信，在獨立視窗開啟內嵌郵件，檢視連絡人、群組、約會和會議。放大圖片後，可用 Windows 本機 OCR 複製文字，辨識語言取決於已安裝的語言套件。

### 郵件排版與傳統版 Outlook 相比如何？

OpenMailStudio 的郵件顯示引擎在早期開發時做過三輪比對測試，以傳統版 Outlook 為參照，共抽取 **6,100 筆郵件樣本**。本機視覺模型將 **9,257 對截圖**各檢查兩次，第二次對調圖片順序。長郵件可能分段，各輪樣本也可能重複，無法依此推算排版準確率。

[查看四組並排截圖及歷次測試結果（英文）](../verification.md#classic-outlook-rendering-tests)

## 如何同時搜尋多個 OST 和 PST？

在**多信箱搜尋**中加入封存檔，搜尋寄件者、收件者和主旨，也可啟用內文搜尋。依資料夾、日期、已讀狀態或附件名稱篩選，儲存條件供日後使用。離線快取不完整時，請查看未能檢查的郵件數量。

## 如何將郵件另存為 EML、MSG 或 PDF？

在一封或多封郵件上按右鍵，可分別儲存或合併成一份 PDF。PDF 可內嵌可讀取的附件，分享前請先檢查。在資料夾上按右鍵可匯出 EML 或 MSG，並選擇是否包含子資料夾。

[![郵件另存新檔](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## 如何批次擷取附件並移除重複檔案？

在**附件中心**輸入 `*.pdf -draft`，排除檔名含 draft 的 PDF。依類型、寄件者或日期篩選，開啟原始郵件，依寄件者分類儲存，自訂檔名並略過內容相同的檔案。清單可匯出為 CSV。搜尋範圍僅含檔名和郵件中繼資料，單一附件上限為 150 MiB。

[![附件中心](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## 如何免費將 OST 轉換為 PST？

轉換整個信箱，或依資料夾、日期、寄件者和關鍵字選取郵件。寫入新 PST 後查看報告。若要繼續轉換，請保留工作檔，並維持原始來源、設定與目的地不變。轉換無法補回本機快取中缺少的郵件。

## 能檢查、修復、分割和合併 PST 嗎？

可執行唯讀檢查，或掃描損毀的 PST，將通過驗證的郵件另存到新 PST。可能只能復原部分內容。可依日期、資料夾或大小分割，也可合併多個封存檔並選擇略過重複郵件。寫入前能預覽計畫。

## 不安裝 Outlook，如何從損毀的 OST 或 PST 復原郵件？

在首頁開啟[**PST / OST 復原**](../usage.md#recover-messages-to-a-new-pst)，選取檔案副本。掃描在本機免費執行，結果另存為新的 PST，原始檔案保持不變。

- **嚴格修復 · PST** 只沿著已驗證的索引尋找郵件。修復 PST 時建議先試這個模式。
- **深度復原** 適用於索引損毀或遺失的 OST 和 PST。程式會掃描仍然完整的資料區塊。若顯示郵件關聯是由程式推斷的，請核對資料夾和附件。

### 能找回 OST 或 PST 中已刪除的郵件嗎？

**復原已刪除郵件** 會尋找目前資料夾清單中沒有的郵件，並將結果另存至 `Possibly deleted` 資料夾。其中可能包含舊副本。已被覆寫的資料、從未快取到 OST 的郵件無法從該檔案復原。若郵件不完整，可選擇另存可讀的內文，略過附件和收件者表格。

### 深度復原與 OST/PST Studio 的實測結果如何？

我們重新開啟 **31 個測試案例**（25 個 PST、6 個 OST）的輸出檔案，逐封與原始郵件比對。OpenMailStudio [原始碼建置版](../verification.md#source-build-retest)在 **11 個案例**中找回更多與原件相符的郵件，其餘 **20 個**與 OST/PST Studio 持平。已發行的 1.1.0 版另列。

| 每個案例中與原始郵件相符的結果 | OpenMailStudio · 原始碼建置版 · 深度復原 | OpenMailStudio 1.1.0 · 深度復原 | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| 全部相符 | 31 | 25 | 20 |
| 部分相符 | 0 | 6 | 6 |
| 皆不相符 | 0 | 0 | 5 |

這些案例來自 4 份原始檔案，包含對照樣本和不同損毀情況的副本。結果無法用來估算已刪除郵件的復原率。 [查看全部 31 個案例與測試方法（英文）](../verification.md#ost-and-pst-recovery-comparison)

## AI 助理能搜尋我的郵件嗎？

[查看 AI 設定指南與對話範例（英文）](../mcp-local.md)

> 用 OpenMailStudio 在 `D:\Mail\sample.pst`中找出上個月收到的 PDF 附件，先只告訴我數量。

在 MCP 中分別授權 Codex、Claude Desktop 或 DeepSeek Harness，即可查詢封存檔、匯出結果、檢視工作及撤銷授權。已授權的用戶端能讀取有權存取的封存檔，包括尚未開啟的檔案，也可能向服務商傳送資料。一般閱讀和轉換都在本機完成，無須 AI。

## 使用第三方 AI 需要付費嗎？

使用 OpenMailStudio 無須連接 AI。若自行連接第三方 AI 用戶端，服務商可能收取訂閱費或依 Token 用量計費。OpenMailStudio 不提供 AI 額度。

## 功能畫面

| 跨信箱搜尋郵件 | 跨信箱搜尋附件 |
| --- | --- |
| [![跨信箱搜尋郵件](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![跨信箱搜尋附件](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| 批次匯出郵件 | 匯出資料夾 |
| --- | --- |
| [![批次匯出郵件](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![匯出資料夾](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| 尋找 PDF 和圖片 | 批次儲存附件並略過重複項目 |
| --- | --- |
| [![尋找 PDF 和圖片](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![批次儲存附件並略過重複項目](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST 轉 PST | PST 修復 |
| --- | --- |
| [![OST 轉 PST](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![PST 修復](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| 首頁 | 搜尋條件 |
| --- | --- |
| [![首頁](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![搜尋條件](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## 建置與測試

安裝 Visual Studio 2022 或 2026 的 C++ 桌面開發工具、Windows SDK、CMake、Python 3.11+、Node.js 22.12+ 和 WebView2 Runtime。將 Microsoft.Web.WebView2 NuGet SDK 解壓縮到下列目錄，在存放庫根目錄使用 PowerShell 執行。

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[使用指南](../../docs/usage.md) · [設定 MCP](../../docs/mcp-local.md) · [MCP 工具](../../docs/mcp-server.md) · [開發說明](../../DEVELOPMENT.md) · [轉換引擎](../../engine/README.md)

## 授權條款

本應用程式與整合引擎採用 GPL-3.0-only 授權，不提供擔保。 [GPL-3.0-only](../../LICENSE) · [第三方聲明](../../THIRD_PARTY_NOTICES.txt)
