# OpenMailStudio 工作区前端

这个目录包含正式桌面程序使用的 React 与 Fluent UI 源码。浏览器演示和 WebView2 桌面宿主共用组件，入口不同。

| 入口 | 用途 |
| --- | --- |
| [src/main.jsx](src/main.jsx) | 浏览器演示使用合成邮箱，可离线浏览、搜索和试用独立阅读窗 |
| [src/Desktop.jsx](src/Desktop.jsx) | 桌面工作区通过宿主访问本地文件、后台任务和 MCP 设置 |
| [build.mjs](build.mjs) | 选择入口并生成 JS、CSS、页面与桌面版资源。版本取自 [清单](../store/windows/AppxManifest.xml) |
| [notices.mjs](notices.mjs) | 从打包结果和锁定版本收集组件声明 |

## 浏览器演示与测试

在本目录使用 Node.js 22.12+ 和 npm，运行以下 PowerShell 命令。

```powershell
npm ci
npm run build
Start-Process .\dist\index.html
```

保留 `dist` 内的 HTML、JS 和 CSS。用浏览器打开页面即可使用合成数据，无需启动服务器。允许弹窗后可试用独立阅读窗。

```powershell
npm test
npm run test:ui
```

第一条命令运行模型测试。第二条先重建页面，再用 Playwright 验证界面。Windows 默认使用已安装的 Edge，其他平台默认使用 Chromium，可先运行 `npx playwright install chromium`。可通过 `UI0_BROWSER_CHANNEL` 指定兼容的浏览器通道。

完整界面套件包含 OST 转 PST 流程。只验证应用侧时，先按[定向回归说明](../DEVELOPMENT.md#application-only-checks)核对 Playwright 用例及其依赖，再运行选定范围。

## 桌面复测

按[项目构建说明](../README.md#build-and-test)构建并运行 `openmailstudio-workspace.exe`。保留同一构建目录中的工作进程，使用合成邮箱或已授权的只读样本。浏览器用例覆盖模拟交互，原生文件、WebView2、权限和窗口生命周期需另跑 CTest。

- [渲染样张生成器](tools/make-render-sample.py)用于人工对比正文、表格、签名和内嵌图片。样张只用于测试。
