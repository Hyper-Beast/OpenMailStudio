# OpenMailStudio with WebView2 for Windows x64

Extract the entire ZIP to a new folder on a local drive. Keep the `WebView2` folder next to `OpenMailStudio.exe` and run the executable. No runtime installer or online download is required. Avoid running from a network share or inside the ZIP.

The main window and HTML reader load Microsoft's Fixed Version Runtime from this folder. The runtime does not update itself. For updates, download a refreshed bundle or switch to the standard portable ZIP in a separate folder with the installed Evergreen Runtime.

## Windows 10

On Windows 10, Microsoft requires two application package groups to have read and execute access to the extracted runtime. If the bundled browser cannot start, open PowerShell in the extracted app folder and run the following commands only for the WebView2 subfolder.

```powershell
icacls.exe ".\WebView2" /grant '*S-1-15-2-2:(OI)(CI)(RX)'
icacls.exe ".\WebView2" /grant '*S-1-15-2-1:(OI)(CI)(RX)'
```

Windows 11 does not require this step. See [Microsoft's Fixed Version distribution instructions](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/distribution#details-about-the-fixed-version-runtime-distribution-mode).

## Runtime notices

The Microsoft Edge WebView2 Runtime is a separate Microsoft product distributed under Microsoft's terms. The original runtime files and component notices are in the `WebView2` folder. See [Microsoft Edge WebView2 downloads and terms](https://developer.microsoft.com/en-us/microsoft-edge/webview2/).
