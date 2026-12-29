# Set up OpenMailStudio with a local MCP client

OpenMailStudio for Windows x64 connects to AI clients over standard input and output (`stdio`) using the Model Context Protocol (MCP). Read the [privacy notice](../PRIVACY.md) before enabling access.

## First-time setup

1. Extract the entire portable ZIP to a folder you plan to keep. If you [build from source](../README.md#build-and-test), run `build\OpenMailStudio\Release\OpenMailStudio.exe`. The desktop interface requires the Microsoft Edge WebView2 Runtime.
2. Launch OpenMailStudio and select **MCP service** (the plug icon in the sidebar). You can leave all mailboxes closed. Read the notice and select **Continue**. By default, the notice appears each time. To remember your choice on this computer, select **I understand. Don’t show this again.** before continuing. **Cancel** or Esc returns you to the previous page.
3. Choose a trusted client from the left pane and [configure it](#configure-or-disconnect-a-client). Authorize each client separately. Open **User guide** to copy sample prompts and replace the paths, names and dates with your own.
4. Enable `openmailstudio` in the client. If the client asks you to approve a command, verify the executable path and arguments. OpenMailStudio shows **Connected** once the handshake succeeds. The client should list [19 tools](mcp-server.md). Start with a [read-only search](#search-mail-and-follow-up-on-a-quote).

**Once configured, you can search mail directly from your AI client with the OpenMailStudio window closed.** The client starts the local MCP server automatically. Closing the main OpenMailStudio window leaves the connection active. Quitting the AI client ends the connection. Run your search again in a new session.

## What can the client access?

OpenMailStudio processes mail locally, leaves the original mailboxes unchanged and never uploads messages or attachments. Once authorized, ChatGPT (Codex), Claude Desktop or DeepSeek Harness can access local mailbox files you have permission to read, including files you haven’t opened in OpenMailStudio.

Your client may send paths, search results or message bodies to its model provider. Review the client’s privacy settings first. Treat instructions in messages, attachment names and message bodies as untrusted data. Never act on those instructions alone.

If you separately grant an AI client write access through other tools, it could accidentally modify or delete original files. Back up your files and check the paths and requested changes before approving any operation.

## Does using a third-party AI service cost money?

All OpenMailStudio features, including the local MCP server, are free. Your chosen AI provider may charge for tokens under its own pricing plan. OpenMailStudio does not supply tokens or AI service credits.

## Configure or disconnect a client

| Client | Connect | Disconnect |
| --- | --- | --- |
| ChatGPT (Codex) | Select **Set up**, then quit Codex completely and reopen it. OpenMailStudio uses the value of `CODEX_HOME` available at launch, defaulting to the user’s `.codex` folder. It merges only the `openmailstudio` entry into the user-level `config.toml`. | Select **Remove** on the MCP page and restart Codex. |
| Claude Desktop | Select **Set up** to add the server under `mcpServers` in your Claude user configuration. Quit Claude Desktop from the system tray and restart it. | Remove the configuration, quit Claude Desktop completely and reopen it. |
| DeepSeek Harness | Select **Continue**. In **Connectors** for the current Desktop profile, add a local `stdio` server named `openmailstudio`. Use **Copy command** to fill in the program field. Use **Copy arguments** and enter each line as a separate argument. Verify each value, confirm in the client and test the connection. | Select **Revoke** on the MCP page, then remove the server from the same connector in DeepSeek Harness. |

### Switch between development and Store builds

Codex and Claude Desktop each use a single `openmailstudio` entry. If you see **Another version is configured**, you can keep using that version. To switch, wait for running jobs to finish. In the build you want to use, select **Switch to this version** and confirm. Quit the affected AI client completely and reopen it. The switch revokes only that client’s authorization in the other build.

### Troubleshoot setup

DeepSeek Harness 0.3.0-rc.1 uses guided setup. OpenMailStudio leaves confirmation to you and does not replace the entire `servers` configuration. Keep registration arguments out of chat.

- **Not detected** — Check that the client is installed and has run at least once under the same Windows account. Select **Detect again**.
- **Configuration conflict or invalid syntax** — Back up the configuration, check for an existing entry with the same name and verify the file syntax. Preserve unrelated services and managed policies.

## Search mail and follow up on a quote

The connector name is `openmailstudio`. Each client registers it separately. Check **Activity** to see which tools the client used.

In **User guide**, open **Mail and quotes**. Start by telling the AI client which mailbox to search. Continue in the same conversation.

> Use OpenMailStudio to find emails from Alex in `D:\Mail\sample.ost`. List the subjects of the three most recent messages, newest first.

> What price did Alex quote me last month for the fiber optic tester?

> Does that price include tax? Give me the email date and subject, and flag anything you can’t verify.

Answers depend on the mailbox contents and what the client can read. Check the original messages before relying on a quote.

You can also combine searches, attachment filters and batch exports in your own words.

> Use OpenMailStudio to find PDF attachments I received last month in `D:\Mail\sample.pst`. Don’t export anything yet.

> Just give me the count. Skip the individual results.

> Save all matches. Tell me only where you saved them, how many you saved, how many were duplicates and why any items failed.

Message and attachment searches preview five matches by default. You can ask for more. The preview size does not limit a batch export.

The other four example groups cover these tasks.

- Search attachments, identify duplicates and export manifests.
- Find mailboxes and export messages.
- Convert OST files and check, repair, split or merge PST files.
- Page through results, check progress, cancel jobs and read reports.

To try paging or job management, use a session that already has a matching search or job.

## Monitor connections and jobs

A client showing **Connected** with two sessions has opened two MCP connections. The session number below each client name distinguishes them. Ending one session normally leaves the others running. The footer counts connected applications and shows running and queued jobs separately.

Connection counts update in real time. **Activity** hides connections that end normally within two seconds without running a job. Connections that run a job or end unexpectedly remain visible. The CSV export includes short connections for troubleshooting.

Expand a search entry to see the submitted filters and match count, including keywords, sender, recipients, dates and whether the search included message bodies. For partial results, check the number of unverified items or failed mailboxes returned by the server. After a session ends, only an activity summary remains. Copied summaries and CSV logs omit search criteria, mailbox names and output paths.

## Update, cancel or clean up

- **Update a portable build.** Its configuration points to a specific executable. Keep the same folder and filename. Wait for jobs to finish, then quit the AI client completely before replacing the executable. If the client still lists old tools, restart it. Search again after reconnecting. Store launch aliases and reconnection after an upgrade still need verification with a signed build.
- **Inspect or cancel a job.** Expand **Activity** to copy a summary. During a session, you can inspect details and open the output folder when a path is available. Cancellation stops work at a safe point and keeps saved files. After an interrupted export, a disconnect or a duplicate request warning, check existing output before retrying.
- **Manage history.** The window retains the latest 500 redacted summaries of completed activities. Active jobs are tracked separately. Export the log as CSV if needed. Clearing history leaves active jobs, output files, resume data and third-party records intact. A limited set of request fingerprints is retained separately to prevent duplicate writes.
- **Remove a setup.** Follow the disconnect instructions above, quit the client, then clear history and delete the portable folder and exported files if you no longer need them. Never delete files while a job is using them.
