# OpenMailStudio

OpenMailStudio 是 Windows x64 上的离线邮件工作区。当前版本为 **1.0.0**。桌面程序和内置转换引擎在本仓库共同维护。所有本地功能免费，无需注册产品账号。

- 浏览 OST、PST、MSG 和 EML，查看邮件正文、联系人和日历。
- 在多个邮箱中查找邮件和附件，按条件筛选、查重并批量保存。
- 导出 EML、MSG、PDF 或 CSV，检查、修复、拆分和合并 PST。
- 通过内置引擎将 OST 转为 PST。
- 可选的本地 MCP 服务提供查询、导出和任务报告。仅在用户主动配置后供相应客户端使用。

使用时请保留源文件备份。邮件在本机处理，第三方 AI 客户端可能将查询结果或正文发送给它的服务商。

[使用说明](docs/usage.md) · [连接 MCP](docs/mcp-local.md) · [接口说明](docs/mcp-server.md) · [隐私说明](PRIVACY.md)

## 构建和测试

在 Windows x64 上安装 Visual Studio 2022 或 2026 的 C++ 桌面工具、Windows SDK、CMake、Python 3.11 或更新版本、Node.js 22 或更新版本，以及 WebView2 Runtime。开发时还需要解压官方 Microsoft.Web.WebView2 NuGet SDK。以下示例使用 PowerShell，从仓库根目录执行。

```powershell
$env:WEBVIEW2_SDK_DIR = (Resolve-Path 'build/deps/Microsoft.Web.WebView2.1.0.4370.26').Path
npm.cmd ci --prefix prototypes/mail-workspace
.\scripts\dev.cmd cmake --preset OpenMailStudio
.\scripts\dev.cmd cmake --build --preset OpenMailStudio
```

主程序是 `build/OpenMailStudio/Release/OpenMailStudio.exe`。源代码已包含 [engine](engine/README.md)，无需单独检出其他仓库。构建测试和打包请参阅[开发说明](DEVELOPMENT.md)。

## 许可证

本项目自有代码和集成的引擎采用 **GNU General Public License version 3 only**（SPDX 标识符 `GPL-3.0-only`）。详见 [LICENSE](LICENSE)。本程序按现状提供，不附带担保。

第三方代码、组件和素材保留各自的许可及署名，见[第三方声明](THIRD_PARTY_NOTICES.txt)及[引擎说明](engine/THIRD_PARTY_NOTICES.txt)。桌面程序的关于窗口可查看打包组件的许可。
