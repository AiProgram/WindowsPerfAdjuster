# WindowsPerfAdjuster

一个用 **C++17 + 公开 Win32 API** 实现的 Windows 进程性能调优命令行演示。它参考《Windows 第三方应用官方性能配置管控机制研究报告》，同时覆盖报告中的两类合规路径：

- **类别 A（v1.1.0 引入，v1.2.0 扩展）**：Edge、Chrome、Firefox、VS Code、OneDrive、Zoom 自己解释执行的官方策略；由 `winperf policy` 管理。
- **类别 B（v1.3.0 增加多进程目标选择）**：外部工具通过 Windows 公开 API 调整其他进程；`apply` / `inspect` 既支持单个 PID，也能按映像名或进程树对多进程应用的一批现有进程统一操作。对照实验展示：

- CPU 亲和度如何把高负载应用的 CPU 使用量压到指定核心数；
- CPU Sets、优先级、Job Objects、动态亲和度限幅各自能做什么、边界在哪里；
- 工作集修剪为何会带来缺页代价；
- `ProcessPowerThrottling` 为什么只是提示而不是 CPU 配额。

> 这不是 Process Lasso 的复刻或替代品。类别 B 只使用公开 Win32 API，仅做短时的运行时调整；类别 A 只写入厂商官方策略位置，并且默认只做 DRY-RUN。两者都不注入、不修改目标内存、不写 IFEO 持久化规则，也不承诺对任意应用的性能收益。

## 下载预编译版本

GitHub Release：[v1.2.0](https://github.com/AiProgram/WindowsPerfAdjuster/releases/tag/v1.2.0)

| 平台 | 单文件下载 | 压缩包（含 README、LICENSE、docs 文档） |
|---|---|---|
| Windows x64 | [winperf-v1.2.0-windows-x64.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x64.exe) | [winperf-v1.2.0-windows-x64.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x64.zip) |
| Windows x86 | [winperf-v1.2.0-windows-x86.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x86.exe) | [winperf-v1.2.0-windows-x86.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-x86.zip) |
| Windows ARM64 | [winperf-v1.2.0-windows-arm64.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-arm64.exe) | [winperf-v1.2.0-windows-arm64.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.2.0/winperf-v1.2.0-windows-arm64.zip) |

发布文件为 Release 构建，静态链接 C 运行时（`/MT`），三个架构的 PE 依赖只有 Windows 系统库 `KERNEL32.dll` 与 `ADVAPI32.dll`，无需安装 Visual C++ Redistributable。下载后请核对 Release 附带的 `SHA256SUMS.txt`。

> 上表是当前已发布的 **v1.2.0**，不含下面新增的 `--app` / `--include-descendants` 多进程功能。该功能属于 **v1.3.0 源码**，请按“构建”一节自行编译；对应的 v1.3.0 发布包不在本 README 的下载表中。

## 类别 A：官方厂商策略（v1.1.0 引入，v1.2.0 扩展）

报告认为，企业长期基线应优先使用应用自己的策略：策略由应用解释，升级和兼容性由厂商维护。`winperf policy` 实现了研究报告中确认有官方文档支撑的以下策略：

| 应用 | 机制 | 支持的策略 | 预设配置档 |
|---|---|---|---|
| Microsoft Edge | 注册表策略（GPO/ADMX） | `SleepingTabsEnabled`、`SleepingTabsTimeout`、`BatterySaverModeAvailability` | `edge-savings` |
| Google Chrome | 注册表策略（GPO/ADMX） | `BackgroundModeEnabled`、`HardwareAccelerationModeEnabled`、`WindowOcclusionEnabled`、`HighEfficiencyModeEnabled`、`MemorySaverModeSavings` | `chrome-low-background` |
| Mozilla Firefox | `<firefox目录>\distribution\policies.json` | `HardwareAcceleration`、`DisableLaunchOnLogin`、`DisableTelemetry`、`DisableRemoteImprovements`、`NetworkPrediction` | `firefox-low-overhead` |
| Visual Studio Code | 注册表策略（ADMX） | `UpdateMode`、`TelemetryLevel` | `vscode-managed` |
| Microsoft OneDrive | 注册表策略（OneDrive.admx） | `EnableAutomaticUploadBandwidthManagement`、`AutomaticUploadBandwidthPercentage`、`UploadBandwidthLimit`、`DownloadBandwidthLimit`、`PreventNetworkTrafficPreUserSignIn` | `onedrive-auto`、`onedrive-percent`、`onedrive-fixed` |
| Zoom Workplace | 注册表策略（Zoom ADMX） | `BandwidthLimitUp`、`BandwidthLimitDown`、`IgnoreBandwidthLimits`、`EnableIndependentDataPort` | `zoom-bandwidth`、`zoom-qos` |

要点与边界：

- **Edge**：`SleepingTabsEnabled=1` 开启休眠标签页；新增 `SleepingTabsTimeout` 设置后台标签页持续空闲多少秒后才自动休眠，只接受官方 9 档（30 秒、5/15/30 分钟、1/2/3/6/12 小时，REG_DWORD 秒数）。默认配置 `edge-savings` 固定为官方默认 15 分钟（900），可用 `--edge-sleep-timeout 5m` 或 `--set edge.SleepingTabsTimeout=1800` 调整；`BatterySaverModeAvailability=1` 在带电池且未接电源时启用能量节省，旧的 `EfficiencyMode` 已弃用，不再写入。
- **Chrome**：Memory Saver 由两个官方策略控制：`HighEfficiencyModeEnabled`（0/1，沿用旧策略名）是开关，`MemorySaverModeSavings`（REG_DWORD）是回收强度：`0=Moderate（中度）`、`1=Balanced（平衡）`、`2=Maximum（最大）`。档位只在 Memory Saver 启用时生效；档位越高越积极丢弃不活跃后台标签页以省内存，但重载与网络流量更多，不是固定分钟数或硬上限。默认配置 `chrome-low-background` 启用 Balanced，可用 `--chrome-memory-saver moderate|balanced|maximum|on|off|user` 或 `--set chrome.MemorySaverModeSavings=maximum` 调整。这两项只支持强制模式。`BackgroundModeEnabled=0` 关闭最后窗口后的后台模式；`WindowOcclusionEnabled=1` 在窗口被遮挡时暂停绘制；关闭硬件加速可能把负载转移到 CPU，仅作为排障/兼容性选项。Chrome 只有 `BackgroundModeEnabled` 支持 Recommended 模式。
- **Firefox**：五个 JSON boolean 是独立开关，不是性能档位：`HardwareAcceleration`（true=保持启用、等同未配置；false=禁用 GPU 加速并锁定，可能增加 CPU 软件渲染负担）；`DisableLaunchOnLogin`（true=移除 Windows 登录自启动并禁止重开，需 Firefox 155+、ESR 暂不支持；false=不干预）；`DisableTelemetry`（true=停止 Firefox 自身遥测收集/本地归档/上传并屏蔽 `about:telemetry`，不影响正常联网；false=保持开启）；`DisableRemoteImprovements`（true=不在版本更新间隔期应用远程配置的性能/稳定性/功能变更，不是关闭浏览器更新；false=允许）；`NetworkPrediction`（false=停止并锁定 HTTP/HTTPS 的 DNS 预取，true=允许；它是域名预解析，不是预加载页面，也不是主要省 CPU 手段）。默认配置保留硬件加速，减少登录自启、遥测、远程变更与推测解析。写入官方 `policies.json` 时合并保留未知键；修改后重启，在 `about:policies` 验证。
- **VS Code**：`UpdateMode=manual/start/none` 控制更新检查节奏；`TelemetryLevel=off` 等限制产品遥测。TelemetryLevel 不控制扩展自行发送的遥测，也不是 CPU/内存上限。
- **OneDrive**：官方推荐自动上传带宽管理（HKLM）；固定上下行限制位于 HKCU；自动管理与百分比/固定上传限制冲突，工具会检测已有与新增值并拒绝产生冲突配置。修改后需重启 `OneDrive.exe`。
- **Zoom**：`BandwidthLimitUp/Down` 是 Kbps 字符串（低于 800 按 800 处理）；网页端带宽限制会覆盖本地限制，除非 `IgnoreBandwidthLimits=1`。限速影响的是网络/画质，不是 CPU。
- **不纳入**：Slack、Adobe、Teams、Office、Steam/游戏客户端等报告中未确认稳定官方 Windows 性能策略的应用；不使用 Chrome flags、隐藏开关或私有配置。完整清单与理由见 [docs/policies.md](docs/policies.md)。

```powershell
# 安全演示：模拟注册表 + 临时 Firefox 目录，依次应用全部默认配置档、读回、回滚；不触碰真实系统策略
.\build\winperf.exe policy demo
.\build\winperf.exe policy demo --app edge --workdir .\policy-demo

# 查看策略目录与当前真实策略状态（只读）
.\build\winperf.exe policy list --app edge
.\build\winperf.exe policy list --app chrome
.\build\winperf.exe policy list --app firefox
.\build\winperf.exe policy show --app edge
.\build\winperf.exe policy profiles

# 默认只打印计划（DRY-RUN），不写入；确认后加 --apply
.\build\winperf.exe policy apply --app edge --mode recommended
.\build\winperf.exe policy apply --profile edge-savings --scope user --mode recommended --apply
.\build\winperf.exe policy apply --app edge --edge-sleep-timeout 5m --scope user --mode recommended --apply
.\build\winperf.exe policy apply --app chrome --chrome-memory-saver maximum --scope user --apply
.\build\winperf.exe policy apply --profile chrome-low-background --chrome-memory-saver moderate --scope user --apply
.\build\winperf.exe policy apply --profile chrome-low-background --set chrome.HardwareAccelerationModeEnabled=0 --scope user --apply
.\build\winperf.exe policy apply --profile firefox-low-overhead --firefox-dir "C:\Program Files\Mozilla Firefox" --apply
.\build\winperf.exe policy apply --profile vscode-managed --set vscode.UpdateMode=start --scope user --apply
.\build\winperf.exe policy apply --profile zoom-bandwidth --set zoom.BandwidthLimitUp=2000 --set zoom.BandwidthLimitDown=2000 --apply

# 回滚（默认预览；--apply 执行）
.\build\winperf.exe policy rollback --backup <备份目录> --apply
```

`policy apply` 的默认模式是 **DRY-RUN**；只有显式 `--apply` 才会写入注册表/`policies.json`。写入前会创建备份目录与 `manifest.json`，写入后逐项读回验证，失败时自动尝试回滚；`policy rollback` 可从清单精确恢复（Firefox 文件按字节恢复）。`--backup-dir` 可指定空目录作为备份位置。

安全演练与自动化可直接使用内置模拟/沙箱模式，不会改写真实应用策略：

- `--simulate-registry <json文件>`：注册表完全走 JSON 模拟存储，可模拟 HKLM 而无需管理员权限；`policy demo` 和 `scripts/verify-policies.ps1` 使用它。
- `--sandbox-registry <子键>`：在真实 HKCU 下写入 `Software\WindowsPerfAdjuster\<子键>`，不碰真实策略路径；需要该子键以 `Software\WindowsPerfAdjuster\` 开头。
- `--scope user|machine`（默认 `user`/HKCU）与 `--mode mandatory|recommended`（默认 mandatory）可按需调整；OneDrive 固定限速只写 HKCU，自动管理/登录前流量只写 HKLM；Firefox 文件策略忽略 scope/mode。

完整策略表、全部 CLI 选项、每个参数对应的功能与取值代价、覆盖优先级和生效验证方法见 **[docs/policies.md](docs/policies.md)**。`winperf policy list --app <应用>` 也会直接打印功能详解、每个取值的含义、生效边界和官方链接；`--json` 报告提供结构化的 `behavior`、`caveats`、`valueDetails`。真实写入需要对应的 HKCU/HKLM 或 Firefox 安装目录权限；修改后请在 `edge://policy`、`chrome://policy`、`about:policies` 或应用设置中确认最终生效值。

## 类别 B 运行时实验：实测结果

以下数据来自 `docs/sample-report.json`，在 6 个逻辑 CPU 的单处理器组 ARM64 虚拟机上用 v1.2.0 默认参数采集（v1.3.0 只新增多进程目标选择，未改动实验）；**CPU 百分比是目标进程占整机总 CPU 的比例**，核数由目标进程 CPU 时间 / 墙钟时间计算；其他机器上绝对值会变化，但对照关系可复现。

| 演示 | Win32 机制 | 基线 | 调整后 | 实测变化或观察 |
|---|---|---:|---:|---|
| `affinity` | `SetProcessAffinityMask` 硬亲和性 | 96.9% 总 CPU / 5.81 核 | 16.5% / 0.99 核 | **-83.0%**；绑定到 1 个逻辑 CPU 后，12 个忙等线程也只能用到约 1 核 |
| `cpusets` | `SetProcessDefaultCpuSets` 软亲和性 | 97.7% / 5.86 核 | 16.6% / 1.00 核 | -83.0%；API 读回默认 CPU Set 为 `{256}`（CPU 0） |
| `job` | Job Object CPU 速率硬上限 25% | 95.8% / 5.75 核 | 25.1% / 1.51 核 | 配额 1.50 核，本次实测约 1.51 核、贴近配额；短采样窗口和调度间隔会带入少量偏差 |
| `limiter` | 动态切换亲和性掩码（教学式 CPU Limiter） | 98.0% / 5.88 核 | 30.0% / 1.80 核 | 目标 30%（1.80 核），实际 1.80 核 |
| `priority` | `SetPriorityClass`：后台工作负载 Normal → Idle | 平均批延迟 32.92 ms，p95 136.33 ms，20 批 | 7.09 ms，p95 7.28 ms，124 批 | **-78.5%**；优先级改变竞争时的调度顺序，不提供 CPU 配额 |
| `memory` | `SetProcessWorkingSetSize(handle, -1, -1)` | 工作集 262 MB | 工作集 0 B | 私有提交仍是 257 MB；重新触页新增 **65,694** 次缺页，工作集回到 256.6 MB，耗时约 83 ms |
| `power` | `SetProcessInformation(ProcessPowerThrottling)` 执行速度节流 | 96.7% / 5.80 核 | 98.5% / 5.91 核 | API 成功读回 `execution-speed=on`，但 CPU 使用基本不变（+1.9% 为噪声）；它是电源/调度提示而非硬配额 |

完整控制台输出见 `docs/sample-output.txt`，机器可读结果见 `docs/sample-report.json`，环境信息见 `docs/sample-info.txt`。

测试环境：Windows 11 build 26300、ARM64、6 个逻辑 CPU、1 个处理器组、10 GB 内存的 StratoVirt 虚拟机。示例中“总 CPU”的基线略低于 100%，来自虚拟机调度抖动，不代表目标进程未饱和。

## 构建

### 要求

- Windows 10 1709 及以上（CPU Sets 需要 Windows 10；Job CPU 速率控制需要 Windows 8+）；
- Visual Studio 2022/2026 Build Tools，安装“使用 C++ 的桌面开发”工作负载（MSVC、Windows SDK），并包含目标架构工具链；
- PowerShell 7 或 Windows PowerShell 5.1。

### 方式一：`build.ps1`（本仓库实际验证的方式）

```powershell
pwsh -File .\build.ps1
# 可选：显式指定目标架构
pwsh -File .\build.ps1 -Architecture x64
pwsh -File .\build.ps1 -Architecture ARM64
```

输出位于 `build\winperf.exe`。脚本通过 `vswhere.exe` 找到 Visual Studio/Build Tools，再调用 `vcvarsall.bat` 和 `cl.exe`；目标架构默认跟随当前主机架构。

`build.ps1` 使用 Release 优化（`/O2`）和静态 C 运行时（`/MT`），可通过 `-OutputDirectory` 指定独立输出目录：

```powershell
pwsh -File .\build.ps1 -Architecture x64 -OutputDirectory .\artifacts\build\x64
```

### 方式二：CMake

```powershell
cmake -S . -B build-cmake -A x64
cmake --build build-cmake --config Release
```

CMake 生成器与架构参数按本机 Visual Studio 版本调整；可执行文件默认输出到 `build-cmake\Release\winperf.exe`。

### 打包三架构发布产物

```powershell
pwsh -File .\scripts\package-release.ps1 -Version 1.3.0
```

脚本会依次编译 x64、x86、ARM64 的 Release 版本，在 `artifacts\release` 生成每个架构的单文件 exe、zip（含 `README.md` 和 `LICENSE`）以及 `SHA256SUMS.txt`。在 ARM64 主机上交叉编译 x64/x86 需要安装对应的 MSVC 工具链；在 x64 主机上交叉编译 ARM64 同理。

## 快速开始

```powershell
# 1) 查看当前环境：CPU 数量、当前可用掩码、CPU Sets
.\build\winperf.exe info

# 2) 核心演示：高负载进程从全核被限制到 1 个逻辑 CPU
.\build\winperf.exe demo affinity

# 3) 运行全部 7 个演示并生成 JSON 报告
.\build\winperf.exe demo all --json report.json

# 4) 类别 A 安全演示：模拟应用六类官方策略、读回并回滚，不触碰真实策略
.\build\winperf.exe policy demo

# 5) 自动化回归：构建、运行全部类别 B 演示、校验阈值，再运行类别 A 策略测试和多进程测试
pwsh -File .\scripts\verify.ps1
```

`verify.ps1` 默认会让全部类别 B 演示运行一遍（约 35 秒），断言结果写入 `build\verify-report.json`，然后调用 `scripts/verify-policies.ps1` 用模拟注册表和临时 Firefox 目录验证类别 A 的 82 项策略断言，最后调用 `scripts/verify-process-groups.ps1` 用临时工作进程验证多进程目标的 42 项断言；可加 `-SkipPolicies` 或 `-SkipProcessGroups` 跳过对应部分。类别 A 断言覆盖 Edge 休眠超时的格式归一化与拒绝规则、Chrome Memory Saver 三档及 on/off/user、详细解释字段、推荐模式限制、OneDrive 冲突和 Firefox 合并/字节级回滚等。多进程断言覆盖参数互斥/非法映像名、大小写与 `.exe` 归一化、精确匹配且不误伤相似名称、批量设置与恢复的逐进程读回、未指定操作保持不变，以及 `--include-descendants` 跨不同映像名的父子进程。类别 B 检查确定性行为（API 读回、硬限制后的核数、Job 容差、动态限幅跟踪、内存修剪后的重新缺页）以及优先级实验的方向性改善；在负载很重的机器上，计时类阈值可能需要更大容差。

## 类别 B 运行时演示说明

### 1. `affinity`：CPU 亲和度硬限制（重点）

- 机制：父进程启动一个忙等工作负载，然后对其进程句柄调用 `SetProcessAffinityMask`。
- 对照：全核（6 核）→ 3 核 → 1 核，每个阶段用 `GetProcessTimes` 采样进程 CPU 时间，除以墙钟时间和整机逻辑 CPU 数。
- 结果：即使工作负载有 12 个忙等线程，限制到 1 个逻辑 CPU 后也只能消耗约 1 核。这是硬亲和性：排除了 CPU 集合之外的逻辑处理器，线程再多也无法扩大 CPU 总量。
- 边界：会降低应用可用的并行吞吐；应用可能自己修改亲和性；跨 64 个以上逻辑处理器的系统涉及处理器组，不能简单用一个 64 位掩码表达。

### 2. `cpusets`：CPU Sets 软亲和性

- 机制：用 `GetSystemCpuSetInformation` 枚举 CPU Set，用 `SetProcessDefaultCpuSets` 设置进程默认 CPU Set。
- 结果：把默认 CPU Set 限定到一个后，高负载进程从约 5.87 核降到约 0.98 核。
- 边界：CPU Sets 是**软**亲和性（调度偏好），系统在核心保留、电源管理或争用时可能不完全遵守；同时，硬亲和性掩码优先于冲突的 CPU Sets。需要确定性的强限制时，应使用 `SetProcessAffinityMask` 或 Job CPU 配额。

### 3. `job`：Job Objects CPU 速率硬上限

- 机制：`CreateJobObjectW` + `SetInformationJobObject(JobObjectCpuRateControlInformation)`，`ControlFlags = ENABLE | HARD_CAP`，`CpuRate = percent * 100`。
- 流程：在工作负载开始反压之前先把进程加入带 `KILL_ON_JOB_CLOSE` 的 Job，再在运行中设置 25% 的硬上限，最后查询读回确认。
- 结果：配额为系统 CPU 的 25%（6 核系统约 1.50 核）。示例运行实测约 1.51 核，其他运行时会在 1.5 核附近波动；短采样窗口和调度间隔会造成少量偏差，因此不要把它当作精确的硬实时计量。
- 边界：CPU 速率控制约束整个 Job（包括子进程）；如果目标已在别的 Job 中，会受嵌套 Job、breakaway 标志和父 Job 配额影响；已运行进程不一定能被重新包裹；对浏览器/Office 这类多进程应用只限制一个进程会漏掉子进程。

### 4. `limiter`：动态亲和度占空比（Process Lasso CPU Limiter 思路）

- 报告指出 Process Lasso 的 CPU Limiter 通过动态改变亲和性并恢复来实现限制，而不是依赖应用官方配额。
- 本演示复现这个思路：目标为 30% 系统 CPU（6 核系统即 1.80 核）时，基底掩码为 1 核，并按累计 CPU 时间预算在“1 核”和“额外开放 1 核”之间以 20 ms 时间片切换，让平均核数贴近目标。
- 结果：目标 1.80 核，实测 1.80 核。
- 边界：这是教学式实现，不是 Process Lasso 的代码或精确算法；频繁切换会有迁移和调度开销。若需要稳定的强约束，优先使用 Job CPU 速率硬上限。

### 5. `priority`：优先级类与竞争响应性

- 场景：后台忙等进程（4 个 Normal 线程）与延迟敏感探针都绑定到同一个 CPU 0，人为制造竞争。
- 对照：后台为 Normal 时，探针平均批处理约 32.9 ms、p95 约 136.3 ms、完成 20 批；把后台降到 Idle 后，平均约 7.1 ms、p95 约 7.3 ms、完成 124 批。
- 说明：优先级类改变的是竞争时的调度先后，不是 CPU 配额。被降到 Idle 的进程在 CPU 空闲时仍可运行；高/实时优先级可能饿死其他任务，所以本工具拒绝设置 `Realtime`。

### 6. `memory`：工作集修剪的收益与代价

- 机制：内存工作负载先分配并触页 256 MB，父进程调用 `SetProcessWorkingSetSize(handle, -1, -1)` 修剪其工作集。
- 结果：工作集立即从约 262 MB 降到 0 B，但私有提交仍约 257 MB；重新触页 256 MB 时发生 65,694 次缺页，工作集回到约 257 MB，耗时约 83 ms。
- 结论：修剪只是让页面离开工作集，不等于释放提交内存；反复“清内存”可能增加缺页、延迟和耗电。报告不推荐把它当成通用优化；本 demo 只用它展示代价。

### 7. `power`：执行速度节流是提示，不是配额

- 机制：`SetProcessInformation(ProcessPowerThrottling)`，只使用公开的 `Version`、`ControlMask`、`StateMask` 和 `PROCESS_POWER_THROTTLING_EXECUTION_SPEED`（结构最低要求 Windows 10 1709）。
- 结果：API 成功读回 `execution-speed=on`，但在接入电源的虚拟机上，忙等进程的 CPU 使用基本不变。
- 结论：它依赖电源模式、电池/散热和系统调度策略，效果不保证。不能用它冒充 CPU 限幅器，也不应使用未公开的 EcoQoS 字段。

## 多进程应用统一设置（v1.3.0）

Chrome、Edge 等浏览器会拆出浏览器主进程、GPU、网络、实用工具和多个渲染/扩展进程；每个进程都有自己的优先级、亲和性、CPU Sets、内存优先级与节流状态。只改其中一个 PID，其他进程仍按原状态运行。v1.3.0 给 `apply` 和 `inspect` 增加了两种目标选择方式，对同一批进程应用完全相同的操作：

| 目标选择 | 选中的进程 | 适合场景 |
|---|---|---|
| `--pid <PID>`（默认单进程） | 只选该 PID；不加下面的开关时行为与旧版完全一致 | 已知单个 PID |
| `--app <映像名>` | 按**可执行文件名精确匹配**当前所有可见进程，选中全部同名根进程 | Chrome 这类主进程和子进程都运行同名 `chrome.exe` 的应用 |
| `--pid <PID> --include-descendants` | 该 PID 及其全部后代，即使后代是可执行文件名不同的助手进程 | 只调整某一个应用实例（推荐先找到主进程 PID） |
| `--app <映像名> --include-descendants` | 所有同名根进程及其全部后代，可跨不同映像名 | 同名主进程加上独立命名的 helper 一起设置 |

`--pid` 与 `--app` 二选一，不能同时给出。`--app` 规则：

- 只接受可执行文件名，不区分大小写，可省略 `.exe`：`chrome`、`chrome.exe`、`CHROME.EXE` 等价；`msedge`、`Code`、`firefox` 同理。
- 是**精确等于**，不是子串或通配符：`--app chrome` 不会命中 `chrome_proxy.exe`，也不会命中 `chromedriver.exe`。路径、`*`、`?` 等一律报错。
- 匹配的是映像名，不看命令行、窗口标题、安装目录或用户配置。`--app chrome` 会覆盖调用者能看到的**所有用户会话和所有实例**的同名 `chrome.exe`；只想处理一个实例时，找它的浏览器主进程用 `--pid <PID> --include-descendants`。
- 不带 `--include-descendants` 时只处理直接匹配项；带上后才沿父子关系把整个后代树加入同一批目标。后代可能有 `conhost.exe`、外部工具等非应用核心进程，范围更广，建议先用 `inspect` 查看。

### Chrome 示例

```powershell
# 1) 只读盘点：当前所有 Chrome 进程及其现有优先级、亲和性、CPU Sets、节流与内存状态
.\build\winperf.exe inspect --app chrome

# 2) 统一设置所有当前 chrome.exe 为 CPU 0-1、Below Normal（任一操作可省略或组合）
.\build\winperf.exe apply --app chrome --affinity 0-1 --priority below-normal

# 3) 若 Chrome 还启动了不同文件名的 helper，用后代扩展一起设置；先 inspect 审阅范围
.\build\winperf.exe inspect --app chrome --include-descendants
.\build\winperf.exe apply --app chrome --include-descendants --affinity 0-1 --priority below-normal

# 4) 只针对一个已打开的实例：假设其浏览器主进程 PID 为 1234
.\build\winperf.exe apply --pid 1234 --include-descendants --affinity 0-1 --priority below-normal

# 5) 同一批操作也支持 CPU Sets、节流、内存优先级与工作集修剪
.\build\winperf.exe apply --app chrome --cpu-sets 0,1 --throttle on --memory-priority low

# 6) 批量恢复其中可逆的设置（未给出的操作保持原值，不会自动恢复成某个默认值）
.\build\winperf.exe apply --app chrome --cpu-sets-clear --throttle off --memory-priority normal --priority normal
```

### 执行语义、输出与退出码

1. **一次快照**：先调用 `CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS)` 获取进程快照，按映像名或父 PID 选出目标并去重，再逐进程处理。`inspect` 是只读的，同样可列出一批目标。
2. **统一操作**：多进程 `apply` 对所有目标执行同一组参数，不把参数拆分给不同进程。每个进程仍分别用 API 读取、修改、读回验证，输出保留每个进程的目标路径、PID、修改前后值与“读回确认”。
3. **尽力而为而非事务**：某个进程打不开（例如受保护、更高完整性、已退出）或某项操作失败时，记录 `失败: PID ...`，**继续处理其余进程**，最后打印 `汇总: 共 N 个进程，成功 S 个，失败 F 个。`。它不是跨进程原子操作，也不会回滚已成功的进程；单进程中若前几项已写入、后续一项失败，前几项也可能保留。
4. **退出码**：全部目标成功为 `0`；存在任一失败、没有匹配进程或参数/目标错误为非零（`1`）；没有给出任何操作为 `2`（同时打印帮助）。脚本可依赖退出码判断是否需要重试或人工检查。
5. **PID 复用防护**：批量目标在快照时尽量记录进程创建时间；真正修改前重新打开并核对创建时间与映像名，若 PID 已退出或已被复用则跳过该目标并记为失败，不会误改新进程。
6. **只在处理器组 0**：所有原有 `apply` 边界不变：亲和性/CPU Sets 只覆盖处理器组 0；x86 构建的硬亲和性掩码只能覆盖组 0 前 32 个逻辑 CPU；拒绝 Realtime；权限不足时对应进程失败。

### 为什么不是“永久规则”

这是类别 B 的外部运行时调度操作，不是应用自己的持久配置。一次调用只覆盖**快照时已经存在**的进程：

- 不驻留、不监控、不自动追赶操作期间或之后新创建的渲染器/助手进程；应用重启、窗口重开或新标签页产生的新进程可能回到默认状态，需要重新执行。
- 新的 Windows 进程可能继承部分调度属性，但继承规则依属性、父进程和启动方式而异，浏览器也可能主动重置；本工具不承诺新进程自动保持相同设置。
- 优先级、亲和性等是应用外部强制施加的约束，可能影响性能、兼容性、耗电或安全性，也可能被应用重新设置。只在有明确目标时使用，并逐进程核对结果。
- 若目标是让 Chrome/Edge 长期少占后台资源，应优先使用应用官方策略（类别 A）：`winperf policy apply --app chrome --chrome-memory-saver maximum`、`--app edge --edge-sleep-timeout 5m` 等；这些由应用自己解释并在重启后仍生效。类别 B 的多进程批量设置更适合短时、可回读、可恢复的例外，例如把某个浏览器的全部当前进程临时压到指定核心/较低优先级。

自动化验证使用三个同名临时工作进程和一个相似名称诱饵验证精确匹配、五项操作全部读回、诱饵未变、批量恢复；再以临时宿主加两个不同文件名的子工作进程验证 `--pid --include-descendants` 跨映像名生效且未加开关时只改根进程。脚本自身不写入任何真实应用策略。

## 手动查看与调整进程

`apply` 和 `inspect` 用于对已有进程操作，每项修改都用 API 读回验证。下面的单 PID 用法保持原样；批量目标见上一节。

```powershell
# 查看某个进程的优先级、亲和性、默认 CPU Sets、内存优先级、节流状态、工作集和 CPU 时间
.\build\winperf.exe inspect --pid 1234

# 只允许使用 CPU 0-1，并把优先级降到 Below Normal
.\build\winperf.exe apply --pid 1234 --affinity 0-1 --priority below-normal

# 设置默认 CPU Sets、执行速度节流和内存优先级
.\build\winperf.exe apply --pid 1234 --cpu-sets 0,1 --throttle on --memory-priority below-normal

# 清除默认 CPU Sets、关闭节流、恢复优先级和亲和性
.\build\winperf.exe apply --pid 1234 --cpu-sets-clear --throttle off --memory-priority normal --affinity 0-5 --priority normal

# 短时修剪工作集（请只在确有需要时手动使用，不要循环调用）
.\build\winperf.exe apply --pid 1234 --trim-working-set
```

支持的 `apply` 操作：

| 参数 | 说明 |
|---|---|
| `--affinity <列表>` | 硬亲和性掩码，例如 `0`、`0-2`、`0,2-3`；在处理器组 0 内 |
| `--priority <级别>` | `idle`、`below-normal`、`normal`、`above-normal`、`high`（拒绝 `realtime`） |
| `--cpu-sets <列表>` / `--cpu-sets-clear` | 设置/清除默认 CPU Sets（软亲和性） |
| `--throttle <on|off>` | 设置 `ProcessPowerThrottling` 执行速度节流位 |
| `--memory-priority <级别>` | `very-low`、`low`、`medium`、`below-normal`、`normal`，或 1-5 |
| `--trim-working-set` | 立即修剪工作集（`SetProcessWorkingSetSize(-1, -1)`） |

注意：

- 需要对应进程句柄权限（`PROCESS_SET_INFORMATION`、`PROCESS_SET_QUOTA` 等）；受保护进程、反作弊保护进程或更高完整性级别进程可能拒绝修改。
- 同时设置 `--affinity` 与 `--cpu-sets` 时，硬亲和性优先；二者冲突时 CPU Sets 不会越过亲和性掩码。
- 本工具只在**处理器组 0**内设置亲和性和 CPU Sets；超过 64 个逻辑处理器的系统需要 CPU Set Masks 等扩展。
- x86（32 位）构建的亲和性掩码只能覆盖处理器组 0 的前 32 个逻辑 CPU；逻辑 CPU 更多的机器请使用 x64/ARM64 构建。
- 多进程 `apply` 是一次快照上的尽力批量操作，不是事务、不驻留、不会自动回滚已成功项；完整语义见“多进程应用统一设置（v1.3.0）”。

## 范围与安全边界

本工具的原则是研究报告的结论：**策略归应用，调度归系统，注入一律排除**。因此：

- 类别 B 的 `demo` / `apply` / `inspect` 只做短时的运行时调整，不写 IFEO 或其他持久化规则；
- 类别 A 的 `policy apply` 只在显式 `--apply` 时写入厂商官方规定的策略位置，默认 DRY-RUN；写入前创建备份清单，支持自动回滚和 `policy rollback`，可用 `--simulate-registry` / `--sandbox-registry` 在无风险环境演练；
- 不注入 DLL、不创建远程线程、不修改目标进程内存或指令；
- 不使用未公开的 `Nt*`/`Zw*`、未公开 `ProcessInformationClass` 或未公开 EcoQoS 位；
- 不设置 `Realtime` 优先级；
- 不循环修剪工作集，不常驻运行，不写 Chrome flags、私有 JSON 或 `app.asar`，不关闭 OneDrive/Zoom 后台服务；
- 不声称“优化后一定更快”。

类别 A 的策略由应用自己解释，适合长期基线；类别 B 的公开 Win32 API 调用适合单点、短时、有指标、可回滚的例外。类别 B 不是目标应用厂商的兼容性承诺，也不懂应用语义。对浏览器、通信、安全软件、游戏反作弊或关键后台服务，应优先使用应用自己的策略（类别 A），或把 B 类操作限制在有工单、有指标、可回滚的例外中。

与 Process Lasso 的关系：报告指出 Process Lasso 的优先级、I/O 优先级、内存优先级、亲和性、CPU Sets 和规则持久化都对应 Windows 原生概念与公开 API；其 I/O 优先级只是提示，不保证 QoS，规则持久化可用 IFEO 但目标应用厂商并未因此承诺兼容。本 demo 演示了其中**进程优先级、亲和性、CPU Sets、CPU 配额思路和工作集修剪**；未实现 I/O 优先级和基于 IFEO 的持久化规则。

## CLI 参考

```text
winperf info
winperf inspect (--pid <PID> | --app <映像名>) [--include-descendants]
winperf apply (--pid <PID> | --app <映像名>) [--include-descendants]
               [--affinity ...] [--priority ...] [--cpu-sets ... | --cpu-sets-clear]
               [--throttle on|off] [--memory-priority ...] [--trim-working-set]
winperf demo <affinity|cpusets|job|limiter|priority|memory|power|all> [选项]
winperf policy <list|profiles|show|apply|rollback|demo> [选项]
winperf worker <cpu|memory|latency> [内部工作负载选项]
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

`policy` 的全部选项（`--profile`、`--set app.Policy=value`、`--edge-sleep-timeout`、`--chrome-memory-saver`、`--scope user|machine`、`--mode mandatory|recommended`、`--apply`、`--dry-run`、`--backup-dir`、`--firefox-dir`、`--simulate-registry`、`--sandbox-registry`、`--json`）的逐项说明及每个应用的示例见 [docs/policies.md](docs/policies.md)。

`worker` 是 `demo` 自动拉起的内部工作负载进程，通过 stdin/stdout 的简单行协议与父进程握手（`INIT`/`GO`/`READY`/`RESULT`）。手动调试时也可以这样启动一个非门控 CPU 工作负载，然后用另一个终端 `inspect`/`apply`：

```powershell
.\build\winperf.exe worker cpu --threads 6 --seconds 30
```

## 项目结构

```text
.
├── build.ps1                 # MSVC 构建脚本（vswhere + vcvarsall + cl）
├── CMakeLists.txt            # CMake 构建定义
├── src/
│   ├── winapi.*              # 公开 Win32 API 封装与读回
│   ├── child_process.*       # 工作进程与管道协议
│   ├── worker.*              # CPU / 内存 / 延迟工作负载
│   ├── demos.*               # 7 个对照实验与 JSON 报告
│   ├── manage.*              # apply / inspect / info、批量逐进程应用与汇总
│   ├── process_group.*       # 进程快照、--app 精确匹配、后代树展开与 PID 复用校验
│   ├── policy_catalog.*      # 类别 A 策略目录、值校验、应用探测
│   ├── policy.*              # policy list/profiles/show/apply/rollback/demo
│   ├── registry.*            # 注册表读写、备份、模拟注册表后端
│   ├── json.*                # 小型 JSON 解析/序列化（policies.json、manifest）
│   ├── common.*              # 控制台、字符串、文件、Base64 辅助
│   └── main.cpp              # CLI 入口
├── scripts/verify.ps1        # 自动验证脚本
├── scripts/verify-policies.ps1 # 类别 A 策略自动验证（模拟注册表 + 临时文件）
├── scripts/verify-process-groups.ps1 # 多进程目标、批量读回与进程树自动验证（临时工作进程）
├── scripts/package-release.ps1 # 三架构 Release 打包脚本
├── docs/policies.md          # 类别 A 策略、CLI 选项与边界详解
├── docs/                     # 真实运行样例
└── README.md
```

## 参考

- 研究报告：《Windows 第三方应用官方性能配置管控机制研究报告》（用户提供，2026-12-22），重点参考“类别 B”与 Process Lasso 相关章节。
- 类别 A 的策略来源、版本与核验方法：[docs/policies.md](docs/policies.md)（Edge、Chrome、Firefox、VS Code、OneDrive、Zoom 官方文档与 ADMX/策略模板）。
- Process Lasso 优先级/规则文档：<https://bitsum.com/apps/process-lasso/docs/rules/priorities/>
- `SetPriorityClass`：<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setpriorityclass>
- `SetProcessAffinityMask`：<https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setprocessaffinitymask>
- CPU Sets 概述：<https://learn.microsoft.com/en-us/windows/win32/procthread/cpu-sets>
- `SetProcessDefaultCpuSets`：<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setprocessdefaultcpusets>
- `SetProcessInformation`：<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setprocessinformation>
- `MEMORY_PRIORITY_INFORMATION`：<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/ns-processthreadsapi-memory_priority_information>
- Job Objects：<https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects>
- Job CPU 速率控制结构：<https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_cpu_rate_control_information>
- `SetProcessWorkingSetSize`：<https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-setprocessworkingsetsize>
- `CreateToolhelp32Snapshot` / `PROCESSENTRY32W`：<https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-createtoolhelp32snapshot>
- `QueryFullProcessImageNameW`：<https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-queryfullprocessimagenamew>

## 许可证

MIT，见 `LICENSE`。
