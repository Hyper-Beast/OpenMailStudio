# OpenMailStudio MCP tool reference

Clients connect to `openmailstudio` over local standard input and output (`stdio`). Use `tools/list` on the current connection to check the exact parameters and optional fields. The [local MCP guide](mcp-local.md) covers setup for all three clients, access permissions and log cleanup.

## All 19 tools

| Tool | Inputs and purpose | Results and behavior |
| --- | --- | --- |
| `find_mailboxes` | Search a local directory for OST and PST files, optionally including subdirectories. | Returns paged display names, formats, sizes, source references and inaccessible locations. Discovery does not open entire mailboxes. |
| `get_mailbox_info`, `list_folders` | Pass a file path or a source reference from discovery. | Returns source details, capabilities, verified counts, the folder hierarchy and scope identifiers. |
| `search_messages` | Search one or more mailboxes by folder, keyword, sender, recipient, subject or date. Optionally search message bodies. | Returns a result reference, coverage, match count and a page of summaries. Message bodies are omitted. |
| `get_message` | Supply a message reference and the fields to read. Retrieve long bodies in chunks. | Returns available details, plain text, headers or attachments. Flags missing or truncated data. Never execute HTML or load remote images. |
| `search_attachments` | Filter by source, filename expression, type, size, date, sender, subject or folder. | Returns attachment and parent message references, filenames, sizes and availability. Uses the same wildcard and file type rules as [Attachment center](usage.md#match-attachment-filenames). |
| `get_results` | Supply a result reference, cursor and page size. | Returns a stable page of results, the next cursor and any incomplete or failed sources. |
| `export_messages` | Select messages, a full result set or a folder scope. Choose EML or MSG, whether to include subfolders and an output folder. | Returns a job ID, item counts, available output paths and failure reasons. Reports unsupported formats without substituting another format. |
| `export_attachments` | Select attachments, messages containing attachments or a result set. Optionally group by month or sender and remove duplicates. | Reports saved, skipped and failed items. Keeps all copies by default and compares content only when deduplication is requested. |
| `find_duplicate_attachments`, `export_manifest` | Find duplicates within authorized results or export message or attachment metadata to CSV. | Returns duplicate group references or a manifest path. Duplicate detection leaves originals intact. |
| `convert_ost_to_pst` | Supply one OST and a destination PST. Converts the entire mailbox by default. Filters enable selective conversion. | Returns the scope checked before writing, a job ID and counts of written and unfinished items. Unsupported filters stop the request without converting the entire mailbox. |
| `split_pst`, `merge_pst` | Supply one PST and splitting rules, or an ordered list of PST files and merge options. | Reports results by volume and source. Preserves folders and all messages by default. |
| `check_pst`, `repair_pst` | Check PST structure or scan and save verified items to a new PST. | Reports verified and unknown scope, recoverable counts and output details. A check never starts a repair. |
| `get_job_status`, `cancel_job`, `get_job_report` | Supply a job ID from the current session. | Returns the current stage, counts, cancellation acknowledgment, result sets, output locations or a report summary. |

## Sources, permissions and sessions

All local features are free. Each client still needs the user’s authorization. Attachment formats, damaged files, disk space and resource limits can affect the results.

Result sets, job IDs and cursors belong to the connection that created them. Run the search again after reconnecting. Use a unique `requestId` for each new write. If a write is interrupted or a request conflicts with an earlier one, compare the report with the files on disk before submitting another request.

A `historyError` means the application could not save the history entry. Check the job status, saved count and actual files. While the connection remains open, OpenMailStudio retries saving the history entry without repeating the export.

### Interpret coverage before using results

Read `coverage` and `perSource` before interpreting a match count. Each `sourceIndex` is the zero-based position in `perSource`. Before using partial results, confirm what was missed and explicitly set `allowPartial=true`.

### Recover from a disconnected drive or interrupted job

| Signal | What to do |
| --- | --- |
| `source_changed` | Verify the source file and rerun the search. Earlier job reports remain available on the original connection. Paging and exporting recheck the source. |
| `destination_changed` or archive error `plan.changed` | Reconnect the original drive and verify the destination. The same drive letter can point to a different disk. Check saved, failed and unprocessed items and export only what is missing. |
| `exportError=disk_full` | The batch stops writing. The current item counts toward `writeFailed` and later items stay in `remaining`. Free space on the destination drive, verify saved files and export only missing items. A space check before splitting or merging can also return `space`. |
| `exportError=reconcile_output` during EML or MSG export | The last message has no save confirmation. Check the file named in `unverifiedOutput`. This message counts toward `remaining` and appears in neither `saved` nor the failure list. If a PST repair lacks save confirmation, check the destination file first. |
| `reconcile_output` during archive operations | Compare the report with files already written. Keep the original `.work` directory in place. Do not move or copy it to another drive to resume. If no work directory was created, check for output before starting again. |

To resume a full or selective OST conversion, split or merge, use the same sources, destination, program version and options. Set `resume=true` explicitly and supply a new `requestId`.

A split job lists only verified volumes in `outputs`. Check `remainingVolumes`, `unverifiedVolumes` and `archiveError` before deciding whether to resume.

## Page through search results

Message searches, attachment searches and `get_results` support three views. Each page contains at most 100 items. Every view preserves the full set of matches and returns `resultId`, the total count, coverage and source status.

| `view` | When to use it |
| --- | --- |
| `count` | For counts or batch exports. Returns statistics and references with empty `rows`. Omit `cursor`. Export all matches by `resultId` without paging through them first. |
| `summary` (default) | Preview five items per page by default. Set `pageSize` to change the count. For multiple sources, use `sourceIndex` to look up the source in `perSource`. |
| `detail` | Read full metadata, 20 items per page by default. Omit `cursor` in `get_results` to start at the beginning. Pass the returned `nextCursor` as `cursor` to continue. |

### Read message bodies and headers

Search results omit message bodies. Calling `get_message` without `fields` returns basic information. With `fields`, the response includes the selected fields plus status and truncation information.

The first read of a body or header defaults to 512 UTF-16 code units. Continue with `nextOffset` or `nextHeaderOffset` for chunks of 4,096 code units by default. When the user asks to read the full text, set `length` up to 32,768 code units per request.

### Page through duplicate groups

`groupCount` counts duplicate groups across the entire job. A page holds up to 4,096 attachment references, so one group can span pages.

1. Append each page’s `groups[i]` to group `firstGroupIndex + i`. Group numbers start at zero.
2. If the response includes `nextGroupMemberOffset`, pass it as `groupMemberOffset` to `get_job_report` with the original job ID.
3. Repeat until there is no next offset. Reuse the job instead of running duplicate detection again.

## Track jobs and verify exports

### Wait for a report

On submission, the server waits up to 300 ms and returns the report if the job finishes. Continue polling only for `queued`, `running` or `cancelling`. The default wait for `get_job_report` is 1,000 ms. Set `waitMs` from 0 to 2,000 to adjust it. Both `export_messages` and `export_attachments` also accept `waitMs` for the initial wait.

**`partial` is a final status.** Report saved, duplicate and failed counts, along with any gaps in coverage. Retry only at the user’s request. Resubmitting the same write with the same request ID returns the existing job. Jobs can be canceled from either the client or the desktop interface.

### Read output paths

Message and attachment export reports include the destination folder and up to three sample paths by default, along with counts, failures and source details. For more paths, pass `nextOutputOffset` as `outputOffset` to `get_job_report`. Each page holds up to 20 paths.

Paths are cached only for the current session, with a 16 MiB budget. If `pathsLimited` is true, the cache is incomplete. Use the destination folder and actual saved count to verify the export.

### Match CSV rows to mailboxes

`export_manifest` writes the mailbox filename to the `mailbox` column and omits its directory path. If filenames are identical or differ only in case, the tool appends a marker such as ` | sourceIndex=0`. The index matches the zero-based position in `perSource`. A failed source does not change the indices of later sources.

### Check export coverage

Folder exports also report search coverage. If a source is replaced between a multi-mailbox search and export, the report preserves successful writes from other sources and marks coverage as `partial`.

In `perSource`, `status` describes the original search and `exportError` records source errors during export. Known counts of unreadable messages or attachments contribute to `readFailed`. When extracting attachments from messages, `unscannedMessages` counts messages the server could not scan. Their attachment count remains unknown.

### Reconcile batch counts

Before writing, verify sources, snapshots, permissions, destination and free space. The selected item count should equal the sum of saved items (`saved`), skipped duplicates, restricted items, unsupported items (`unsupported`), read failures (`readFailed`), write failures (`writeFailed`) and unprocessed items (`remaining`). Report unknown counts from incomplete scans separately.

An empty result creates no PST. The size limit is 150 MiB per attachment. Ordinary exports number conflicting filenames automatically. An explicit PST destination that already exists triggers a conflict and is never overwritten.
