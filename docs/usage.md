# Mail, attachments and PST tools

[OpenMailStudio home](../README.md) · [MCP setup and examples](mcp-local.md)

## Search and read mail

OpenMailStudio does not register Windows file associations for MSG, EML, OST or PST files. Open these files from within the app. Attached MSG and EML messages open in the built-in reader regardless of your Windows defaults. Other supported attachments open with the default Windows application for that file type.

When you open a mailbox or enter the multi-mailbox workspace, OpenMailStudio uses available memory and the number of logical processors to set the memory limit for background readers and the number of decoding threads for searches.

Open an OST or PST and select a folder in the sidebar to narrow your search. By default, keywords match the subject, sender and recipients. Select **Include body** to read each message individually. If some content is missing from the cache, check how many messages the search could not examine.

For messages you sent, the list shows recipients first when the archive contains enough account information to identify you. Otherwise, it shows the sender. The reading pane always preserves the original sender information.

To reuse filters, choose **Save current search criteria** and give the search a name. Next time, select a mailbox and folder, then run the search from **Saved search criteria**. Saved criteria work across mailboxes because they exclude mailbox paths, folder selections and results.

### Read wide tables and embedded messages

Wide tables scale to fit the reading pane. In narrow panes, OpenMailStudio reduces large left indents so the text has room to wrap. If the table text is too small, select **Original size** above the message to restore the original indentation and scroll horizontally. Select **Fit to window** to resume automatic scaling. Opening another message restores automatic fitting. These controls affect only the reading pane and leave the original message and exports unchanged.

Double-click an MSG or EML file or an attachment labeled **Embedded email**. You can also select it and press Enter. A separate window opens inside the app with the message and its attachments.

Use the arrow beside an attachment to save it separately. An embedded message saved directly from a mailbox uses MSG format. If you export its parent message as EML, the embedded message is also saved as EML. OpenMailStudio adds the `.eml` extension if the original filename lacks it.

### Preview images and copy text

Click a loaded image in the message body to open it at 100%. Repeated references to the same image appear only once.

| Action | Control |
| --- | --- |
| Zoom or pan | Scroll the mouse wheel to zoom. Drag the image to inspect details. |
| Restore the original size | Click the zoom percentage. |
| Switch between fit and original size | Double-click the image. |
| Browse images in the same message | Press the left or right arrow key. |
| Close the preview | Press Esc. |

Windows recognizes text locally each time you open or switch images. Drag across text in the image to select it, then choose **Copy text** beside the selection or press Ctrl+C. Select **Copy all text** on the toolbar to copy everything Windows recognized. Recognition languages depend on the OCR language packs installed on your system. Neither preview nor text recognition downloads externally linked images.

If an animated GIF exceeds the total pixel limit, the reading pane tries to display its first frame and warns you that the preview is incomplete. The original animation remains unchanged.

### Export PDFs with attachments

Whether you save a single message, save each message separately or combine messages into one PDF, OpenMailStudio embeds readable regular attachments. The PDF lists filenames below each message title. It numbers duplicate names within the same PDF, including names that differ only in case. Hidden inline images are not listed again as attachments. A **(name only)** label means the file could not be embedded.

**Check the attached files before sharing a PDF.** Use a reader that supports embedded files, such as Adobe Acrobat Reader. Double-click a blue filename or use the **Attachments** panel to view or save a file. Reader security settings may restrict some file types. Browsers such as Edge and Chrome may show only the message and filenames.

After a successful PDF export with attachments, the app displays one reminder per batch. Select **I understand. Don’t remind me again.** and choose **Close** to suppress future reminders for the current Windows user.

## Attachment center

### Match attachment filenames

Attachment center searches filenames and message metadata only. If you select multiple file types, a match can belong to any selected type. It must also satisfy the filename filter. Search for `*.msg` to find embedded messages that OpenMailStudio can reconstruct as MSG files on demand. Custom types let you group multiple extensions together.

| Search | Matches |
| --- | --- |
| `contract` | A full filename containing `contract`, such as `old-contract.pdf`. |
| `contract*` | A base name starting with `contract`. The asterisk matches zero or more characters. |
| `contract purchase *.pdf -void` | PDF filenames containing both `contract` and `purchase`, excluding names containing `void`. |
| `contract*;quote*` | A base name starting with `contract` or `quote`. A vertical bar also separates alternatives. |
| `invoice2026??` | The base name `invoice2026` followed by exactly two characters. |
| `invoice2026##` | The base name `invoice2026` followed by exactly two digits, as in `invoice202605.pdf`. |
| `#+` or `@+` | A base name made entirely of digits or entirely of English letters, respectively. |
| `"annual budget"` | The literal phrase with the space inside the quotation marks preserved. |

Matching is case-insensitive by default. Plain terms search anywhere in the full filename. Wildcards match the entire base name, which excludes the final extension. A wildcard pattern containing a dot matches the entire filename, including the extension.

All space-separated terms must match. Prefix a term with `-` or `!` to exclude it. A query can contain up to 16 terms and 1,024 UTF-8 bytes in total, with a maximum of 256 bytes per term.

### Preview and save attachments in bulk

- Double-click an MSG or EML attachment to read it in OpenMailStudio. For other supported previews, Windows opens a copy in the default application. Open only trusted files. **View original email** requires permission to read the parent message.
- Choose **Save as** for a single file. To select a range, check the first item, hold Shift and select the last. Batch saves support grouping by sender and other criteria, custom naming and content-based deduplication. Each attachment is limited to 150 MiB.
- The CSV manifest under **More** contains file information only. Expand red warning rows to see the cause. After a batch save, review the counts for saved files, duplicates, unsupported formats and read failures.

## Search multiple mailboxes

1. **Add sources.** From the home page or the double-envelope icon, add OST or PST files and check the mailboxes to search. Source numbers distinguish identical filenames. OpenMailStudio reads one mailbox at a time. Suspended mailboxes stay in the list. Reopening a large file may take time while the app verifies it.
2. **Search and preview.** Open **Mail** or **Attachment center**. Select a source name to enter that mailbox or a folder to narrow the scope. Select a message to open a separate reading window. Close the previous message before switching preview sources.
3. **Adjust the selection.** Uncheck a mailbox to hide its matches and exclude them from **Select all** and batch saves. Check it again to restore the results under unchanged criteria. You can extend the same search to newly added mailboxes. Run the search again if you change the criteria or check a source that has not been searched.
4. **Handle interruptions.** Cancel, retry or close individual sources as needed. If a source file has been replaced, close it and add it again. After canceling a batch save, review saved, failed and unprocessed counts by source. With partial results, an unknown count does not mean zero matches.
5. **Reset or leave the workspace.** Select **Reset** to clear the current criteria and temporary index while keeping mailboxes open. Select **Mail** or the original mailbox name to leave the multi-mailbox view. Choose **Close all and return home** to release all sources.

## Advanced PST tools

Splitting, merging and selective conversion write new files. Check the destination folder and available space first. Choose a tool on the home page and specify a new destination. Select **Preview plan**, review the scope, estimated volume count and filenames, then confirm the write. Existing files are never overwritten.

### Split a PST

Split by year, month, date range, folder or maximum volume size. Undated messages go into a separate group. Messages outside the date range are grouped by whether they fall before or after it.

Size-based splitting performs a trial write first. A message and its attachments always stay in the same volume. Increase the limit if a single message exceeds it.

### Merge PST files

By default, OpenMailStudio preserves each folder tree and every copy of each message in the order you added the files. You can merge folders that share both a path and a type, or skip messages confirmed as duplicates.

### Convert selected OST messages to PST

System folders and folders without messages are hidden by default. You can show them without losing your selections. Display filters leave the scope of **All folders** and **Include subfolders** unchanged.

**Sender contains** matches a name or email address. **Subject** searches only the subject by default. With **Also search message body** enabled, either the subject or the body must contain all keywords. All other filters must also match.

For example, enter `Alex` under **Sender contains**, enter `quote` under **Subject** and enable body search. This includes messages from Alex that mention the quote only in the body.

If the cache lacks enough data to verify some matches, review the unconfirmed count in the preview before choosing **Convert only confirmed matches**. OpenMailStudio writes nothing if the scan is incomplete or no matches are confirmed.

Date ranges include both the first and last day in full. Calculations use the computer’s local time zone and daylight saving rules. Original timestamps stay unchanged.

### Resume an interrupted operation

Keep the working directory, volumes and reports beside the destination. Use the same program version, source files in the original order, options and destination. Select **Resume with the same settings**. Changes to the sources, program or plan invalidate the previous resume data.

After a time zone change, preview date-based splits and selective conversions again. Check the report for each volume. Files already on disk may still need verification.

## Check a PST or recover messages from a PST or OST

### Check a readable PST

Open the PST normally and choose **Check PST** from the mailbox menu. This read-only check examines data blocks, space allocation, table rows and references. If it finds inconsistencies, it reports the first one and its location. You can browse PST files that use Permute encoding, but this check does not yet support them.

### Recover messages to a new PST

If the index is damaged but folders are still readable, you can view messages and error details in the main window.

1. Open **PST / OST Recovery** on the home page. Select the source and a mode. Allow enough disk space for temporary files and the new PST.
2. Start the scan and review the results. Changing modes clears the results and requires a fresh scan. Choose **Save as a new PST…**.
3. Open the new PST and check the folders, message bodies and attachments. Keep the original file.

| Mode | When to use it | What to expect |
| --- | --- | --- |
| Strict repair · PST | Start here for a damaged Unicode PST. | Requires a valid header and follows verified index links. Excludes incomplete messages. |
| Deep recovery | Try this when strict repair misses messages or an OST index is damaged. | Scans for intact data blocks and surviving node pages, even if the header checksum fails. Review the folder assignments and any entries in `Uncertain origin`. |
| Deleted mail | Look for messages outside the current folder listing. | Saves candidates separately in `Possibly deleted`. Older copies and unlisted messages can look like deleted mail. An item still listed in Deleted Items can be viewed normally. |

Deep recovery and deleted mail support Unicode PST and OST layouts with version 23, and 4 KB OST files with version 36. Both modes read the source without modifying it. They exclude hidden associated items and skip unresolved version conflicts. Overwritten data cannot be reconstructed. An OST contains only locally cached data.

If the message index is missing, **Deep recovery** can sometimes reconnect allocated data blocks using surviving folder tables, message properties, sizes and local references. For a missing PST index leaf it also checks the key range in the parent page, the message EntryID and the original folder listing. Existing index entries take precedence. Unclear folder assignments appear under `Uncertain origin`. A damaged file signature is accepted only when both header checksums and both index roots can be verified.

For a listed message that fails normal extraction, **Deep recovery** can also try one correction per message in memory.

- Infer a single flipped bit in the message property context signature or a binary attachment block. Only one bit position may match the original block checksum. Multiple damaged bits can sometimes give the same checksum, so verify the result independently.
- Reconnect one detached attachment or restore a damaged binary property identifier. The attachment table, message and attachment sizes, and block ownership must agree. The reader skips ambiguous matches.

These extra checks support unencoded Unicode PSTs (version 23), including large archives. They require a verifiable active index and exclusive ownership of the affected blocks. They can cover messages without attachments and messages with several ordinary file attachments. The reader matches each attachment to its table row by ID, even when multiple files have the same name. It checks small external payloads and both levels of a large attachment's data tree. It can verify intact inline files alongside a damaged attachment. It skips ambiguous links, shared blocks and multiple corrections to the same message.

Expand **Messages to check** in the results. Use **Previous** and **Next** to review inferred corrections, reconstructed index entries, body-only copies and skipped messages. Each entry shows the reason, the subject when readable and the source node ID (NID). An ID can change when you save to a new PST. Only messages the scanner can identify have individual entries. A count of suspect blocks does not tell you how many messages are damaged.

Check the subject, folder and attachment contents before relying on a recovered message. Strict repair and deleted mail do not apply inferred corrections.

The optional **Keep readable bodies** setting is off by default. It can save readable plain text or HTML and selected headers from incomplete messages. These copies appear in `Partial - body only` or `Possibly deleted - body only`. They omit all attachments and recipient tables, even if parts of those tables were readable. Inline images may be missing.

Strict and deep recovery preserve verified folder hierarchies and empty user folders where possible. Branches with an unverified parent or a cycle in the parent-child relationships go into `Recovered folders`. Verify the output before relying on it.

For a PST with embedded messages, recovery can keep the original attachment data, including the exceptions to a recurring appointment. Choose **Deep recovery** to preserve the enclosing item's original properties and tables when all its attachments are embedded messages and the complete set of references, sizes and property mappings checks out. This can retain a missing message status exactly as it was in the source. **Strict repair** rebuilds the enclosing record and supplies missing status and store metadata. If a reference or size is inconsistent, the writer falls back to rebuilding the readable data. The new PST has its own folder and message identifiers.
