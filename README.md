# OpenMailStudio — Free OST and PST viewer for Windows

**English** · [简体中文](docs/i18n/README.zh-CN.md) · [繁體中文](docs/i18n/README.zh-TW.md) · [日本語](docs/i18n/README.ja-JP.md) · [한국어](docs/i18n/README.ko-KR.md) · [Deutsch](docs/i18n/README.de-DE.md) · [Français](docs/i18n/README.fr-FR.md) · [Español](docs/i18n/README.es-ES.md) · [Italiano](docs/i18n/README.it-IT.md) · [Português (Brasil)](docs/i18n/README.pt-BR.md)

OpenMailStudio is a **completely free, open-source** email viewer and OST to PST converter for Windows x64. Open OST, PST, MSG and EML files offline without Outlook, a mailbox login or an upload.

**[Download the portable ZIP](https://github.com/Hyper-Beast/OpenMailStudio/releases/download/v1.0.0/OpenMailStudio-1.0.0-x64.zip)** · [All releases](https://github.com/Hyper-Beast/OpenMailStudio/releases) · [Privacy](store/windows/privacy.md) · [Report an issue](https://github.com/Hyper-Beast/OpenMailStudio/issues)

**[Download the offline ZIP with WebView2](https://github.com/Hyper-Beast/OpenMailStudio/releases/download/v1.0.0/OpenMailStudio-1.0.0-x64-with-WebView2.zip)** — For PCs without an installed runtime. [Windows 10 instructions](docs/WebView2-README.md)

**[How to search your email with AI](docs/mcp-local.md)** — Connect ChatGPT (Codex), Claude Desktop or DeepSeek Harness and try the sample prompts.

![HTML email preview](docs/screenshots/02-message.png)

## Getting started

Extract the entire ZIP to a new local folder and run **OpenMailStudio.exe**. The standard ZIP uses the installed WebView2 Runtime. The offline ZIP uses the included `WebView2` folder, which must stay beside the executable and does not update itself. Keep a backup and open a copy of your archive. All screenshots use fictional data in the English interface.

## Is every feature really free?

Yes. All features are completely free, and we have no plans to charge for them. There is no trial period, paid upgrade, subscription or product account. Donations are optional. The local MCP server is free too.

## What can I preview without Outlook?

Read HTML replies with tables and inline images, open attached messages in a separate window, and view contacts, groups, appointments and meetings. Zoom in on an image and copy text with local Windows OCR. Recognition depends on installed languages.

## How do I search multiple OST and PST files?

Add archives to **Multi-Mailbox Search**. Search senders, recipients and subjects, or enable body search. Filter by folder, date, read status or attachment name. Save criteria for reuse. Check the count of messages skipped when the offline cache is incomplete.

## How do I save emails as EML, MSG or PDF?

Right-click one or more messages. Save separate files or combine the selection into one PDF. PDFs can contain readable attachments, so check before sharing. Right-click a folder to export EML or MSG and optionally include subfolders.

[![Save email as](docs/screenshots/11-save-as.png)](docs/screenshots/11-save-as.png)

## Can I extract attachments in bulk and skip duplicates?

In **Attachment Center**, try `*.pdf -draft` to exclude drafts. Filter by file type, sender or date, open the original message, group files by sender, rename them and skip identical content. Export the inventory as CSV. Search covers filenames and mail metadata only. The per-attachment limit is 150 MiB.

[![Attachment Center](docs/screenshots/08-attachments.png)](docs/screenshots/08-attachments.png)

## How do I convert OST to PST for free?

Choose the whole mailbox or select folders, dates, senders and keywords. Write to a new PST and check the report. To resume, keep the working files, original inputs, settings and destination unchanged. Conversion cannot recreate mail missing from the local cache.

## Can I check, repair, split or merge PST files?

Run a read-only check or scan a damaged PST and save verified messages to a new PST. Recovery can be partial. Split by date, folder or size, or merge archives with optional duplicate skipping. Preview the plan before writing.

## Can an AI assistant search my mail?

Open **MCP service** in the sidebar and authorize a trusted client. Follow the [AI setup guide](docs/mcp-local.md) for your client, then try this prompt with your own mailbox path.

> Use OpenMailStudio to find PDF attachments I received last month in `D:\Mail\sample.pst`. Give me just the count for now.

You can ask follow-up questions, export matches and check job progress in the same conversation. Authorized clients can read accessible archives even when closed and may send data to their providers. Revoke access from **MCP service**. Ordinary viewing and conversion run locally without AI.

## Do I need to pay for a third-party AI service?

No AI service is required to use OpenMailStudio. If you connect an AI client, its provider may charge for a subscription or token usage. OpenMailStudio includes no AI credits.

## Screenshots

| Search multiple mailboxes | Search attachments across mailboxes |
| --- | --- |
| [![Search multiple mailboxes](docs/screenshots/12-multi-mail.png)](docs/screenshots/12-multi-mail.png) | [![Search attachments across mailboxes](docs/screenshots/13-multi-attachments.png)](docs/screenshots/13-multi-attachments.png) |

| Batch email export | Export a folder |
| --- | --- |
| [![Batch email export](docs/screenshots/03-batch-export.png)](docs/screenshots/03-batch-export.png) | [![Export a folder](docs/screenshots/04-folder-export.png)](docs/screenshots/04-folder-export.png) |

| Find PDFs and images | Save and deduplicate attachments |
| --- | --- |
| [![Find PDFs and images](docs/screenshots/09-attachment-search.png)](docs/screenshots/09-attachment-search.png) | [![Save and deduplicate attachments](docs/screenshots/10-attachment-save.png)](docs/screenshots/10-attachment-save.png) |

| OST to PST | PST repair |
| --- | --- |
| [![OST to PST](docs/screenshots/05-conversion.png)](docs/screenshots/05-conversion.png) | [![PST repair](docs/screenshots/06-pst-repair.png)](docs/screenshots/06-pst-repair.png) |

| Home | Search filters |
| --- | --- |
| [![Home](docs/screenshots/01-home.png)](docs/screenshots/01-home.png) | [![Search filters](docs/screenshots/07-search.png)](docs/screenshots/07-search.png) |

## Build and test

Install Visual Studio 2022 or 2026 with Desktop development with C++, Windows SDK, CMake, Python 3.11+, Node.js 22.12+ and WebView2 Runtime. Extract the Microsoft.Web.WebView2 NuGet SDK into the directory below. Run in PowerShell from the repository root.

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix frontend
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio
npm.cmd --prefix frontend test
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
.\build\OpenMailStudio\Release\OpenMailStudio.exe
```

To package the standard ZIP, run the command below with a fresh output directory. To also build the offline ZIP, append `--webview2 "C:\path\to\runtime"` and point it at the extracted [Microsoft x64 Fixed Version Runtime](https://developer.microsoft.com/en-us/microsoft-edge/webview2/) folder containing `msedgewebview2.exe`. Verify the Microsoft signature on the CAB before extracting it.

```powershell
python scripts/package_portable.py --build-dir build/OpenMailStudio --output-dir build/portable
```

[User guide](docs/usage.md) · [MCP setup](docs/mcp-local.md) · [MCP tools](docs/mcp-server.md) · [Development](DEVELOPMENT.md) · [Engine](engine/README.md)

## License

The application and integrated engine are distributed under GPL-3.0-only, without warranty. [GPL-3.0-only](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.txt)
