# OpenMailStudio privacy

OpenMailStudio reads the local mail files you choose. Messages, subjects, addresses, images,
attachments, search terms and file paths are not sent to the developer or Microsoft Store.
Viewing, conversion and export run locally. Exported files and conversion recovery data stay
in the locations you choose. Opening a saved attachment in another app is subject to that app's policies.
The home screen keeps the paths of the last ten successfully opened mail files on this device.
You can clear this history without deleting any of the files.

Voluntary donation reminders keep capped counts of launches, exported messages and
attachments, successful repairs and conversions, and your opt-out choice in local Windows
user settings. Only selecting a donation card opens PayPal or Ko-fi in your default browser.
The link contains no usage counts, file paths or mail data. The selected provider's privacy
policy applies when you visit its site.

Opening an image in the message viewer starts local text recognition. On compatible
devices the app can temporarily copy the installed Windows Snipping Tool recognition
libraries and model into a private user folder for an isolated worker. It removes
these copies on normal shutdown. The worker exchanges image data and text in memory.
The app can also use Windows.Media.Ocr. Image recognition does not upload content.

Attachment Center scans metadata on this device. It can use temporary local storage for
metadata and the current attachment. Closing the mailbox releases the index. Opening a file
hands a temporary copy to your Windows default app, which has its own privacy and network
settings. Files changed or held open by that app may remain on the device.
Only searches and extension groups you explicitly save are retained in your Windows user settings.
You can delete them in the app. CSV inventories can contain filenames, senders and folder names.
Choose a destination appropriate for your data.

OpenMailStudio reads your mailbox locally and does not upload messages or attachments.
Optional MCP access lets the app you authorize (Codex, Claude Desktop or DeepSeek Harness)
read local OST/PST data and create exports under your Windows account. That app may send
tool results, message text, filenames and paths to its model provider.
Review client approval and retention settings before enabling this feature. OpenMailStudio does
not run an HTTP server. You can revoke each registration in the MCP section. For guided connections,
also remove the server in the client.

This Windows user’s activity history retains the last 500 completed operations including
timestamps, client category, operation, random identifiers, counts, duration and error class.
Live filters and destinations are released at session end. Clear removes finished activity,
leaving active work, output, recovery files, and third-party records alone. Up to 500 one-way
request fingerprints are kept separately to warn against duplicate writes after reconnection.
Client configuration stays in the client profile. A registration identifier is stored locally.

OpenMailStudio has no activation service and does not collect payment details.
The app has no developer-operated analytics service. Installing or updating the app
or the WebView2 Runtime may involve Microsoft services, governed by
[Microsoft’s privacy statement](https://privacy.microsoft.com/privacystatement).
