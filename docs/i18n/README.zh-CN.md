# OpenMailStudio — 免费 OST、PST 查看器和 OST 转 PST 工具

[English](../../README.md) · **简体中文** · [繁體中文](../../docs/i18n/README.zh-TW.md) · [日本語](../../docs/i18n/README.ja-JP.md) · [한국어](../../docs/i18n/README.ko-KR.md) · [Deutsch](../../docs/i18n/README.de-DE.md) · [Français](../../docs/i18n/README.fr-FR.md) · [Español](../../docs/i18n/README.es-ES.md) · [Italiano](../../docs/i18n/README.it-IT.md) · [Português (Brasil)](../../docs/i18n/README.pt-BR.md)

OpenMailStudio 是一款**完全免费、开源**的 Windows x64 邮件查看器和 OST 转 PST 工具。无需安装 Outlook、登录邮箱或上传文件，即可离线打开 OST、PST、MSG 和 EML。

[隐私说明](../../PRIVACY.md) · [反馈问题](https://github.com/Hyper-Beast/OpenMailStudio/issues)

❤️ 自愿赞助 OpenMailStudio 的开发 · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![HTML 邮件预览](../../docs/screenshots/02-message.png)

## 原 Exchange 账号已删除，还能打开 OST 或旧 PST 备份吗？

可以。用 OpenMailStudio 直接打开本地副本，无需安装 Outlook 或登录原账号。支持 Unicode OST（包括 4 KiB 页的 v36）和 Unicode PST（512 字节页的 v23），不支持旧版 ANSI PST。只能读取已缓存的内容，无法找回仅保存在服务器上的邮件。

导出邮件没有数量配额，单个附件上限为 150 MiB。 [搜索和导出实测（英文）](../verification.md#what-did-the-tests-show) · [命令行转换工具 OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage)

## 快速开始

完整解压 ZIP，运行 **OpenMailStudio.exe**。界面需要 Microsoft Edge WebView2 Runtime。请保留备份，打开归档副本。所有截图均为英文界面，数据全部虚构。

## 所有功能都免费吗？

是的。所有功能完全免费，未来也没有收费计划。没有试用期限、付费解锁或订阅，无需注册产品账号。赞助完全自愿。本地 MCP 服务也免费。

## 没有 Outlook 能预览哪些内容？

阅读带表格和内嵌图片的 HTML 回复，在独立窗口打开嵌入邮件，查看联系人、联系人组、约会和会议。放大图片后，可用 Windows 本地 OCR 复制文字，识别语言取决于已安装的语言包。

### 邮件排版与经典版 Outlook 相比如何？

OpenMailStudio 的邮件渲染器在早期开发时做过三轮对比测试，以经典版 Outlook 为参照，共抽取 **6,100 个邮件样本**。本地视觉模型对 **9,257 对截图**各检查两次，第二次交换图片顺序。长邮件可能分段，各轮样本也可能重复。这些数字反映测试规模，不能据此计算还原率。

[查看四组同一封邮件的并排截图及历史测试数据（英文）](../verification.md#classic-outlook-rendering-tests)

## 怎样同时搜索多个 OST 和 PST？

在**多邮箱搜索**中添加归档，搜索发件人、收件人和主题，也可启用正文搜索。按文件夹、日期、已读状态或附件名筛选，保存条件供下次使用。离线缓存不完整时，注意查看未能检查的邮件数。

## 如何将邮件另存为 EML、MSG 或 PDF？

右键点击一封或多封邮件，可分别保存，或把选中邮件合并为一份 PDF。PDF 可嵌入可读取的附件，分享前请检查。右键文件夹可批量导出 EML 或 MSG，并可选择包含子文件夹。

[![邮件另存为](../../docs/screenshots/11-save-as.png)](../../docs/screenshots/11-save-as.png)

## 怎样批量提取附件并去重？

在**附件中心**输入 `*.pdf -draft`，排除文件名含 draft 的 PDF。按类型、发件人或日期筛选，打开原邮件，按发件人分目录保存，自定义命名并跳过内容相同的文件。清单可导出为 CSV。搜索范围仅含文件名和邮件元数据，单个附件上限为 150 MiB。

[![附件中心](../../docs/screenshots/08-attachments.png)](../../docs/screenshots/08-attachments.png)

## 如何免费将 OST 转换为 PST？

转换整个邮箱，或按文件夹、日期、发件人和关键词选择邮件。写入新 PST 后查看报告。续转需保留工作文件，并保持原始输入、设置及目标不变。本地缓存中缺失的邮件无法通过转换补回。

## 可以检查、修复、拆分和合并 PST 吗？

可进行只读检查，或扫描损坏的 PST，将验证通过的邮件另存到新 PST。可能只能恢复部分内容。可按日期、文件夹或大小拆分，也可合并多个归档并选择跳过重复邮件。写入前可预览计划。

## 不安装 Outlook，怎么从损坏的 OST 或 PST 中恢复邮件？

在首页打开[**PST / OST 恢复**](../usage.md#recover-messages-to-a-new-pst)，选择文件副本。所有恢复模式都免费。扫描在本机进行，结果另存为新 PST，不会改动原文件。

- **严格修复 · PST** 只沿已验证的索引查找邮件。修复 PST 时建议先试这个模式。
- **深度恢复** 适用于索引损坏或丢失的 OST 和 PST。程序会扫描仍完好的数据块。如果提示已推断邮件关联，请核对文件夹和附件。

### 能找回 OST 或 PST 中已删除的邮件吗？

**已删除邮件恢复** 会查找当前文件夹中不再列出的邮件，结果单独放在 `Possibly deleted` 文件夹中。其中可能包含旧副本。已经被覆盖的数据、从未缓存到 OST 的邮件都无法从该文件找回。

使用**深度恢复**或**已删除邮件恢复**时，对于不完整的邮件，可选择单独保留可读正文，省略附件和收件人表。

### 深度恢复和 OST/PST Studio 的实测结果如何？

我们重新打开 **31 个测试用例**（25 个 PST、6 个 OST）的输出文件，逐封与原件核对。OpenMailStudio [源码构建版](../verification.md#source-build-retest)在 **11 个用例**中找回了更多与原件匹配的邮件，其余 **20 个**与 OST/PST Studio 持平。已发布的 1.1.0 版单独列出。

| 按邮件匹配情况统计用例数 | OpenMailStudio · 源码构建版 · 深度恢复 | OpenMailStudio 1.1.0 · 深度恢复 | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| 全部匹配 | 31 | 25 | 20 |
| 部分匹配 | 0 | 6 | 6 |
| 无匹配 | 0 | 0 | 5 |

这些用例来自 4 份源文件，包含对照样本和不同损坏方式的副本。结果无法用来估算已删除邮件的找回率。 [查看全部 31 项结果和测试方法（英文）](../verification.md#ost-and-pst-recovery-comparison)

## AI 助手能搜索我的邮件吗？

[查看 AI 设置指南和对话示例（英文）](../mcp-local.md)

> 用 OpenMailStudio 在 `D:\Mail\sample.pst`里查找上个月收到的 PDF 附件，先只告诉我数量。

在 MCP 中分别授权 Codex、Claude Desktop 或 DeepSeek Harness，即可查询归档、导出结果、检查任务并撤销授权。获授权的客户端能读取有权访问的归档，包括未打开的文件，也可能向服务商发送数据。常规阅读和转换在本机完成，无需 AI。

## 使用第三方 AI 需要付费吗？

使用 OpenMailStudio 无需接入 AI。若自愿连接第三方 AI 客户端，服务商可能收取订阅费或按 Token 用量计费。OpenMailStudio 不提供 AI 额度。

## 功能截图

| 跨邮箱搜索邮件 | 跨邮箱查找附件 |
| --- | --- |
| [![跨邮箱搜索邮件](../../docs/screenshots/12-multi-mail.png)](../../docs/screenshots/12-multi-mail.png) | [![跨邮箱查找附件](../../docs/screenshots/13-multi-attachments.png)](../../docs/screenshots/13-multi-attachments.png) |

| 批量导出邮件 | 导出文件夹 |
| --- | --- |
| [![批量导出邮件](../../docs/screenshots/03-batch-export.png)](../../docs/screenshots/03-batch-export.png) | [![导出文件夹](../../docs/screenshots/04-folder-export.png)](../../docs/screenshots/04-folder-export.png) |

| 查找 PDF 和图片 | 批量保存附件并去重 |
| --- | --- |
| [![查找 PDF 和图片](../../docs/screenshots/09-attachment-search.png)](../../docs/screenshots/09-attachment-search.png) | [![批量保存附件并去重](../../docs/screenshots/10-attachment-save.png)](../../docs/screenshots/10-attachment-save.png) |

| OST 转 PST | PST 修复 |
| --- | --- |
| [![OST 转 PST](../../docs/screenshots/05-conversion.png)](../../docs/screenshots/05-conversion.png) | [![PST 修复](../../docs/screenshots/06-pst-repair.png)](../../docs/screenshots/06-pst-repair.png) |

| 首页 | 搜索条件 |
| --- | --- |
| [![首页](../../docs/screenshots/01-home.png)](../../docs/screenshots/01-home.png) | [![搜索条件](../../docs/screenshots/07-search.png)](../../docs/screenshots/07-search.png) |

## 构建和测试

安装 Visual Studio 2022 或 2026 的 C++ 桌面开发工具、Windows SDK、CMake、Python 3.11+、Node.js 22.12+ 和 WebView2 Runtime。将 Microsoft.Web.WebView2 NuGet SDK 解压到下方目录，在仓库根目录用 PowerShell 运行。

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

[使用指南](../../docs/usage.md) · [配置 MCP](../../docs/mcp-local.md) · [MCP 工具](../../docs/mcp-server.md) · [开发说明](../../DEVELOPMENT.md) · [转换引擎](../../engine/README.md)

## 许可证

应用和集成引擎采用 GPL-3.0-only，不附带担保。 [GPL-3.0-only](../../LICENSE) · [第三方声明](../../THIRD_PARTY_NOTICES.txt)
