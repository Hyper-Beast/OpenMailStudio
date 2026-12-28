# OpenMailStudio · MCP 接口说明

客户端通过本地 stdio 连接 `openmailstudio`。实际参数和可选字段以当前连接的 `tools/list` 为准。[接入与示例](mcp-local.md)说明三端配置、授权和日志清理。

## 19 个工具

| 工具 | 用途与关键输入 | 返回内容 |
| --- | --- | --- |
| `find_mailboxes` | 给定本地目录，按需包含子目录。只列 OST/PST | 分页返回文件显示名、格式、大小、来源引用和无法访问的范围。仅枚举不打开整箱 |
| `get_mailbox_info`、`list_folders` | 指定路径或已发现的来源引用 | 来源、能力、可确认数量、目录层级及范围标识 |
| `search_messages` | 一个或多个邮箱、目录、关键词、发件人、收件人、主题、日期及可选正文匹配 | 结果集引用、覆盖情况、命中数和摘要页。默认不返回正文 |
| `get_message` | 邮件引用及需要的字段，正文按段获取 | 可读取的详情、纯文本、可用信头或附件列表，注明缺失和截断。禁止执行 HTML、加载远程图片 |
| `search_attachments` | 来源、文件名表达式、类型、大小、日期、发件人、主题、目录 | 返回附件及所属邮件引用、文件名、大小和可用状态。沿用附件中心通配符与类型规则 |
| `get_results` | 结果集引用、游标、页大小 | 稳定分页、下一游标、尚未完成或失败的来源 |
| `export_messages` | 选定邮件、完整结果集或目录范围，指定 EML 或 MSG、是否含子目录及输出目录 | 返回任务号、逐项统计、可用输出清单和失败原因。格式不支持时明确说明，不静默更换格式 |
| `export_attachments` | 指定附件、邮件中的附件或查询结果集，选择按月或按发件人分类、是否去重 | 批量提取并报告保存、跳过和失败。默认保留全部，明确要求去重时才检查内容 |
| `find_duplicate_attachments`、`export_manifest` | 在授权结果内查重或将邮件、附件元数据导出为 CSV | 返回重复组引用或清单位置，查重不删除原件 |
| `convert_ost_to_pst` | 单个 OST、目标 PST，默认整箱。给出筛选时走选择性转换 | 预检范围、任务号、写出与未完成统计。筛选不支持时拒绝，不回退到整箱 |
| `split_pst`、`merge_pst` | 一个 PST 与分卷规则，或多个有序 PST 与合并选项 | 各卷及各来源结果。保留目录和全部邮件为默认策略 |
| `check_pst`、`repair_pst` | 检查结构，或扫描后将可确认项目另存为新 PST | 返回实际验证范围、可恢复统计、未知范围及输出结果。检查本身不触发修复 |
| `get_job_status`、`cancel_job`、`get_job_report` | 本会话任务号 | 当前阶段、计数、取消回执、结果集、输出位置和报告摘要 |

## 来源、权限和会话

客户端只能在原连接中使用结果集、任务号与游标，重连后须重新查询。每次新写入使用唯一的 `requestId`。写入中断或收到请求冲突时先核对报告与实际文件，避免重复提交。

任务报告中的 `historyError` 表示本次历史记录写入失败。请以任务状态、保存计数和实际文件为准。连接保持期间，程序会重试保存历史记录，不会再次执行导出。

### 移动硬盘断开或任务意外中断

- 遇到 `source_changed` 时先核对源文件，再重新搜索。旧任务报告仍可在原连接中查看。重新分页和导出会再次核对来源。
- 遇到 `destination_changed` 或归档的 `plan.changed` 时，接回原盘并检查保存位置。盘符相同也可能指向另一块硬盘。批量导出请核对已保存、失败和未处理的项目，只补导缺少的部分。
- 批量导出出现 `exportError=disk_full` 时，程序停止继续写入，当前项计入 `writeFailed`，后续项目保留在 `remaining` 中。请先释放目标盘空间，核对已保存的文件，再补导缺少的项目。拆分或合并前的空间检查也可能返回 `space`。
- EML 或 MSG 导出出现 `exportError=reconcile_output` 时，程序未收到最后一封邮件的保存确认。请先检查 `unverifiedOutput` 指向的文件。这一封计入 `remaining`，不计入 `saved` 或失败清单。修复 PST 时如未收到保存确认，请先检查指定的目标文件。
- 收到 `reconcile_output` 时，先核对已发布文件和报告。请保留原始 `.work` 目录，勿复制到替代盘继续写入。整箱转换、筛选转换、拆分和合并支持用相同的来源、目标、程序版本及选项显式提交 `resume=true`，续转使用新的 `requestId`。从未生成工作目录的任务应先确认是否已产生输出。
- 分卷任务只将核验过的卷列入 `outputs`。检查 `remainingVolumes`、`unverifiedVolumes` 和 `archiveError`，再决定是否续转。

### 查重与结果范围

查重报告的 `groupCount` 是整次查重的重复组数。每页最多返回 4096 个附件引用，同一组可以跨页。若有 `nextGroupMemberOffset`，将它作为 `groupMemberOffset`，用原任务号调用 `get_job_report` 读取下一页。将每页的 `groups[i]` 追加到编号为 `firstGroupIndex + i` 的组中，编号从 0 开始。读取后续页无需重新查重。

读取 `coverage`、`perSource` 后再解读命中数。`sourceIndex` 从 0 开始，对应 `perSource` 的位置。使用部分结果继续处理前须确认缺失范围，并显式设置 `allowPartial=true`。

所有本地功能免费。客户端仍须经用户授权。附件格式、文件损坏、磁盘空间和资源上限都可能影响结果。核对 `saved`、`remaining`、`unsupported`、`readFailed` 与 `writeFailed`，避免重复写入。

## 分页与任务结果

**按需返回搜索结果**　邮件和附件搜索及其 `get_results` 页面使用以下三种视图。每页最多 100 条。结果集保留完整匹配项，所有视图都提供 `resultId`、总数、覆盖情况和来源状态。

| view | 用法 |
|---|---|
| count | 统计或批量导出。只返回统计和引用，rows 为空，不传 cursor。按 resultId 导出全部匹配项，无需先翻页 |
| summary（默认） | 每页 5 条。多个来源时用从 0 开始的 sourceIndex 指向 perSource。可用 pageSize 指定数量 |
| detail | 完整元数据，每页默认 20 条。get_results 省略 cursor 从头读取，传入 nextCursor 继续读取 |

**CSV 清单**　`export_manifest` 在 `mailbox` 列写入邮箱文件名。多个来源的文件名相同或仅大小写不同时，会在文件名后附加 ` | sourceIndex=0` 等标记。编号对应 `perSource` 中从 0 开始的位置，即使某个来源读取失败，后面的编号也保持不变。清单不含邮箱所在路径。

**正文与信头**　搜索不返回正文。get_message 未传 fields 时返回基础信息。指定字段时保留状态和截断信息，只附带所选字段。首次读取正文或信头默认 512 个 UTF-16 单元，按 nextOffset 或 nextHeaderOffset 续读默认 4096 个单元。明确要求通读时可指定 length，最大 32768。

**结果与任务**　提交后最多等 300 毫秒，完成即返回报告。仅 queued、running、cancelling 需要继续等待。get_job_report 默认等待 1000 毫秒，可传 waitMs（0 到 2000）。export_messages 和 export_attachments 也可用 waitMs 调节首次等待。partial 已结束，应报告已保存、重复、失败和范围限制。用户未要求时不要自动重试。重复提交相同写入请求号返回已有任务。保留客户端取消和界面取消。

**导出路径**　邮件与附件的导出报告默认列出目录和最多 3 个样例，保留各项计数、失败和来源信息。需要其余路径时把 nextOutputOffset 作为 get_job_report 的 outputOffset，每页最多 20 条。路径仅保留在当前会话内，缓存预算 16 MiB。若 pathsLimited 为真，缓存未包括全部路径，以目录和实际保存计数为准。

**导出范围**　按文件夹导出也会返回搜索范围。多邮箱查询后，若某一来源在导出时被替换，报告保留其他来源的保存结果，覆盖范围为 partial。perSource 中的 status 表示原搜索状态，exportError 记录导出阶段的来源错误。已知数量的邮件或附件计入 readFailed。按邮件提取附件时，未能扫描的邮件数单列在 unscannedMessages 中，附件数量仍未知。

**批量写入**　处理前核对来源、快照、权限、目标和可用空间。已选条目数应等于已保存、重复跳过、受限、不支持、读失败、写失败与未处理之和。未完成扫描的未知数量另列。没有结果时不产生空 PST。保留现有单附件 150 MiB 限制。普通导出同名自动编号，显式 PST 目标已存在时报告冲突，禁止覆盖。
