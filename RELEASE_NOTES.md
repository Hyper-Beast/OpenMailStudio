# OpenMailStudio 1.1.1

- **Deep recovery** can recover more messages from damaged indexes. In some PST files, it can correct a single damaged bit or reconnect an attachment. Review these messages and their attachments before relying on the new PST.
- Page through the recovery results to see which messages were repaired, recovered with only their bodies or skipped, and why.
- Fixed a problem that could mark messages as possibly deleted when a folder index was incomplete. Recovery now reports disk read errors separately.
- Fixed missing bodies and hidden attachments in some EML messages. Batch exports now retain the original subject when you extend a selection across pages.

# OpenMailStudio 1.1.0

- **Deep recovery** scans damaged OST and PST files for readable messages. When the message index is missing, it can sometimes reconnect intact blocks using surviving folder and message data. **Strict repair** remains available for PST files.
- **Deleted mail** saves messages found outside the current folder listing in a separate folder. Some may be older copies. Data that has been overwritten cannot be recovered.
- **Keep readable bodies** can save text or HTML from incomplete messages. These copies omit attachments and recipient tables. The option is off by default.
- Recovery preserves more embedded message data, including changes to individual occurrences of recurring appointments. Review the folders and attachments whenever the app reports that it reconstructed the index.
- The development guides, privacy overview and release history are now available in English.

See the [recovery guide](docs/usage.md#recover-messages-to-a-new-pst) for supported formats, limits and instructions for saving to a new PST.

# OpenMailStudio 1.0.1

- Batch exports show progress and identify skipped messages by subject and ID. Copy the failure list to review or retry those messages.
- Review warnings for saved messages separately. The report groups messages by reason and shows the folder path for folder exports.
- EML export cleans control characters in subjects, display names and attachment names. It reports each change and keeps the original archive untouched. Invalid email addresses and content IDs still require review.

# OpenMailStudio 1.0.0

This was the first standalone release for Windows x64. All OpenMailStudio features are free, and we have no plans to charge for them.

- The conversion engine moved into `engine/`. OpenMailStudio builds and maintains it alongside the desktop app. The conversion window no longer links to an external project.
- Mailbox browsing and search allocate memory and CPU resources automatically.
- The workspace uses a light blue custom title bar and switches to the Windows title bar in high-contrast mode. Sidebar buttons show tooltips on the right when hovered or focused with the keyboard.
- The read-only indicator appears below the mailbox name. A shortcut at the bottom of the workspace appears only when a conversion window is minimized.
- The desktop app runs locally. Only clients you explicitly configure can connect to the `openmailstudio` MCP server.
- The app and integrated engine use GPL-3.0-only. Third-party components retain their own licenses.
- The UI and MCP reported `1.0.0`. The Windows manifest and file version were `1.0.0.0`.

The portable build on GitHub was unsigned. Extract the entire ZIP before running it. The [v1.0.0 release page](https://github.com/Hyper-Beast/OpenMailStudio/releases/tag/v1.0.0) lists the downloads and checksums.
