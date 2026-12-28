# OpenMailStudio 开发说明

## 代码与构建

在同一个工作树维护桌面程序、MCP 和转换引擎。生产入口为 `OpenMailStudio`，`openmailstudio-workspace` 用于开发和协议测试，`openmailstudio-cli` 用于命令行和工作进程测试。交付时只包含正式程序和配套资源。基础准备见 [README](README.md#build-and-test)。

CMake 选项和编译宏采用 `OPENMAILSTUDIO_` 前缀，库目标采用 `openmailstudio_` 前缀。应用和引擎共用 `openmailstudio` 命名空间。切换到新的目录结构后使用空构建目录重新配置。

| 路径 | 职责 |
| --- | --- |
| [engine/](engine/README.md) | NDB、LTP、PST 写入、归档、转换和共用协议 |
| `include/openmailstudio/`、`src/msg/` | 邮件、附件、搜索、恢复和导出接口 |
| `src/cli/`、`src/gui/` | 后台工作进程、桌面窗口和 WebView2 |
| `src/gui/mcp/` | 本地 stdio 服务、客户端授权和任务记录 |
| [frontend/](frontend/README.md) | React 工作区、多语言界面及其测试 |
| `store/windows/` | Windows 清单、图标、隐私说明和商店资料 |

使用 C++20。依赖方向为 `cli → msg → ltp → ndb → util`。写入层接收解析后的值。变更格式字段前，查阅 [MS-PST](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-pst/) 及 [PFF 格式资料](https://github.com/libyal/libpff/tree/main/documentation)，保留可复现的合成用例。

## Application only checks

在根目录执行以下命令。默认构建会编译测试程序。选定的测试只运行本地用例。

```powershell
.\scripts\dev.cmd cmake --build build/OpenMailStudio --config Release --parallel 4
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
npm.cmd --prefix frontend test
```

`free_features` 用合成 PST 验证 EML、MSG、多个邮箱搜索、批量导出、重连和撤销授权。MCP 自动化测试使用临时客户端目录。常用补充用例包括 `mcp_config`、`mcp_upgrade`、`mcp_history`、`multi_workspace`、`center_worker` 和 `export_faults`。使用 `ctest -N` 列出测试，按任务选择范围。完整套件也包含转换、性能和原生窗口用例。

在 `frontend` 下执行 `npm.cmd run build`，然后运行以下命令检查桌面交互和阅读窗。界面用例使用模拟的本地消息桥。真实签名安装和客户端接入需要单独验证。

```powershell
$env:OPENMAILSTUDIO_UI_ASSETS = (Resolve-Path '../build/OpenMailStudio/workspace-ui').Path
.\node_modules\.bin\playwright.cmd test product-surfaces.spec.mjs multi.spec.mjs center.spec.mjs mcp.spec.mjs search-render.spec.mjs image-gallery.spec.mjs table-fit.spec.mjs --workers=3
.\node_modules\.bin\playwright.cmd test workspace.spec.mjs -g 'mailbox and message actions retain'
```

## 桌面窗口与阅读区

[窗口宿主](src/gui/workspace_host.cpp) 负责绘制[标题栏](src/gui/workspace_caption.h)，在高对比度模式下使用系统标题栏。主界面 WebView2 以标题栏下方为原点。正文由隔离的阅读窗口显示，脚本、Web 消息和宿主对象均禁用。正文矩形和菜单裁剪使用主界面的局部坐标，只在移动正文窗口或弹出原生菜单时加上标题栏偏移。

主界面的侧栏按钮使用 `IconCommand` 和 `tooltipPosition="after"`。邮箱名称下方保留只读提示，底栏只在有收起的转换窗口时显示。

窗口与侧栏调整后，19 项 CTest、28 项 Node.js 用例和 57 项 Playwright 用例通过。`workspace_caption_test` 验证缩放后的按钮区域、最大化与还原后的窗口边界及正文原点。`product-surfaces.spec.mjs` 覆盖侧栏按钮的悬停提示、键盘焦点、语言菜单和关于对话框。

## 关于页与自愿赞助

关于页直接显示赞助卡片。点击「开源许可」可查看项目许可和构建时生成的第三方声明。赞助卡片只向宿主发送渠道标识，宿主只允许打开预设的 PayPal 和 Ko-fi 地址。

主窗口第 3 次启动、累计成功导出第 11 封邮件或第 11 个附件、第 2 次成功修复 PST、第 2 次成功转换 OST 各触发一次。每项单独计数，失败和取消的条目不计入。批量导出仅统计已写入的条目。选择「稍后再说」后保留其他触发条件。「不再提醒」关闭全部自动提醒，不影响关于页。计数和偏好位于当前用户的 `Software\OpenMailStudio\Support`。MCP 和命令行不参与计数。

验证时先构建 `workspace_support_test`，它依赖正式程序。对应 CTest 检查 EXE 资源、固定地址和隔离注册表里的阈值及偏好。设置上文的 `OPENMAILSTUDIO_UI_ASSETS` 后运行 `support.spec.mjs`，覆盖 10 种语言、许可原文、提醒和模拟成功事件。

## 后台资源管理

单邮箱打开时和进入多邮箱工作区时，宿主通过 [viewer_resources](src/gui/viewer_resources.h) 计算预算。后台读取进程分配可用物理内存的四分之一，取整到 MiB，最低 512 MiB，最高 1536 MiB。搜索解码线程数取逻辑处理器数量的一半，向下取整，限制在 1 到 8 之间。预算不包括宿主与 WebView2。前端无需轮询资源或发送配置请求。

自动管理改动的定向复测通过了 18 项 CTest、28 项 Node.js 测试和 55 项 Playwright 测试。预算计算用例使用模拟输入，覆盖单核、奇数逻辑处理器和高配置机器。阅读窗用例验证了对话框和文件提示关闭后正文区域恢复。

## 1.0.0 目录整理时的定向验收

Windows x64 Release 全部默认目标从空构建目录编译通过。以下为合成数据和模拟界面的定向检查结果。

| 范围 | 结果 |
| --- | --- |
| CTest | 33 项通过，覆盖工作区、附件、浏览协议、EML 导出与日历、导出中断和 MCP 注册、重连、日志与撤销 |
| Node.js | 28 项通过，覆盖模型、文件夹导出和语言资源 |
| Playwright | 50 项通过，覆盖桌面入口、关于页、附件、多邮箱、搜索高亮、图片、表格、阅读窗和 MCP |
| 发行包 | MakeAppx 解包与暂存文件校验一致，便携 ZIP 的文件逐个比对通过 |

本轮修复了附件导出测试在 Windows 深层临时目录中的清理问题。保留 180 字符的长附件名用例。MCP 授权测试使用临时客户端目录，验证了当前工作区程序可识别，未知程序和旧预览文件名会被拒绝。

此前的补充验收使用桌面后端对 21 封邮件逐封导出 MSG 和 EML。正式程序的 MCP 在临时目录完成 51 次连续查询，跨 3 个合成邮箱导出 60 封邮件，进程重启后导出 21 个附件。无注册和撤销注册两种情况都拒绝访问。这些历史结果未计入本轮用例数。

本轮没有执行 OST 转 PST、内存占用或长时间稳定性测试。未安装 MSIX，也未用正在使用的客户端配置做接入测试。

## 本地 MCP

服务名为 `openmailstudio`。便携版和 Windows 包使用各自的注册目录 `%LOCALAPPDATA%\OpenMailStudio\McpDev` 和 `%LOCALAPPDATA%\OpenMailStudio\Mcp`。Windows 包使用 `OpenMailStudioMcp.exe` 别名。客户端更新前核对条目所有权，写入前重新验证源文件、目标目录和任务授权。不要把邮箱、临时授权、日志或个人配置提交到仓库。

## 版本与打包

清单使用四段版本，界面和 MCP 在末段为零时显示三段版本。同步更新前端包及其锁文件的根版本和 `store/windows/release.json`。版本不一致时构建会报错。

```powershell
.\scripts\dev.cmd python scripts/package_msix.py --build-dir build/OpenMailStudio --output-dir build/package
```

输出目录必须是新目录。脚本使用 MakeAppx 打包并解包比对清单、文件列表和摘要。它不会签名、安装或提交。当前包标识是本地开发值。公开或提交商店前，核对发布者和包标识、图标授权、第三方声明、版本对应的完整源码和构建说明。
