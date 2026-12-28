# OpenMailStudio 开发说明

## 代码与构建

在同一个工作树维护桌面程序、MCP 和转换引擎。生产入口为 `OpenMailStudio`，`ost2pst-workspace` 用于开发和协议测试。交付时只包含正式程序。基础准备见 [README](README.md#构建和测试)。

| 路径 | 职责 |
| --- | --- |
| `engine/` | NDB、LTP、PST 写入、归档、转换和共用协议 |
| `include/ost2pst/`、`src/msg/` | 邮件、附件、搜索、恢复和导出接口 |
| `src/cli/`、`src/gui/` | 后台工作进程、桌面窗口和 WebView2 |
| `src/gui/mcp/` | 本地 stdio 服务、客户端授权和任务记录 |
| `prototypes/mail-workspace/` | React 工作区、多语言界面及其测试 |
| `store/windows/` | Windows 清单、图标、隐私说明和商店资料 |

使用 C++20。依赖方向为 `cli → msg → ltp → ndb → util`。写入层接收解析后的值。变更格式字段前，查阅 [MS-PST](https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-pst/) 及 [PFF 格式资料](https://github.com/libyal/libpff/tree/main/documentation)，保留可复现的合成用例。

## Application only checks

在根目录执行以下命令。默认构建会编译测试程序。选定的测试只运行本地用例。

```powershell
.\scripts\dev.cmd cmake --build build/OpenMailStudio --config Release --parallel 4
.\scripts\dev.cmd ctest --test-dir build/OpenMailStudio -C Release -R free_features --output-on-failure
npm.cmd --prefix prototypes/mail-workspace test
```

`free_features` 用合成 PST 验证 EML、MSG、多个邮箱搜索、批量导出、重连和撤销授权。MCP 自动化测试使用临时客户端目录。常用补充用例包括 `mcp_config`、`mcp_upgrade`、`mcp_history`、`multi_workspace`、`center_worker` 和 `export_faults`。使用 `ctest -N` 列出测试，按任务选择范围。完整套件也包含转换、性能和原生窗口用例。

在 `prototypes/mail-workspace` 下执行 `npm.cmd run build`。可用 `.\node_modules\.bin\playwright.cmd test product-surfaces.spec.mjs multi.spec.mjs center.spec.mjs mcp.spec.mjs` 检查桌面交互。界面用例使用模拟的本地消息桥。真实签名安装和客户端接入需要单独验证。

## 1.0.0 定向验收

Windows x64 Release 全部默认目标从空构建目录编译通过。以下为合成数据和模拟界面的定向检查结果。

| 范围 | 结果 |
| --- | --- |
| CTest | 24 项通过，覆盖工作区、附件、浏览器协议、导出中断和 MCP 注册、重连、日志与撤销 |
| Node.js | 28 项通过，覆盖模型、文件夹导出和语言资源 |
| Playwright | 48 项通过，覆盖桌面入口、关于页、附件、多邮箱、保存、PDF、恢复与 MCP |
| 发行包 | MakeAppx 解包与暂存文件校验一致，便携 ZIP 的六个文件逐个比对通过 |

使用桌面后端对 21 封邮件逐封导出 MSG 和 EML。正式程序的 MCP 在临时目录完成 51 次连续查询，跨 3 个合成邮箱导出 60 封邮件，进程重启后导出 21 个附件。无注册和撤销注册两种情况都拒绝访问。使用发行资源重复验证关于页版本、许可证和转换窗口无外链。重复验证未计入上表用例数。

本轮没有执行 OST 转 PST、内存占用或长时间稳定性测试。未安装 MSIX，也未用正在使用的客户端配置做接入测试。

## 本地 MCP

服务名为 `openmailstudio`。便携版和 Windows 包使用各自的注册目录 `%LOCALAPPDATA%\OpenMailStudio\McpDev` 和 `%LOCALAPPDATA%\OpenMailStudio\Mcp`。Windows 包使用 `OpenMailStudioMcp.exe` 别名。客户端更新前核对条目所有权，写入前重新验证源文件、目标目录和任务授权。不要把邮箱、临时授权、日志或个人配置提交到仓库。

## 版本与打包

清单使用四段版本，界面和 MCP 在末段为零时显示三段版本。同步更新前端包及其锁文件的根版本和 `store/windows/release.json`。版本不一致时构建会报错。

```powershell
.\scripts\dev.cmd python scripts/package_msix.py --build-dir build/OpenMailStudio --output-dir build/package
```

输出目录必须是新目录。脚本使用 MakeAppx 打包并解包比对清单、文件列表和摘要。它不会签名、安装或提交。当前包标识是本地开发值。公开或提交商店前，核对发布者和包标识、图标授权、第三方声明、版本对应的完整源码和构建说明。
