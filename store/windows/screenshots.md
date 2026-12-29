# Microsoft Store screenshots

Capture screenshots in an isolated test environment with synthetic mailboxes. Check the product name, language and version wherever they appear on the home screen, in the message reader, Attachment Center, the multi-mailbox workspace, MCP settings and the About dialog.

Exclude real mailboxes, authorization identifiers, personal file paths and actual client configurations. Before submission, install the current signed package and verify the screenshots and the `OpenMailStudioMcp.exe` execution alias.

| Material | Repository path |
| --- | --- |
| Localized product descriptions | `store/windows/listings/` |
| Localized release notes | `store/windows/release.json` |
| Screenshot captions | `store/windows/listing-media.json` and `store/windows/workspace-media.json` |
| Screenshot generation tools | `tests/tools/` |
