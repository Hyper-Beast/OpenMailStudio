# OpenMailStudio 1.0.1

- Batch exports show progress and identify skipped messages by subject and ID. Copy the failure list to review or retry those messages.
- Review warnings for saved messages separately. The report groups messages by reason and shows the folder path for folder exports.
- EML export cleans control characters in subjects, display names and attachment names. It reports each change and keeps the original archive untouched. Invalid email addresses and content IDs still require review.

# OpenMailStudio 1.0.0

首个独立版本，面向 Windows x64。OpenMailStudio 的所有功能完全免费，未来也没有收费计划。

- 转换引擎源码纳入 `engine/`，由同一项目构建和维护。转换窗口没有外部项目链接。
- 邮箱浏览和搜索自动分配后台资源，无需手动设置内存和 CPU 比例。
- 工作区使用浅蓝色自绘标题栏，高对比度模式下沿用系统标题栏。侧栏按钮统一使用右侧悬停和键盘焦点提示。
- 只读状态显示在邮箱名称下方。窗口底部只在转换窗口收起时显示任务入口。
- 正式程序在本地运行。MCP 使用独立的 `openmailstudio` 服务名，只有主动配置的客户端可以接入。
- 自有代码和集成引擎采用 GPL-3.0-only。第三方组件保留各自许可。
- 界面和 MCP 版本为 `1.0.0`，Windows 清单与文件版本为 `1.0.0.0`。

GitHub 便携版未签名，请完整解压后运行。下载地址和校验值见[发布页](https://github.com/Hyper-Beast/OpenMailStudio/releases/tag/v1.0.0)。
