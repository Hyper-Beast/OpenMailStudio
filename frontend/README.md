# OpenMailStudio workspace frontend

This directory contains the React and Fluent UI code for the desktop app. The browser demo and the WebView2 desktop host share components and use separate entry points.

| File | Purpose |
| --- | --- |
| [src/main.jsx](src/main.jsx) | Runs the offline browser demo with a synthetic mailbox, search and a separate reader window |
| [src/Desktop.jsx](src/Desktop.jsx) | Uses the desktop host to access local files, background jobs and MCP settings |
| [build.mjs](build.mjs) | Selects the entry point, reads the version from the [Windows manifest](../store/windows/AppxManifest.xml) and builds the JavaScript, CSS, HTML and desktop resources |
| [notices.mjs](notices.mjs) | Collects third-party notices using the bundle contents and locked dependency versions |

## Run the browser demo

Install Node.js 22.12 or later and npm. Run these PowerShell commands from the `frontend` directory.

```powershell
npm.cmd ci
npm.cmd run build
Start-Process .\dist\index.html
```

Keep the HTML, JavaScript and CSS together in `dist`. The page opens directly in a browser and needs no server. Allow pop-ups to try the separate reader window.

## Run frontend tests

```powershell
npm.cmd test
npm.cmd run test:ui
```

The first command runs the model and folder export tests. The second rebuilds the demo and runs the Playwright suite. Playwright uses the installed Microsoft Edge on Windows and Chromium on other platforms. If needed, run `npx playwright install chromium`. Set `UI0_BROWSER_CHANNEL` to select another compatible browser channel.

The full UI suite includes OST to PST conversion. For a smaller set of workspace tests, follow the [application-only checks](../DEVELOPMENT.md#application-only-checks) to prepare the desktop assets and select the relevant Playwright tests.

## Test the desktop workspace

Follow the [project build instructions](../README.md#build-and-test) and run `openmailstudio-workspace.exe`. Keep the worker executables from the same build alongside it. Use a synthetic mailbox or a read-only sample you have permission to access.

Browser tests simulate desktop interactions. Run CTest separately for native file access, WebView2, permissions and window lifetimes. The [rendering sample generator](tools/make-render-sample.py) creates test messages for visual comparisons of body text, tables, signatures and inline images.
