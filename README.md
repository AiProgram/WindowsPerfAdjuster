# WindowsPerfAdjuster

一个用 **C++17 + 公开 Win32 API** 实现的 Windows 进程性能调优命令行演示。它参考《Windows 第三方应用官方性能配置管控机制研究报告》中关于 **Process Lasso** 及“类别 B：外部工具以公开手段调整其他进程”的分析，用真实进程和可重复的对照实验展示：

- CPU 亲和度如何把高负载应用的 CPU 使用量压到指定核心数；
- CPU Sets、优先级、Job Objects、动态亲和度限幅各自能做什么、边界在哪里；
- 工作集修剪为何会带来缺页代价；
- `ProcessPowerThrottling` 为什么只是提示而不是 CPU 配额。

> 这不是 Process Lasso 的复刻或替代品。所有演示只使用公开 Win32 API，仅做短时的运行时调整，不注入、不修改目标内存、不写 IFEO 持久化规则，也不承诺对任意应用的性能收益。

## 下载预编译版本

GitHub Release：[v1.0.0](https://github.com/AiProgram/WindowsPerfAdjuster/releases/tag/v1.0.0)

| 平台 | 单文件下载 | 压缩包（含 README、LICENSE） |
|---|---|---|
| Windows x64 | [winperf-v1.0.0-windows-x64.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.0.0/winperf-v1.0.0-windows-x64.exe) | [winperf-v1.0.0-windows-x64.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.0.0/winperf-v1.0.0-windows-x64.zip) |
| Windows x86 | [winperf-v1.0.0-windows-x86.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.0.0/winperf-v1.0.0-windows-x86.exe) | [winperf-v1.0.0-windows-x86.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.0.0/winperf-v1.0.0-windows-x86.zip) |
| Windows ARM64 | [winperf-v1.0.0-windows-arm64.exe](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.0.0/winperf-v1.0.0-windows-arm64.exe) | [winperf-v1.0.0-windows-arm64.zip](https://github.com/AiProgram/WindowsPerfAdjuster/releases/download/v1.0.0/winperf-v1.0.0-windows-arm64.zip) |

发布文件为 Release 构建，静态链接 C 运行时（`/MT`），三个架构的 PE 依赖均只有 `KERNEL32.dll`，无需安装 Visual C++ Redistributable。下载后请核对 Release 附带的 `SHA256SUMS.txt`。

## 实测结果

以下数据来自 `docs/sample-report.json`，在 6 个逻辑 CPU 的单处理器组 ARM64 虚拟机上默认参数运行。**CPU 百分比是目标进程占整机总 CPU 的比例**，核数由目标进程 CPU 时间 / 墙钟时间计算；其他机器上绝对值会变化，但对照关系可复现。

| 演示 | Win32 机制 | 基线 | 调整后 | 实测变化或观察 |
|---|---|---:|---:|---|
| `affinity` | `SetProcessAffinityMask` 硬亲和性 | 97.1% 总 CPU / 5.83 核 | 16.4% / 0.99 核 | **-83.1%**；绑定到 1 个逻辑 CPU 后，12 个忙等线程也只能用到约 1 核 |
| `cpusets` | `SetProcessDefaultCpuSets` 软亲和性 | 95.2% / 5.71 核 | 16.5% / 0.99 核 | -82.7%；API 读回默认 CPU Set 为 `{256}`（CPU 0） |
| `job` | Job Object CPU 速率硬上限 25% | 97.0% / 5.82 核 | 22.2% / 1.33 核 | 配额 1.50 核，本次略低于配额；短采样窗口和调度间隔会带入少量偏差 |
| `limiter` | 动态切换亲和性掩码（教学式 CPU Limiter） | 98.1% / 5.89 核 | 30.1% / 1.80 核 | 目标 30%（1.80 核），实际 1.80 核 |
| `priority` | `SetPriorityClass`：后台工作负载 Normal → Idle | 平均批延迟 24.38 ms，p95 117.04 ms，20 批 | 7.16 ms，p95 7.57 ms，124 批 | **-70.6%**；优先级改变竞争时的调度顺序，不提供 CPU 配额 |
| `memory` | `SetProcessWorkingSetSize(handle, -1, -1)` | 工作集 262 MB | 工作集 0 B | 私有提交仍是 257 MB；重新触页新增 **65,690** 次缺页，工作集回到 256.6 MB，耗时约 102 ms |
| `power` | `SetProcessInformation(ProcessPowerThrottling)` 执行速度节流 | 95.9% / 5.75 核 | 97.7% / 5.86 核 | API 成功读回 `execution-speed=on`，但 CPU 使用基本不变（+1.8% 为噪声）；它是电源/调度提示而非硬配额 |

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
pwsh -File .\scripts\package-release.ps1 -Version 1.0.0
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

# 4) 自动化回归：构建、运行全部演示、校验阈值
pwsh -File .\scripts\verify.ps1
```

`verify.ps1` 默认会让全部演示运行一遍（约 35 秒），断言结果写入 `build\verify-report.json`。它检查确定性行为（API 读回、硬限制后的核数、Job 容差、动态限幅跟踪、内存修剪后的重新缺页）以及优先级实验的方向性改善；在负载很重的机器上，计时类阈值可能需要更大容差。

## 演示说明

### 1. `affinity`：CPU 亲和度硬限制（重点）

- 机制：父进程启动一个忙等工作负载，然后对其进程句柄调用 `SetProcessAffinityMask`。
- 对照：全核（6 核）→ 3 核 → 1 核，每个阶段用 `GetProcessTimes` 采样进程 CPU 时间，除以墙钟时间和整机逻辑 CPU 数。
- 结果：即使工作负载有 12 个忙等线程，限制到 1 个逻辑 CPU 后也只能消耗约 1 核。这是硬亲和性：排除了 CPU 集合之外的逻辑处理器，线程再多也无法扩大 CPU 总量。
- 边界：会降低应用可用的并行吞吐；应用可能自己修改亲和性；跨 64 个以上逻辑处理器的系统涉及处理器组，不能简单用一个 64 位掩码表达。

### 2. `cpusets`：CPU Sets 软亲和性

- 机制：用 `GetSystemCpuSetInformation` 枚举 CPU Set，用 `SetProcessDefaultCpuSets` 设置进程默认 CPU Set。
- 结果：把默认 CPU Set 限定到一个后，高负载进程从约 5.71 核降到约 0.99 核。
- 边界：CPU Sets 是**软**亲和性（调度偏好），系统在核心保留、电源管理或争用时可能不完全遵守；同时，硬亲和性掩码优先于冲突的 CPU Sets。需要确定性的强限制时，应使用 `SetProcessAffinityMask` 或 Job CPU 配额。

### 3. `job`：Job Objects CPU 速率硬上限

- 机制：`CreateJobObjectW` + `SetInformationJobObject(JobObjectCpuRateControlInformation)`，`ControlFlags = ENABLE | HARD_CAP`，`CpuRate = percent * 100`。
- 流程：在工作负载开始反压之前先把进程加入带 `KILL_ON_JOB_CLOSE` 的 Job，再在运行中设置 25% 的硬上限，最后查询读回确认。
- 结果：配额为系统 CPU 的 25%（6 核系统约 1.50 核）。示例运行实测约 1.33 核，其他运行时会在 1.5 核附近上下波动；短采样窗口和调度间隔会造成少量偏差，因此不要把它当作精确的硬实时计量。
- 边界：CPU 速率控制约束整个 Job（包括子进程）；如果目标已在别的 Job 中，会受嵌套 Job、breakaway 标志和父 Job 配额影响；已运行进程不一定能被重新包裹；对浏览器/Office 这类多进程应用只限制一个进程会漏掉子进程。

### 4. `limiter`：动态亲和度占空比（Process Lasso CPU Limiter 思路）

- 报告指出 Process Lasso 的 CPU Limiter 通过动态改变亲和性并恢复来实现限制，而不是依赖应用官方配额。
- 本演示复现这个思路：目标为 30% 系统 CPU（6 核系统即 1.80 核）时，基底掩码为 1 核，并按累计 CPU 时间预算在“1 核”和“额外开放 1 核”之间以 20 ms 时间片切换，让平均核数贴近目标。
- 结果：目标 1.80 核，实测 1.80 核。
- 边界：这是教学式实现，不是 Process Lasso 的代码或精确算法；频繁切换会有迁移和调度开销。若需要稳定的强约束，优先使用 Job CPU 速率硬上限。

### 5. `priority`：优先级类与竞争响应性

- 场景：后台忙等进程（4 个 Normal 线程）与延迟敏感探针都绑定到同一个 CPU 0，人为制造竞争。
- 对照：后台为 Normal 时，探针平均批处理约 24.4 ms、p95 约 117.0 ms、完成 20 批；把后台降到 Idle 后，平均约 7.2 ms、p95 约 7.6 ms、完成 124 批。
- 说明：优先级类改变的是竞争时的调度先后，不是 CPU 配额。被降到 Idle 的进程在 CPU 空闲时仍可运行；高/实时优先级可能饿死其他任务，所以本工具拒绝设置 `Realtime`。

### 6. `memory`：工作集修剪的收益与代价

- 机制：内存工作负载先分配并触页 256 MB，父进程调用 `SetProcessWorkingSetSize(handle, -1, -1)` 修剪其工作集。
- 结果：工作集立即从约 262 MB 降到 0 B，但私有提交仍约 257 MB；重新触页 256 MB 时发生约 65,690 次缺页，工作集回到约 257 MB，耗时约 102 ms。
- 结论：修剪只是让页面离开工作集，不等于释放提交内存；反复“清内存”可能增加缺页、延迟和耗电。报告不推荐把它当成通用优化；本 demo 只用它展示代价。

### 7. `power`：执行速度节流是提示，不是配额

- 机制：`SetProcessInformation(ProcessPowerThrottling)`，只使用公开的 `Version`、`ControlMask`、`StateMask` 和 `PROCESS_POWER_THROTTLING_EXECUTION_SPEED`（结构最低要求 Windows 10 1709）。
- 结果：API 成功读回 `execution-speed=on`，但在接入电源的虚拟机上，忙等进程的 CPU 使用基本不变。
- 结论：它依赖电源模式、电池/散热和系统调度策略，效果不保证。不能用它冒充 CPU 限幅器，也不应使用未公开的 EcoQoS 字段。

## 手动查看与调整进程

`apply` 和 `inspect` 用于演示对已有进程的操作，每项修改都用 API 读回验证。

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

## 范围与安全边界

本 demo 有意只覆盖“公开 API 的运行时机制”，不做的内容包括：

- 不写 IFEO 或其他持久化规则；
- 不注入 DLL、不创建远程线程、不修改目标进程内存或指令；
- 不使用未公开的 `Nt*`/`Zw*`、未公开 `ProcessInformationClass` 或未公开 EcoQoS 位；
- 不设置 `Realtime` 优先级；
- 不循环修剪工作集，不常驻运行，不声称“优化后一定更快”。

这些取舍与研究报告的结论一致：**策略归应用，调度归系统，注入一律排除**。类别 B（外部工具调用公开 Win32 API）适合单点、短时、可回滚的运行调优；它不是目标应用厂商的兼容性承诺，也不懂应用语义。对浏览器、通信、安全软件、游戏反作弊或关键后台服务，应优先使用应用自己的策略（类别 A），或把 B 类操作限制在有工单、有指标、可回滚的例外中。

与 Process Lasso 的关系：报告指出 Process Lasso 的优先级、I/O 优先级、内存优先级、亲和性、CPU Sets 和规则持久化都对应 Windows 原生概念与公开 API；其 I/O 优先级只是提示，不保证 QoS，规则持久化可用 IFEO 但目标应用厂商并未因此承诺兼容。本 demo 演示了其中**进程优先级、亲和性、CPU Sets、CPU 配额思路和工作集修剪**；未实现 I/O 优先级和基于 IFEO 的持久化规则。

## CLI 参考

```text
winperf info
winperf inspect --pid <PID>
winperf apply --pid <PID> [--affinity ...] [--priority ...] [--cpu-sets ... | --cpu-sets-clear]
               [--throttle on|off] [--memory-priority ...] [--trim-working-set]
winperf demo <affinity|cpusets|job|limiter|priority|memory|power|all> [选项]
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
│   ├── manage.*              # apply / inspect / info
│   ├── common.*              # 控制台、字符串、JSON 辅助
│   └── main.cpp              # CLI 入口
├── scripts/verify.ps1        # 自动验证脚本
├── scripts/package-release.ps1 # 三架构 Release 打包脚本
├── docs/                     # 真实运行样例
└── README.md
```

## 参考

- 研究报告：《Windows 第三方应用官方性能配置管控机制研究报告》（用户提供，2026-12-22），重点参考“类别 B”与 Process Lasso 相关章节。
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

## 许可证

MIT，见 `LICENSE`。
