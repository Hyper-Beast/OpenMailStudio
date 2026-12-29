# Developing OpenMailStudio

Start with the [build instructions](README.md#build-and-test). See [AGENT.md](AGENT.md) for the project’s architecture, file format checks and rules for handling mailbox data.

## Project layout and build targets

Build the desktop app, local MCP server and conversion engine from the repository root. Ship only the production executable and its required resources.

| CMake target | Purpose |
| --- | --- |
| `OpenMailStudio` | Production desktop app |
| `openmailstudio-workspace` | Development builds and protocol tests |
| `openmailstudio-cli` | Command-line and worker process tests |

Use a fresh build directory after switching to a different source layout. CMake options and preprocessor definitions start with `OPENMAILSTUDIO_`. Library targets start with `openmailstudio_`. The app and engine share the `openmailstudio` namespace.

| Path | Responsibilities |
| --- | --- |
| [engine/](engine/README.md) | NDB and LTP layers, PST writing, archive operations, conversion and shared protocols |
| `include/openmailstudio/` and `src/msg/` | Messages, attachments, search, recovery and export |
| `src/cli/` and `src/gui/` | Background workers, desktop windows and WebView2 |
| `src/gui/mcp/` | Local stdio server, client authorization and job history |
| [frontend/](frontend/README.md) | React workspace, translations and UI tests |
| `store/windows/` | Windows manifest, icons, privacy notice and Microsoft Store materials |

The native code uses C++20. Dependencies flow from `cli → msg → ltp → ndb → util`. The writer receives parsed values. Before changing how the engine interprets a field, consult [MS-PST](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-pst/) and the [libpff format notes](https://github.com/libyal/libpff/tree/main/documentation). Keep a reproducible test case with synthetic data.

## Application-only checks

Run these commands in PowerShell from the repository root. The default build compiles the test executables. The selected tests run locally.

```powershell
.\scripts\dev.cmd cmake --build build/OpenMailStudio --config Release --parallel 4
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
npm.cmd --prefix frontend test
```

`free_features` uses synthetic PST files to test EML and MSG export, cross-mailbox search, batch export, reconnection and access revocation. Automated MCP tests use temporary client directories.

Run `.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -N` to list available tests. Useful filters include `mcp_config`, `mcp_upgrade`, `mcp_history`, `multi_workspace`, `center_worker`, `export_faults` and `deep_recovery_test`. The full suite also covers conversion, performance and native windows.

`recovery_extent_test` exercises four damaged messages with attachments spanning allocation maps. It also checks that a claimed allocation in a gap prevents relinking. To test the same repairs beyond 4 GiB, run the optional command below. It generates 5,120 messages with 20 GiB of attachment data, checks the recovered EML payloads, rebuilds the PST and checks those attachments again after reopening. Allow about 65 GiB for both files and temporary output. The script takes no mailbox path and removes its own temporary files when finished.

```powershell
python tests/tools/check_recovery_scale.py build/OpenMailStudio/tests/Release/cli_fixture_builder.exe build/OpenMailStudio/Release/openmailstudio-cli.exe --work build/OpenMailStudio --rebuild
```

Replace `--rebuild` with `--dense` to test a high item count in a smaller file. This generates 132,008 messages across 516 folders, applies four different faults to the last four messages, and verifies their recovered attachments against the originals.

`recovery_parts_test` checks single-block and two-level attachment streams, repeated filenames, a message without attachments and 2,053 independent corrections in one mailbox. It compares rebuilt files with clean rebuilds and checks paged diagnostics. The worker accepts `review_page` with a generation, snapshot, offset and count (1–64) only in a recovery session. The initial scan returns a count, and subjects are read on demand. A skipped item remains ineligible for normal preview and export.

To check desktop interactions and the reading pane, run the following commands **from the frontend directory**. These tests simulate the desktop message bridge. Verify signed installations and connections to real clients separately.

```powershell
npm.cmd run build
$env:OPENMAILSTUDIO_UI_ASSETS = (Resolve-Path '../build/OpenMailStudio/workspace-ui').Path
.\node_modules\.bin\playwright.cmd test product-surfaces.spec.mjs multi.spec.mjs center.spec.mjs mcp.spec.mjs search-render.spec.mjs image-gallery.spec.mjs table-fit.spec.mjs recovery.spec.mjs --workers=3
.\node_modules\.bin\playwright.cmd test workspace.spec.mjs -g 'mailbox and message actions retain'
```

## Desktop window and reading pane

The [window host](src/gui/workspace_host.cpp) draws the [title bar](src/gui/workspace_caption.h). In high-contrast mode, Windows draws it. The main WebView2 surface starts below the title bar. A separate reader window displays the message body with scripts, web messages and host objects disabled.

Use coordinates relative to the main surface for the body rectangle and menu clipping. Add the title bar offset only when moving the reader window or opening a native menu.

Sidebar buttons use `IconCommand` with `tooltipPosition="after"`. Keep the read-only indicator below the mailbox name. Show the bottom bar only when a conversion window is minimized.

`workspace_caption_test` checks button hit areas under scaling, window bounds after maximizing and restoring, and the origin of the reading pane. `product-surfaces.spec.mjs` covers sidebar tooltips, keyboard focus, the language menu and the About dialog.

## About dialog and optional donations

The About dialog displays donation cards. **Open source licenses** shows the project license and third-party notices generated at build time. Each card sends only a provider ID to the host. The host opens only the predefined PayPal and Ko-fi URLs.

The app can show a reminder once for each of five milestones.

| Event | Reminder threshold |
| --- | ---: |
| Main window launches | 3 |
| Messages exported | 11 |
| Attachments exported | 11 |
| Successful PST repairs | 2 |
| Successful OST conversions | 2 |

Each counter advances independently. Failed and canceled operations do not count. A batch counts only items written successfully. MCP and command-line operations leave the counters unchanged.

**Maybe later** leaves the other milestones active. **Don’t ask again** disables all automatic reminders. The cards remain available in the About dialog. Windows stores the counters and preference under `HKEY_CURRENT_USER\Software\OpenMailStudio\Support`.

Build `workspace_support_test` first. It depends on the production executable. The CTest case checks embedded resources, allowed URLs, thresholds and preferences using an isolated registry key. With `OPENMAILSTUDIO_UI_ASSETS` set as above, run `support.spec.mjs` to check all ten languages, license text, reminders and simulated successful operations.

## Background resources

When opening a mailbox or entering the multi-mailbox workspace, the host calls [viewer_resources](src/gui/viewer_resources.h) to set the worker budget.

- The reader worker gets one quarter of available physical memory, rounded down to whole MiB and limited to 512–1,536 MiB. The host and WebView2 are outside this budget.
- Search uses half the logical processor count for decoding, rounded down and limited to 1–8 threads.

The frontend does not need to poll resource usage or request a configuration. Tests simulate a single processor, odd processor counts and high-capacity systems. Reader tests check that the body becomes visible again after dialogs and file prompts close.

## Local MCP server

The server name is `openmailstudio`. The portable app and Windows package keep separate registrations.

| Build | Registration directory |
| --- | --- |
| Portable | `%LOCALAPPDATA%\OpenMailStudio\McpDev` |
| Windows package | `%LOCALAPPDATA%\OpenMailStudio\Mcp` |

The Windows package uses the `OpenMailStudioMcp.exe` execution alias. Check ownership before updating a client entry. Revalidate the source file, destination directory and job authorization before writing. Keep mailboxes, temporary authorizations, logs and personal settings out of Git.

## Versioning and packaging

The [Windows manifest](store/windows/AppxManifest.xml) uses a four-part version. The UI and MCP omit the final component when it is zero. Keep the version in [package.json](frontend/package.json) and the root package versions in [package-lock.json](frontend/package-lock.json) in sync with the displayed version. The frontend build rejects a mismatch between the manifest and `package.json`. Update the localized release notes in [release.json](store/windows/release.json) for each release.

Run the [MSIX packaging script](scripts/package_msix.py) from the repository root. Choose an output directory that does not yet exist.

```powershell
.\scripts\dev.cmd python scripts/package_msix.py --build-dir build/OpenMailStudio --output-dir build/package
```

The script uses MakeAppx to pack and unpack the MSIX. It checks the manifest, file list and file hashes against the staged files. Signing, installation and submission are separate steps. Before publishing or submitting to the Store, verify the publisher, package identity, icon licenses, third-party notices, complete source for the release and build instructions.

### Publish a Windows release

1. Commit the reviewed changes directly to `main` with GitHub's [`createCommitOnBranch` API](https://github.blog/changelog/2021-09-13-a-simpler-api-for-authoring-commits/). Set `expectedHeadOid` to the reviewed tip. Check that GitHub shows **Verified** on the new commit before tagging it.
2. For a new version, point the lightweight `vX.Y.Z` tag at that commit. Run [Windows release](.github/workflows/windows-release.yml) on `main` with `build_only` off. Actions builds, tests, attests and uploads the standard and offline ZIPs directly to a draft.
3. Check both asset digests against the build attestation. Include the changes, download links, run, source commit, attestation and SHA-256 values in the release notes. Publish as the latest stable release. Check the public commit badge and both downloads.

For an explicitly approved reissue, supply the existing release ID as `replacement_release_id`. Actions stages a separate draft and leaves the public release in place. Verify the new assets first. Recheck the old tag and release ID, move the tag with a lease on its previous SHA, then publish the replacement under the original tag. Record the new checksums and the reason for the reissue.

## Historical test results

These counts come from separate runs with different test selections. They do not represent current suite totals.

| Change | CTest passed | Node.js passed | Playwright passed |
| --- | ---: | ---: | ---: |
| Window and sidebar updates | 19 | 28 | 57 |
| Automatic resource management | 18 | 28 | 55 |
| Version 1.0.0 directory reorganization | 33 | 28 | 50 |

For the 1.0.0 reorganization, all default Windows x64 Release targets built from an empty build directory. The checks used synthetic mailboxes and simulated UI interactions.

- CTest covered the workspace, attachments, browsing protocol, EML and calendar export, interrupted exports, and MCP registration, reconnection, history and revocation.
- Node.js tests covered models, folder export and language resources. Playwright covered desktop startup, the About dialog, attachments, multiple mailboxes, search highlighting, images, tables, the reader and MCP.
- The files unpacked by MakeAppx matched the staged files. The portable ZIP also passed a file-by-file comparison.
- The attachment export test retained its 180-character filename case after a cleanup fix for deeply nested Windows temporary paths. MCP tests used temporary client directories and verified that the current workspace executable was recognized while unknown programs and old preview filenames were rejected.

That run did not measure OST conversion, memory use or endurance. It did not install the MSIX or test an active client profile.

An earlier run exported 21 messages individually to both MSG and EML through the desktop backend. The production MCP server completed 51 consecutive queries in a temporary directory, exported 60 messages across three synthetic mailboxes and exported 21 attachments after a restart. It denied access before registration and after revocation. The table excludes that earlier run.
