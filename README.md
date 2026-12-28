# WindowsPerfAdjuster

Windows 命令行进程性能调优工具，使用 C++17 与公开 Win32 API。日常使用主要有两条路径：

- **配置应用的官方策略**：用 `winperf policy` 读取、预览、修改并回滚 Edge、Chrome、Firefox、VS Code、OneDrive、Zoom 的官方策略。策略由应用自己执行，重启后仍然有效。
- **临时调整正在运行的进程**：用 `winperf inspect` 查看进程，用 `winperf apply` 修改优先级、CPU 亲和性、CPU Sets、内存优先级或节流提示。支持单个 PID、按映像名匹配的全部进程，以及整个进程树。

> `policy apply` 与 `policy rollback` 默认只预览，必须显式加 `--apply` 才会写入或恢复。`apply` 是立即生效的临时运行时调整，不是持久规则。
>
> 本文是**使用指南**。技术原理、实现细节、实验数据和参考链接见 [docs/technical-background.md](docs/technical-background.md)；每个策略的功能、取值与代价见 [docs/policies.md](docs/policies.md)。

## 1. 获取程序

### 下载已发布版本（v1.2.0）

GitHub Release：[v1.2.0](https://github.com/AiProgram/WindowsPerfAdjuster/releases/tag/v1.2.0)

| 平台 | 单文件下载 | 压缩包（含 README、LICENSE、docs 文档） |
|---|---|---|
| Windows x64 | [winperf-v1.2.0-windows-x64.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x64.exe) | [winperf-v1.2.0-windows-x64.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x64.zip) |
| Windows x86 | [winperf-v1.2.0-windows-x86.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x86.exe) | [winperf-v1.2.0-windows-x86.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x86.zip) |
| Windows ARM64 | [winperf-v1.2.0-windows-arm64.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-arm64.exe) | [winperf-v1.2.0-windows-arm64.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-arm64.zip) |

发布包是静态链接的 Release 可执行文件，无需另装 Visual C++ 运行库；下载后可核对 Release 附带的 `SHA256SUMS.txt`。

> **版本提示**：上表 v1.2.0 不含 v1.3.0 新增的 `--app` / `--include-descendants` 多进程功能。当前源码版本为 **v1.3.0**，对应的 GitHub Release 尚未发布，请按下节从源码构建。

### 从源码构建（v1.3.0）

需要 Windows 10 1709 及以上、PowerShell，以及安装了 C++ 桌面开发工作负载的 Visual Studio / Build Tools。在仓库根目录运行：

```powershell
pwsh -File .\build.ps1
.\build\winperf.exe --version
```

默认按当前主机架构生成 Release 版 `build\winperf.exe`；也可指定 `-Architecture x64|x86|ARM64`。CMake、三架构打包和自动化验证见 [技术文档的构建与验证一节](docs/technical-background.md#构建与验证)。

下文示例统一写作 `.\build\winperf.exe`；如果使用下载的单文件或已加入 `PATH`，换成对应的 `winperf` 路径即可。

## 2. 命令总览

先看这张表，再跳到对应章节。

| 命令 | 用途 | 是否修改系统 |
|---|---|---|
| `winperf policy list` / `profiles` / `show` | 阅读策略说明、预设配置档、本机当前策略值 | 否，只读 |
| `winperf policy apply` | 预览或应用官方策略；默认仅预览 | 只有加 `--apply` 才写入 |
| `winperf policy rollback` | 预览或按备份恢复策略；默认仅预览 | 只有加 `--apply` 才恢复 |
| `winperf policy demo` | 用模拟注册表和临时文件跑通应用 → 读回 → 回滚 | 否，不碰真实策略 |
| `winperf inspect` | 查看单个、同名多个或整棵进程树的当前状态 | 否，只读 |
| `winperf apply` | 立即临时调整进程的调度/内存/电源提示；每项读回验证 | 是，立即生效但不持久 |
| `winperf info` | 查看系统架构、逻辑 CPU、可用亲和性掩码与 CPU Sets | 否 |
| `winperf demo` | 运行内置对照实验，观察各种调优机制的实际效果 | 只调整本工具启动的临时工作负载 |
| `winperf worker` | `demo` 使用的内部工作负载进程 | 一般不直接使用 |
| `winperf --help` / `<命令> --help` / `--version` | 查看总帮助、子命令帮助、版本 | 否 |

**怎么选？** 想让某个应用长期、官方支持地减少后台占用或限制网络，用 `policy`；只想临时压一下当前正在运行的进程，用 `inspect` + `apply`；想安全地亲手看效果，先跑 `policy demo` 或 `demo`。

## 3. policy：读取、修改与回退官方策略

`winperf policy` 管理下列应用的官方策略。它只写官方文档规定的注册表位置或 Firefox 的 `distribution\policies.json`，不写私有配置、不改可执行文件。

| 应用 | `--app` 取值 | 默认配置档 | 主要调控内容 |
|---|---|---|---|
| Microsoft Edge | `edge` | `edge-savings` | 标签页休眠开关与空闲超时、电池供电时的能量节省 |
| Google Chrome | `chrome` | `chrome-low-background` | Memory Saver 开关与节省档位、后台模式、硬件加速、遮挡检测 |
| Mozilla Firefox | `firefox` | `firefox-low-overhead` | 硬件加速、登录自启、遥测、远程改进、DNS 预取 |
| Visual Studio Code | `vscode` | `vscode-managed` | 更新检查节奏、产品遥测级别 |
| Microsoft OneDrive | `onedrive` | `onedrive-auto` | 自动/百分比/固定上传下载限速、登录前流量 |
| Zoom Workplace | `zoom` | `zoom-bandwidth` | 上下行带宽限制；另有 `zoom-qos` 独立媒体端口档 |

预设档的完整键值可用 `winperf policy profiles` 查看；每个策略控制什么、每个取值意味着什么、有什么代价，用 `winperf policy list --app <应用>` 阅读。本文只讲操作流程，逐项详解与官方来源见 [docs/policies.md](docs/policies.md)。

### 3.1 阅读：先看能改什么，再看本机当前值

这三个只读命令用途不同：

```powershell
# 读“菜单”：某应用支持哪些策略、每档取值是什么意思、有什么代价（带官方链接）
.\build\winperf.exe policy list --app chrome
.\build\winperf.exe policy list --app firefox

# 读“套餐”：有哪些预设配置档、每个档具体写哪些策略值
.\build\winperf.exe policy profiles
.\build\winperf.exe policy profiles --app onedrive

# 读“现状”：检测已安装应用，并查看本机真实注册表/策略文件中当前配置了什么
.\build\winperf.exe policy show
.\build\winperf.exe policy show --app edge
.\build\winperf.exe policy show --app chrome
.\build\winperf.exe policy show --app firefox
```

- `policy list` 不会读取本机配置，只介绍工具支持的策略；加 `--json <文件>` 可保存结构化说明供脚本使用。
- `policy profiles` 列出可直接传给 `policy apply --profile <id>` 的配置档；`--app` 可筛选，`--json <文件>` 可导出。
- `policy show` 只读查看实际配置值（注册表值旁会标注中文含义），支持 `--app`、`--firefox-dir <目录>`、`--json <文件>`；不修改任何内容。

### 3.2 修改：选策略 → 预览 → 确认写入

`policy apply` **默认是 DRY-RUN**：只显示将写入的目标、当前值、新值和含义，不创建备份、不写注册表或文件。确认预览符合预期后，**在原命令末尾加 `--apply`** 才会真正写入。

#### 选策略的三种方式

| 方式 | 写法 | 说明 |
|---|---|---|
| 用预设配置档 | `--profile <id>` | 可重复；如 `edge-savings`、`chrome-low-background`、`onedrive-fixed`。先查 `policy profiles` |
| 用某应用的默认档 | `--app <应用>` | 不带其他选择参数时使用上表默认档；也可用来限定 `--profile`/`--set` 必须属于该应用 |
| 直接改单项 | `--set <app.Policy=value>` | 可重复；值写 `unset` 表示移除该策略值；后出现的同名 `--set` 覆盖前者 |

覆盖顺序固定为：`--profile` / `--app` 默认档 → 便捷参数 `--edge-sleep-timeout`、`--chrome-memory-saver` → `--set`。因此可以直接在预设上改单项：

```powershell
# 例：默认 Chrome 档 + 覆盖 Memory Saver 档位；--set 最后仍可再覆盖同样的策略
.\build\winperf.exe policy apply --profile chrome-low-background --chrome-memory-saver maximum --set chrome.WindowOcclusionEnabled=0
```

#### 常用修改示例

以下示例已经包含 `--apply`，确认执行会真正写入。第一次使用时，请先删除 `--apply` 运行一次，只读预览目标值；确认无误后再执行带 `--apply` 的完整命令。

```powershell
# ---------- Edge ----------
# 默认档：开启休眠标签页、空闲 15 分钟休眠、电池低电量时启用能量节省
.\build\winperf.exe policy apply --app edge --scope user --apply

# 把后台标签页休眠等待改为 5 分钟（只接受官方档位：30s/5m/15m/30m/1h/2h/3h/6h/12h 或对应秒数）
.\build\winperf.exe policy apply --profile edge-savings --edge-sleep-timeout 5m --scope user --apply
# 若不希望自动叠加默认档，仅调整超时（不会自动开启休眠开关）：
.\build\winperf.exe policy apply --edge-sleep-timeout 5m --mode recommended --apply

# ---------- Chrome ----------
# 默认档：启用 Memory Saver Balanced，关闭最后窗口后的后台模式，保留硬件加速并开启遮挡检测
.\build\winperf.exe policy apply --app chrome --scope user --apply
# 调整 Memory Saver：moderate（中度）/ balanced（平衡）/ maximum（最大）；也可 on 只启用、off 关闭并清档位、user 移除两项恢复用户控制
.\build\winperf.exe policy apply --app chrome --chrome-memory-saver maximum --scope user --apply
# 在预设上把硬件加速改为关闭（主要用于排障，可能把负载转到 CPU）
.\build\winperf.exe policy apply --profile chrome-low-background --set chrome.HardwareAccelerationModeEnabled=0 --scope user --apply

# ---------- Firefox ----------
# 默认档：减少登录自启、遥测、远程改进和 DNS 预取，保留硬件加速
.\build\winperf.exe policy apply --profile firefox-low-overhead --firefox-dir "C:\Program Files\Mozilla Firefox" --apply
# 只改一项；值写 unset 表示移除该策略值
.\build\winperf.exe policy apply --set firefox.DisableTelemetry=true --firefox-dir "C:\Program Files\Mozilla Firefox" --apply
.\build\winperf.exe policy apply --set firefox.DisableTelemetry=unset --firefox-dir "C:\Program Files\Mozilla Firefox" --apply

# ---------- VS Code ----------
.\build\winperf.exe policy apply --profile vscode-managed --set vscode.UpdateMode=start --scope user --apply

# ---------- OneDrive ----------
.\build\winperf.exe policy apply --profile onedrive-auto --apply
.\build\winperf.exe policy apply --profile onedrive-percent --set onedrive.AutomaticUploadBandwidthPercentage=40 --apply
.\build\winperf.exe policy apply --profile onedrive-fixed --set onedrive.UploadBandwidthLimit=2048 --set onedrive.DownloadBandwidthLimit=4096 --apply

# ---------- Zoom ----------
.\build\winperf.exe policy apply --profile zoom-bandwidth --set zoom.BandwidthLimitUp=2000 --set zoom.BandwidthLimitDown=2000 --apply
.\build\winperf.exe policy apply --profile zoom-qos --apply
```

Firefox 未指定 `--firefox-dir` 时会自动探测安装目录；也可用 `policy list --app firefox` 先读每个开关 true/false 的具体含义。VS Code、OneDrive、Zoom 的其它可调值同样可用 `--set` 覆盖，完整取值表在 [docs/policies.md](docs/policies.md)。

#### 写入范围、模式与备份选项

| 选项 | 默认 / 取值 | 用途与提醒 |
|---|---|---|
| `--scope user` / `--scope machine` | 默认 `user` | `user` 写 HKCU；`machine` 写 HKLM，通常需要管理员权限。OneDrive 部分策略固定位置，范围冲突会报错；Firefox 是文件策略，忽略此选项 |
| `--mode mandatory` / `--mode recommended` | 默认 `mandatory` | 强制策略或推荐策略。只有部分策略支持 `recommended`（如 Edge、Chrome 的 `BackgroundModeEnabled`、Zoom），不支持时会报错且不写入 |
| `--apply` | 默认不加 | 真正写入并逐项读回验证；写入前先创建备份，任何一步失败会尝试自动回滚 |
| `--dry-run` | 默认行为 | 显式指定只预览，与 `--apply` 互斥 |
| `--backup-dir <目录>` | 默认 `%LOCALAPPDATA%\WindowsPerfAdjuster\policy-backups\<时间戳>` | 自定义备份位置；目录必须不存在或为空，避免覆盖旧备份 |
| `--firefox-dir <目录>` | 自动探测 | Firefox 安装目录（含 `firefox.exe`），写入其下 `distribution\policies.json` |
| `--json <文件>` | 无 | 保存计划/结果 JSON，便于留档或自动化核对 |

真实写入需要 HKCU 权限、管理员权限（HKLM），或对 Firefox 安装目录的写权限。`--edge-sleep-timeout` 只用于 Edge，`--chrome-memory-saver` 只用于 Chrome；应用不匹配会报错且不会写入。

### 3.3 读回验证：确认策略已写入并被应用采用

加 `--apply` 成功后，工具会显示每项的“已应用并读回验证”以及备份位置。之后可随时用 `policy show` 查看工具读到的当前值。工具只能确认“值已按正确类型写入正确位置”，最终是否生效请在应用内确认：

| 应用 | 通常需要 | 在哪里确认 |
|---|---|---|
| Edge | 重启或等待策略刷新 | 打开 `edge://policy`，核对策略名、值和来源；推荐模式还需看用户设置是否覆盖 |
| Chrome | 必要时重启 Chrome | 打开 `chrome://policy`；在 `chrome://settings/performance` 观察 Memory Saver 状态 |
| Firefox | 重启 Firefox | 打开 `about:policies`；部分策略有最低版本要求，旧版或 ESR 可能不支持 |
| VS Code | 重启或重新加载窗口 | 命令面板运行 `Developer: Policy Diagnostics` 或查看 Window Log |
| OneDrive | 重启 `OneDrive.exe` | 在 OneDrive 设置/同步状态观察限速；登录前流量需在登录前阶段核对 |
| Zoom | 重启 Zoom 客户端 | 在 Zoom 设置或管理端核对；网页端限制可能覆盖本地限制 |

### 3.4 回退：按备份恢复修改前状态

每次 `policy apply --apply` 都会在备份目录生成 `manifest.json` 和原值副本，并在输出末尾打印类似：

```text
回滚命令: winperf policy rollback --backup "<备份目录>" --apply
```

保留该备份目录。回滚同样**默认只预览**，确认后加 `--apply`：

```powershell
# 1) 先预览将恢复哪些注册表值或 Firefox 文件，不修改系统
.\build\winperf.exe policy rollback --backup "<备份目录或 manifest.json 的路径>"

# 2) 确认后执行恢复
.\build\winperf.exe policy rollback --backup "<备份目录或 manifest.json 的路径>" --apply
```

- `--backup` 可以是 `policy apply` 输出的备份目录，也可以直接指向其中的 `manifest.json`。
- 回滚会恢复原注册表类型/原值与原 Firefox 文件内容；修改前不存在的值或文件会被删除，不触碰清单之外的内容。
- `--json <文件>` 可保存回滚结果。需要恢复到某次修改之前时，使用那次 `policy apply` 对应的备份。

### 3.5 不碰真实策略的演练方式

第一次使用建议先演练：

```powershell
# 自动在模拟注册表和临时 Firefox 目录上完成：应用默认档 → 只读查看 → 回滚
.\build\winperf.exe policy demo
.\build\winperf.exe policy demo --app chrome --workdir .\policy-demo
```

`policy demo` 不需要管理员权限，不读写真实 HKCU/HKLM 策略，也不改真实 Firefox 安装目录。`--workdir` 是演示产物根目录，默认每次在 `winperf-policy-demo` 下创建独立时间戳子目录。

手动演练 `policy apply` 时，可使用以下与真实策略隔离的后端；它们只用于测试/演示：

| 选项 | 行为 |
|---|---|
| `--simulate-registry <json文件>` | 注册表读写完全走 JSON 文件，不访问真实注册表；可模拟 HKLM 而无需管理员权限，适合演练和自动化 |
| `--sandbox-registry <子键>` | 把策略改写到 `HKCU\<子键>`，不写真实官方策略路径；子键必须以 `Software\WindowsPerfAdjuster\` 开头 |

例如：

```powershell
.\build\winperf.exe policy apply --profile edge-savings --sandbox-registry Software\WindowsPerfAdjuster\Demo
.\build\winperf.exe policy apply --profile edge-savings --sandbox-registry Software\WindowsPerfAdjuster\Demo --apply
.\build\winperf.exe policy show --app edge --sandbox-registry Software\WindowsPerfAdjuster\Demo
```

`--simulate-registry` 与 `--sandbox-registry` 互斥；不带隔离选项时操作的就是真实系统策略。

## 4. inspect / apply：查看与临时调整正在运行的进程

`inspect` 是只读快照。`apply` **立即修改**选中的现存进程，每项操作立即通过 API 读回验证；它不保存备份、不自动回滚，也不会常驻。适合短时调整，长期配置优先用上一节的官方策略。

### 4.1 inspect：查看进程当前状态

```powershell
# 单个进程：优先级、亲和性、默认 CPU Sets、内存优先级、节流、工作集、累计 CPU 时间
.\build\winperf.exe inspect --pid 1234

# 同一映像名的全部进程（不区分大小写，可省略 .exe）
.\build\winperf.exe inspect --app chrome
.\build\winperf.exe inspect --app msedge

# 包含所有后代进程（可跨不同映像名）
.\build\winperf.exe inspect --app msedge --include-descendants
.\build\winperf.exe inspect --pid 1234 --include-descendants
```

多进程 `inspect` 会逐个列出进程并打印汇总；某个进程无法读取时继续列出其余进程，但退出码非零。Windows 任务管理器或 `Get-Process` 可帮助找到主进程 PID。

### 4.2 选择目标：单个 PID、同名进程或进程树

`--pid` 与 `--app` 必须二选一：

| 写法 | 选中范围 | 适用场景 |
|---|---|---|
| `--pid <PID>` | 仅该 PID | 已知单个进程 |
| `--pid <PID> --include-descendants` | 该 PID 及其全部后代 | 只调整一个应用实例，含不同名称的助手进程 |
| `--app <映像名>` | 所有直接匹配该可执行文件名的现存进程 | Chrome 这类主/子进程都叫 `chrome.exe` 的应用 |
| `--app <映像名> --include-descendants` | 所有同名根进程及其全部后代，可跨映像名 | 同名主进程加独立命名 helper 一起调整 |

`--app` 规则：

- 按**映像文件名精确匹配**，大小写不敏感，可写 `chrome` 或 `chrome.exe`；`msedge`、`firefox`、`Code` 同理。
- 不支持路径、通配符、命令行或窗口标题；`--app chrome` 不会命中 `chrome_proxy.exe` 或 `chromedriver.exe`。
- 会覆盖调用者可见的**所有用户会话和所有实例**的同名进程。只想处理一个实例时，用该实例主进程的 `--pid <PID> --include-descendants`。
- `--include-descendants` 会把整棵后代树加入，可能包含 `conhost.exe` 或应用拉起的外部工具；建议先 `inspect` 审阅范围。

### 4.3 apply：可修改的项目

至少给出一个操作，可任意组合；所有操作同样适用于单进程和多进程。

| 参数 | 取值与说明 |
|---|---|
| `--affinity <列表>` | 硬亲和性掩码，如 `0`、`0-2`、`0,2-3`；只覆盖处理器组 0 |
| `--priority <级别>` | `idle`、`below-normal`、`normal`、`above-normal`、`high`；拒绝 `realtime` |
| `--cpu-sets <列表>` | 默认 CPU Sets（软亲和性），如 `0,1`；只覆盖处理器组 0 |
| `--cpu-sets-clear` | 清除默认 CPU Set 分配 |
| `--throttle on` / `--throttle off` | 设置执行速度节流提示（`ProcessPowerThrottling`） |
| `--memory-priority <级别>` | `very-low`、`low`、`medium`、`below-normal`、`normal`，或 `1`-`5` |
| `--trim-working-set` / `--trim` | 立即修剪工作集；只是短时手段，可能增加缺页，勿循环调用 |

`--cpu-sets` 与 `--cpu-sets-clear` 不能同时给。同时设置亲和性与 CPU Sets 时，硬亲和性优先。

### 4.4 常用示例

#### 单个进程

```powershell
# 只允许使用 CPU 0-1，并把优先级降到 Below Normal
.\build\winperf.exe apply --pid 1234 --affinity 0-1 --priority below-normal

# 设置默认 CPU Sets、开启执行速度节流、降低内存优先级
.\build\winperf.exe apply --pid 1234 --cpu-sets 0,1 --throttle on --memory-priority low

# 恢复可逆设置：清除 CPU Sets、关闭节流、恢复内存优先级/优先级/亲和性
.\build\winperf.exe apply --pid 1234 --cpu-sets-clear --throttle off --memory-priority normal --priority normal --affinity 0-5

# 短时修剪工作集（先确认确有需要）
.\build\winperf.exe apply --pid 1234 --trim-working-set
```

#### 多进程应用（例如 Chrome / Edge）

```powershell
# 先只读查看当前所有 chrome.exe
.\build\winperf.exe inspect --app chrome

# 对当前全部 chrome.exe 统一设置 CPU 0-1 和 Below Normal
.\build\winperf.exe apply --app chrome --affinity 0-1 --priority below-normal

# 连不同文件名的后代助手一起处理（先 inspect 确认范围）
.\build\winperf.exe inspect --app msedge --include-descendants
.\build\winperf.exe apply --app msedge --include-descendants --affinity 0-1 --priority below-normal

# 只处理某一个已打开 Chrome 实例：假设其浏览器主进程 PID 为 1234
.\build\winperf.exe apply --pid 1234 --include-descendants --affinity 0-1 --priority below-normal

# 统一调整其它项目
.\build\winperf.exe apply --app chrome --cpu-sets 0,1 --throttle on --memory-priority low

# 手动恢复其中可逆的项目；未给出的操作保持原值，不会自动恢复成默认值
.\build\winperf.exe apply --app chrome --cpu-sets-clear --throttle off --memory-priority normal --priority normal
```

恢复前建议先用 `inspect` 记下原来的优先级、亲和性和 CPU Sets；上例的 `0-5` 只是示例范围，应按自己机器的原值填写。`--trim-working-set` 不是释放提交内存，也不能通过恢复命令撤销，请谨慎使用。

### 4.5 批量执行结果与限制

- **一次快照、统一操作**：多进程模式先为匹配进程拍一次快照，再对每个目标执行完全相同的一组操作并逐进程读回验证。输出会列出每个 PID、修改前后值和汇总。
- **尽力而为，不是事务**：某个进程打不开或某项失败时会记录 `失败: PID ...`，继续处理其余进程，最后汇总成功/失败数。已成功的进程不会自动回滚；单进程内如果后续某项失败，此前已写入的项也可能保留。
- **退出码**：全部成功为 `0`；存在任一失败、没有匹配进程或参数/目标错误为 `1`；没有给出任何操作为 `2`（同时打印帮助）。
- **不驻留**：只处理调用时已经存在的进程，不监控新创建的渲染器/助手进程；应用重启或新开窗口后可能需要重新执行。进程或属性被应用重置时也会失效。
- **权限与保护**：需要相应的进程句柄权限。受保护进程、反作弊进程、更高完整性级别的进程可能拒绝访问；通常可尝试以管理员身份运行终端，但仍可能被系统保护阻止。
- **平台范围**：亲和性与 CPU Sets 只在处理器组 0 内设置；x86 构建的硬亲和性掩码只覆盖组 0 前 32 个逻辑 CPU。超过 64 个逻辑 CPU 或多处理器组的机器请使用 x64/ARM64，并注意当前版本的处理器组限制。
- **效果因系统与应用而异**：优先级改变竞争时的调度顺序，不是 CPU 配额；CPU Sets 是软偏好；节流是电源提示；工作集修剪可能带来更多缺页。不要把它当作对任意应用都有效的“优化”。

## 5. demo：可重复的对照演示

`demo` 只启动并调整自己的临时工作负载，用控制变量展示各种调优机制能做什么、代价是什么；不会改动你的浏览器或其他进程，适合在目标机器上快速体验。各实验的实测数值、实现机制和边界见 [docs/technical-background.md](docs/technical-background.md)。

| 演示 | 用一句话看什么 |
|---|---|
| `affinity` | 把多线程忙等进程绑定到更少逻辑 CPU，观察实际使用量降到约核数上限 |
| `cpusets` | 用默认 CPU Sets 表达软偏好，观察高负载进程被引导到指定 CPU |
| `job` | 给 Job 设置整个作业的 CPU 速率硬上限，观察实际使用贴近配额 |
| `limiter` | 按时间片动态开关额外核心，让平均 CPU 核数贴近目标百分比 |
| `priority` | 同核竞争时降低后台忙等进程优先级，观察延迟敏感探针的响应改善 |
| `memory` | 修剪工作集后立即下降，但重新访问会缺页并恢复，理解“清内存”的代价 |
| `power` | 执行速度节流 API 能读回成功，但实际 CPU 是否下降取决于电源/调度，不保证 |

```powershell
# 查看环境后，先试一个最直观的硬亲和性演示
.\build\winperf.exe info
.\build\winperf.exe demo affinity

# 运行全部 7 个演示并写出 UTF-8 JSON 报告
.\build\winperf.exe demo all --json report.json

# 示例：缩短每次采样窗口（秒，默认 2.0）后运行全部
.\build\winperf.exe demo all --seconds 1 --json report.json
```

`demo` 选项：

| 选项 | 默认 | 说明 |
|---|---:|---|
| `--seconds <秒>` | 2.0 | 每次 CPU 采样窗口（0.5-30） |
| `--threads <数量>` | 可用 CPU 数 ×2；`priority` 为 4 | 忙等线程数覆盖 |
| `--job-cap <百分比>` | 25 | Job CPU 硬上限（1-100） |
| `--limit-percent <百分比>` | 30 | CPU Limiter 目标（1-95） |
| `--memory-mb <MB>` | 256 | 内存演示触页大小（16-4096） |
| `--json <路径>` | 无 | 写出 UTF-8 JSON 报告 |

`worker` 是 `demo` 自动拉起的内部工作负载进程（`worker <cpu|memory|latency>`），一般无需手动调用。调试 `inspect`/`apply` 时可以自己启动一个临时忙等进程，再用另一个终端观察或调整：

```powershell
.\build\winperf.exe worker cpu --threads 6 --seconds 30
```

## 6. info、帮助与版本

```powershell
.\build\winperf.exe --help                 # 总命令与示例
.\build\winperf.exe policy --help          # policy 子命令总览
.\build\winperf.exe policy apply --help    # 逐项选项说明与全部参数示例
.\build\winperf.exe inspect --help
.\build\winperf.exe apply --help
.\build\winperf.exe demo --help
.\build\winperf.exe --version

# 当前系统架构、逻辑 CPU 数、处理器组、当前进程可用掩码、CPU Sets
.\build\winperf.exe info
```

任何子命令都支持 `--help`；`policy rollback --backup <路径>` 不加 `--apply` 即可预览恢复内容。

## 7. 使用边界与常见问题

**Q：为什么 `policy apply` 运行后没有写入？**
默认就是只预览（DRY-RUN）。确认输出中的目标、当前值和新值无误后，在命令末尾加 `--apply`。

**Q：为什么 `policy show` 显示写入了，但应用里没变化？**
工具只验证值与位置；应用需要重启、等待策略刷新或满足最低版本。请按 3.3 节在应用自己的策略页面确认，并检查是否被用户设置、其它策略源或网页端管理覆盖。

**Q：`policy apply --mode recommended` 报错？**
只有部分策略支持推荐模式；不支持时工具会拒绝写入。可去掉 `--mode recommended` 使用默认强制模式，或先用 `policy list --app <应用>` 查看说明。

**Q：怎样撤销 `policy apply`？**
用该次写入的备份：`policy rollback --backup "<备份目录>"` 先预览，再加 `--apply` 恢复。见 3.4 节。

**Q：怎样撤销 `apply`？**
运行时 `apply` 不创建备份。请在修改前用 `inspect` 记录原值，然后用 `apply` 显式写回优先级、亲和性、CPU Sets、内存优先级和节流；`--trim-working-set` 只是让页面离开工作集，不是可逆设置。

**Q：`apply --app chrome` 会影响我另一个窗口的 Chrome 吗？**
会。它按可执行文件名匹配调用者可见的所有实例。若只想调整一个实例，找其主进程 PID，用 `--pid <PID> --include-descendants`。`--app chrome` 只匹配 `chrome.exe`，不含 `msedge.exe` 或名称不同的程序。

**Q：`apply --app chrome` 后新开的标签页或进程也生效吗？**
不保证。工具只处理调用时存在的进程，不驻留监控；新进程是否继承属性取决于 Windows、父进程和应用行为。需要重新执行，或改用应用自己的官方策略。

**Q：运行时调整会不会长期占用资源或改写系统？**
不会驻留。`apply` 只改选中当前进程的属性，应用退出或重启即消失；不写 IFEO、注册表或应用私有配置。它也不是反作弊/受保护进程的绕过工具。

**Q：正式使用应该选哪种方式？**
长期基线用 `policy` 的官方策略；需要即时、可读回、能手动恢复的单点例外时用 `apply`。更多安全边界与设计理由见 [技术背景](docs/technical-background.md)。

## 8. 更多文档

- [docs/policies.md](docs/policies.md)：所有官方策略的详细含义、允许值、代价、完整 CLI 选项、覆盖优先级、验证方法与来源。
- [docs/technical-background.md](docs/technical-background.md)：项目背景、类别 A/B 设计、运行时实验实测结果、七个演示的机制与边界、实现说明、构建与验证、参考链接。
- 真实运行样例：[docs/sample-output.txt](docs/sample-output.txt)、[docs/sample-report.json](docs/sample-report.json)、[docs/sample-info.txt](docs/sample-info.txt)。
- [LICENSE](LICENSE)：MIT。
