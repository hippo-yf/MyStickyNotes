# MyStickyNotes

MyStickyNotes 是一个原生 C++ Windows 桌面便笺。支持中英文字体、局部字号与颜色、粗体、斜体、删除线、列表、主题色和窗口置顶。使用 Ctrl + [ 或 Ctrl + ] 调整整张便笺的行距。

当前版本 **1.0.11**，数据格式版本 **7**。支持逐条 note 的来源与修改时间、跨设备编辑与合并，以及按配置延迟和定期自动同步。

## 界面预览

<img src="docs/images/sticky-notes-example.png" alt="MyStickyNotes 原生窗口示例：今日计划、开发小记和发布步骤，展示中英文、无序与有序列表及富文本样式" width="560">

图中使用独立的[示例便笺](docs/images/example-notes.json)，展示普通段落、无序列表、有序步骤，以及粗体、斜体、删除线和文字配色，不含个人笔记。截图由[原生窗口渲染工具](tools/render_example.cpp)使用应用自身的界面代码生成。

如需体验示例，请先退出便笺并备份自己的 `bin/notes.json`，再将示例文件复制为 `bin/notes.json` 后打开程序。示例无需同步即可查看；请在配置好自己的仓库后再使用同步功能。

## 下载与运行

克隆仓库后运行 [bin/StickyNotes.exe](bin/StickyNotes.exe)（Windows x64）。更新时先退出程序，再运行 `git pull`，即可一起取得对应的源码、EXE 和同步脚本。首次启动时，程序会立即在同一目录创建 `notes.json`。备份此文件即可保留正文、排版与主题设置。

手动复制程序时，请同时复制 `bin/StickyNotes.exe`、`bin/sync.ps1` 和 `bin/note-records.ps1`，并保存在同一目录。更新后重新打开程序；各设备应使用同一新版程序和脚本。

## 本地保存

最后一次修改后，程序默认等待 5 秒将便笺写入 `bin/notes.json`。继续编辑会重新计时，拼音组合期间暂停计时。正常退出时会立即保存。

保存和同步写入时，`appVersion` 覆盖为当前程序版本，`cache-fmt-version` 覆盖为当前数据格式版本。这两个字段固定在 JSON 开头，依次为 `appVersion`、`cache-fmt-version`。即使正文未修改，旧版本号也会在保存时更新，且不会因此改变 note 的修改时间。

格式版本 7 使用 `notes` 对象保存现有记录，以稳定的记录 ID 为键，每条记录一行。普通段落和每个无序列表项各是一条记录；连续的完整有序列表是一条，重新开始编号的列表另起一条。自动换行不会拆分记录，手动输入的「1.」仍属于普通段落。

每条记录保存 `source`（原始设备 ID 和名称）、`modifiedBy`（最后修改设备）、`modifiedAt`（UTC ISO 8601 修改时间）、`kind`（段落或列表类型）和 `rtf`（富文本原始字节的十六进制编码）。`order` 保存显示顺序，`clock` 用于判断多设备的修改先后。删除后直接从 `notes` 移除整条记录，不保留历史正文和元数据；`removedNotes` 仅保存删除 ID 和版本计数，防止离线设备带回旧记录。旧版 `deleted: true` 记录会自动清理为这种最小同步标记。

设备 ID 保存在本机的 `bin/.device-id`，不会随便笺同步；请勿将此文件复制到另一台设备。首次打开旧版便笺会自动迁移。旧数据没有修改时间时，`modifiedAt` 留空表示未知；实际编辑后才记录时间。

## Gitee 多设备同步

各设备通过 Git 共用 Gitee 仓库中的一份 `notes.json`。所有记录在同一编辑区合并显示，都可以编辑。修改保存成功后，等待 `syncDelayMinutes` 分钟（默认 5 分钟）再同步；期间再次编辑会取消旧倒计时，重新保存成功后再计时。本地保存仍按 `saveDelaySeconds` 执行（默认 5 秒），拼音组合期间暂停保存与编辑同步计时。右下方同步按钮仍可立即同步。

即使本机没有修改，也会按 `syncIntervalMinutes` 定期同步，默认每 60 分钟一次，从程序启动或上次同步结束开始计时。有未保存或等待同步的修改时，优先等待编辑后的同步倒计时；同步任务不会重叠。编辑同步失败后会重新等待 `syncDelayMinutes` 再试，无修改时的定期同步失败则在下一个间隔重试。程序需要保持运行。

1. 在每台设备上安装 Git 和 SSH，并准备对目标 Gitee 仓库有读写权限的 SSH 密钥。
2. 启动便笺生成 `bin/notes.json`，然后退出程序以编辑配置。
3. 在已有的 JSON 中调整下表字段，重新打开程序，然后点击同步按钮。

首次 SSH 连接需要先核实并保存 Gitee 主机密钥。同步脚本启用严格主机校验，不会自动接受未知主机；若日志提示 `Host key verification failed`，请检查配置的 `knownHostsPath` 中是否已有可信的 Gitee 记录。

| 字段 | 默认值 | 用途 |
| --- | --- | --- |
| `giteeRepository` | `hippo-yf/my-sticky-notes-cache` | 目标 Gitee 仓库，填写 `所有者/仓库名`。 |
| `sshKeyPath` | `ssh/id_ed25519` | 本机 SSH 私钥的路径。 |
| `knownHostsPath` | `ssh/gitee_known_hosts` | 显式填空字符串时读取当前用户的 `~/.ssh/known_hosts`，通常位于 `C:/Users/你的用户名/.ssh/known_hosts`。 |
| `saveDelaySeconds` | `5` | 本地自动保存的延迟，单位为秒。 |
| `syncDelayMinutes` | `5` | 修改保存成功到 Gitee 自动同步的分钟数；再次编辑后重新保存、重新计时。 |
| `syncIntervalMinutes` | `60` | 无本地待同步修改时的定期同步间隔，单位为分钟。 |

两个 SSH 路径均支持绝对路径，相对路径从程序所在的 `bin` 目录解析。例如，已有项目专用主机密钥文件时，可设置 `"knownHostsPath": "ssh/gitee_known_hosts"`。选用的文件必须存在，并包含已核实的 Gitee 主机密钥。多台设备用户名不同时，留空可让每台设备使用各自用户目录中的文件。JSON 只记录密钥路径，私钥文件保存在本机。

同步按 note ID 合并，不再把整张便笺保存为本机快照。编辑来自其他设备的段落会更新该段落对应的 JSON 记录，保留原始来源，更新最后修改设备和时间；未修改的记录不更新修改时间。文字相同但 ID 不同的独立记录仍各自保留。

不同 note 的修改可直接合并。若两台设备离线修改了同一条 note，程序保留两个版本，其中冲突副本的 `conflictOf` 指向原记录；两份内容都显示并可继续编辑。删除也会同步，过期设备的旧版本不会恢复已删除记录。同一记录的并发删除和编辑以删除为准，不生成已删除内容的冲突副本。主题、字体偏好和连接配置沿用本机设置。

各设备请一起升级到支持格式版本 7 的程序及同步脚本。远端旧版数据会在副本中迁移后参与合并。同步先验证并上传合并结果，再替换本地文件；上传失败时本地内容保持不变，可再次点击同步。最近的远端原文件保存在 `bin/notes.remote.json`，本地替换前的副本保存在 `bin/notes.json.bak`。失败详情可查看 `bin/sync.log`。

`notes` 中移除已删除内容不会改写已有的 Git 提交历史，也不会清理之前生成的备份文件。`removedNotes` 是同步状态，不含被删除的正文；请保留这些标识，避免离线设备重新上传旧记录。

## 从源码构建

安装 Visual Studio 2022 Community 的「使用 C++ 的桌面开发」工作负载和 Windows SDK，在项目根目录运行 build.cmd。脚本选择 x64 工具链并输出 bin/StickyNotes.exe。

## 验证

测试覆盖段落与列表拆分、来源与修改时间、格式保存、自动同步计时、删除传播、并发冲突以及上传失败后的重试。Git 同步测试使用本地临时仓库，不访问真实 Gitee 仓库。先完成构建，再在 Visual Studio x64 Native Tools Command Prompt 中从项目根目录运行：

```bat
if not exist .build mkdir .build
cl /nologo /std:c++17 /EHsc /utf-8 /O2 tests\note_records.cpp /Fo:.build\tests.obj /Fe:.build\note-records-test.exe /link /subsystem:console user32.lib gdi32.lib comdlg32.lib
.build\note-records-test.exe .build\notes-native-test
copy /y bin\StickyNotes.exe .build\StickyNotes.exe
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests\sync-notes.ps1
```

## 许可证

[MIT](LICENSE)
