# OpenMailStudio — Free OST Viewer, PST Viewer and OST to PST Converter

**English** · [简体中文](docs/i18n/README.zh-CN.md) · [繁體中文](docs/i18n/README.zh-TW.md) · [日本語](docs/i18n/README.ja-JP.md) · [한국어](docs/i18n/README.ko-KR.md) · [Deutsch](docs/i18n/README.de-DE.md) · [Français](docs/i18n/README.fr-FR.md) · [Español](docs/i18n/README.es-ES.md) · [Italiano](docs/i18n/README.it-IT.md) · [Português (Brasil)](docs/i18n/README.pt-BR.md)

OpenMailStudio is a **free, open-source OST viewer, PST viewer and OST to PST converter for Windows x64**. Open a supported orphaned OST or an old PST backup without Microsoft Outlook, Exchange access or the original email account. You can read only what is available in the local file.

Search message bodies across mailboxes, extract attachments and export email to PDF, EML or MSG offline. **All features are free**, with no trial, registration, paid upgrades or export quotas. [GPL-3.0-only](LICENSE) · [Supported formats](#what-outlook-file-formats-are-supported) · [Test results](#what-have-we-tested)

[Privacy](store/windows/privacy.md) · [Report an issue](https://github.com/Hyper-Beast/OpenMailStudio/issues)

**[How to search your email with AI](docs/mcp-local.md)** — Connect ChatGPT (Codex), Claude Desktop or DeepSeek Harness and try the sample prompts.

❤️ Support OpenMailStudio development (optional) · **[PayPal](https://paypal.me/KirinH93)** · **[Ko-fi](https://ko-fi.com/hyperbeast)**

![An HTML reply in OpenMailStudio with a quoted email, a table and an inline image](docs/screenshots/02-message.png)

## Getting started

Extract the entire ZIP to a new local folder and run **OpenMailStudio.exe**. The standard ZIP uses the installed WebView2 Runtime. The offline ZIP uses the included `WebView2` folder, which must stay beside the executable and does not update itself. Keep a backup and open a copy of your archive. All screenshots use fictional data in the English interface.

## Is every feature really free?

Yes. All features are completely free, and we have no plans to charge for them. No subscription or product account is required. Donations are optional.

| Task | Included for free |
| --- | --- |
| Open Outlook files | Read local OST, PST, MSG and EML files without uploading them |
| Find messages | Search subjects, senders, recipients and message bodies across multiple mailboxes |
| Save attachments | Filter, extract in bulk, group files and skip duplicate content |
| Export email | Save individual messages as PDF, EML or MSG, or combine messages into a PDF |
| Convert OST to PST | Convert a whole mailbox or select folders and messages |
| Manage PST archives | Check, repair, split and merge into new files |
| Recover OST and PST email | [Scan damaged files and look for deleted messages](#how-do-i-recover-email-from-a-damaged-ost-or-pst-without-outlook) |
| Automate local tasks | Use the [local MCP server](docs/mcp-local.md) with a client you authorize |

There is no paid tier or quota on the number of messages you can export. [Technical limits](#what-are-the-limitations-of-openmailstudio) still apply, including 150 MiB per attachment.

## How do I open an OST file without Outlook?

Close Outlook if it is running, copy the OST to a local drive and open the copy in OpenMailStudio. Select a folder to read mail or search across the mailbox. You can view messages directly without converting the OST to PST.

### Can I open an orphaned OST after my Exchange account was deleted?

Yes, if you have permission to read the file and it uses a supported format. OpenMailStudio reads the local cache without signing in. If Outlook downloaded only headers or a limited date range, server-only messages and missing bodies cannot be recovered from that file.

## How do I open a PST file or old Outlook backup without installing Outlook?

Open a copy of the Unicode PST in OpenMailStudio. Browse folders, search for a sender or select **Include body** to find a phrase in a message. You do not need to import the archive into a live mailbox. Older ANSI PST files are unsupported.

## What Outlook file formats are supported?

| File | What the viewer can read |
| --- | --- |
| OST | Supported Unicode offline caches, including the 4 KiB page layout (version 36) |
| PST | Unicode archives with 512-byte pages (version 23), including Permute-encoded PSTs for browsing |
| MSG and EML | Individual messages and supported message attachments in the built-in reader |

Compatibility depends on the file structure and encoding. See the [header checks](engine/src/ndb/header.cpp) and [page layout detection](engine/src/ndb/profile.cpp).

### What are the limitations of OpenMailStudio?

ANSI files, Windows Information Protection (version 37) and unsupported encryption are outside the supported formats. The read-only PST checker cannot check Permute-encoded files. Recovery depends on the data that survives in the file. Missing data, unsupported message formats, disk space and memory can limit an export. Review the report before relying on the output.

## What can I preview without Outlook?

Read HTML replies with tables and inline images, open attached messages in a separate window, and view contacts, groups, appointments and meetings. Zoom in on an image and copy text with local Windows OCR. Recognition depends on installed languages.

### How does email rendering compare with classic Outlook?

Here is the same fictional MSG file in both readers. Compare the column alignment, alternating row colors and percentages in the weekly report.

| Classic Outlook | OpenMailStudio |
| --- | --- |
| <img width="420" src="docs/screenshots/rendering/outlook-table.png" alt="Weekly dispatch report with four numeric rows in classic Outlook"> | <img width="420" src="docs/screenshots/rendering/openmailstudio-table.png" alt="Weekly dispatch report with four numeric rows in OpenMailStudio"> |

[Compare a reply thread, an inline chart and a price quote side by side](docs/verification.md#side-by-side-examples).

## How do I search multiple OST and PST files?

Add archives to **Multi-Mailbox Search**. Search senders, recipients and subjects, or enable body search. Filter by folder, date, read status or attachment name. Save criteria for reuse. Check the count of messages skipped when the offline cache is incomplete.

## How do I save emails as EML, MSG or PDF?

Right-click one or more messages. Save separate files or combine the selection into one PDF. PDFs can contain readable attachments, so check before sharing. Right-click a folder to export EML or MSG and optionally include subfolders.

[![Save email as](docs/screenshots/11-save-as.png)](docs/screenshots/11-save-as.png)

## Can I extract attachments in bulk and skip duplicates?

To extract attachments from a PST or OST, open **Attachment Center**, select the mailbox and search without a filename filter. Select all matching attachments and save them to a new folder. Check the result for skipped or unreadable items.

In **Attachment Center**, try `*.pdf -draft` to exclude drafts. Filter by file type, sender or date, open the original message, group files by sender, rename them and skip identical content. Export the inventory as CSV. Search covers filenames and mail metadata only. The per-attachment limit is 150 MiB.

[![Attachment Center](docs/screenshots/08-attachments.png)](docs/screenshots/08-attachments.png)

## How do I convert OST to PST for free?

Choose the OST to PST converter and open a copy of your OST. Choose the whole mailbox or select folders, dates, senders and keywords. Write to a new PST, check the report and reopen the output to verify the messages and attachments. To resume, keep the working files, original inputs, settings and destination unchanged.

### Is there a free OST to PST converter without export quotas?

Yes. OpenMailStudio includes full and selective conversion without a per-folder trial limit. For a dedicated Windows wizard or command-line conversion, use [OST2PST](https://github.com/Hyper-Beast/OST2PST#cli-usage) from the same developer. OpenMailStudio integrates its [conversion engine](engine/README.md) and adds direct viewing, search and archive tools.

## Can I check, repair, split or merge PST files?

Run a read-only check or scan a damaged PST and save verified messages to a new PST. Recovery can be partial. Split by date, folder or size, or merge archives with optional duplicate skipping. Preview the plan before writing.

## How do I recover email from a damaged OST or PST without Outlook?

Open [**PST / OST Recovery**](docs/usage.md#recover-messages-to-a-new-pst) and select a copy of the file. All recovery modes are free. Scans run locally and leave the source unchanged. Save recovered mail to a new PST.

- **Strict repair · PST** follows verified index links. Start here for a damaged PST.
- **Deep recovery** scans an OST or PST for intact data blocks when the index is damaged or missing. If the app reconstructs links, check the folders and attachments before relying on the result.

### Can I recover deleted emails from an OST or PST?

**Deleted mail** looks for messages missing from the current folder lists and saves them under `Possibly deleted`. Some may be older copies. Overwritten data and mail never cached in an OST cannot be recovered from that file.

In either **Deep recovery** or **Deleted mail**, you can save readable bodies of incomplete messages separately, without attachments or recipient tables.

### How does deep recovery compare with OST/PST Studio?

In **31 test cases** (25 PST, 6 OST), we reopened the output files and compared them with the originals. The [source build](docs/verification.md#source-build-retest) matched more messages than OST/PST Studio in **11 cases** and tied in **20**. The published 1.1.0 results are shown separately.

| Reference messages matched per case | OpenMailStudio · Source build · Deep recovery | OpenMailStudio 1.1.0 · Deep recovery | OST/PST Studio 0.1.4 · `--salvage` |
| --- | ---: | ---: | ---: |
| All | 31 | 25 | 20 |
| Some | 0 | 6 | 6 |
| None | 0 | 0 | 5 |

The cases include controls and damaged copies of four source files. These counts do not predict the odds of recovering deleted email. [See all 31 results and the test method](docs/verification.md#ost-and-pst-recovery-comparison)

## Can an AI assistant search my mail?

Open **MCP service** in the sidebar and authorize a trusted client. Follow the [AI setup guide](docs/mcp-local.md) for your client, then try this prompt with your own mailbox path.

> Use OpenMailStudio to find PDF attachments I received last month in `D:\Mail\sample.pst`. Give me just the count for now.

You can ask follow-up questions, export matches and check job progress in the same conversation. Authorized clients can read accessible archives even when closed and may send data to their providers. Revoke access from **MCP service**. Ordinary viewing and conversion run locally without AI.

## Do I need to pay for a third-party AI service?

No AI service is required to use OpenMailStudio. If you connect an AI client, its provider may charge for a subscription or token usage. OpenMailStudio includes no AI credits.

## What have we tested?

[OST and PST recovery comparison](#how-does-deep-recovery-compare-with-ostpst-studio) · [Email rendering](#email-rendering-against-classic-outlook) · [Search and EML export](#search-and-eml-export)

### Email rendering against classic Outlook

During development of the renderer now used by OpenMailStudio, we compared **6,100 message samples** with classic Outlook across three rounds. A local vision model checked **9,257 screenshot pairs** in both orders for shifted columns, hidden text and missing images. Long messages could span several screenshots, and rounds could overlap.

In a separate test of 441 layouts, **3 messages** initially overflowed the reading pane by more than two pixels in fit-to-window mode. After fixes, **none did**. The comparison counts measure test coverage. See the [historical results and why they cannot establish a match rate](docs/verification.md#classic-outlook-rendering-tests).

### Search and EML export

We ran the portable Windows x64 release on synthetic PST files. See the [reproducible test and hardware details](docs/verification.md#what-did-the-tests-show).

| Test | Observed result |
| --- | --- |
| Search **40,000 messages** including plain text, HTML and compressed RTF bodies | The expected count of 168 matches in all six searches, each taking 1.70–2.03 seconds |
| Export **10,000 plain-text messages** without attachments to EML | 10,000 files in 37.2 seconds on the verification run. All subjects and plain-text bodies matched the generated values |
| Try the same export on 10,000 minimal search records missing send times | All 10,000 were reported as unsupported. No EML files were written |

For historical OST conversion measurements, see [OST2PST’s separate results](https://github.com/Hyper-Beast/OST2PST#measured-results). Those timings apply to that converter and its test files.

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
.\scripts\dev.cmd cmake --build --preset OpenMailStudio --target OpenMailStudio openmailstudio-workspace cli_fixture_builder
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
