# 类别 A 厂商策略支持说明

本文档面向使用 `winperf policy` 的管理员和性能调优人员，详细说明：

- 每个应用支持哪些官方策略，策略键到底控制什么功能；
- 每个取值（尤其是 Firefox 的 true/false 和 Chrome Memory Saver 的三个挡位）分别意味着什么、有什么代价；
- 所有 CLI 子命令与选项、覆盖优先级、备份回滚和安全边界。

这些机制对应研究报告中的**类别 A**：策略由 Edge、Chrome、Firefox、VS Code、OneDrive 或 Zoom 自己解释并执行。本工具只写入官方文档规定的注册表位置或 `policies.json`，不修改应用私有配置、可执行文件或进程内存。

> 类别 A 不是“必然提速”的承诺。休眠/丢弃标签页、遥测、后台模式、更新节奏和网络限速各有适用范围；请结合实际指标和厂商策略页面验证。

## 1. 先看参数对应什么功能

| 应用 | 参数 | 实际控制的功能 | 是否直接限制 CPU/内存 |
|---|---|---|---|
| Edge | `SleepingTabsEnabled` | 是否允许后台空闲标签页进入休眠 | 通过休眠间接降低后台 CPU、内存、电量消耗 |
| Edge | `SleepingTabsTimeout` | 后台标签页空闲多少秒后才允许自动休眠 | 时间越短越早回收资源，不是 CPU 配额 |
| Edge | `BatterySaverModeAvailability` | 是否在电池供电且电量低时启用能量节省 | 仅带电池且未接电源的设备有意义 |
| Chrome | `HighEfficiencyModeEnabled` | Memory Saver（内存节省模式）的开关 | 开启后丢弃不活跃后台标签页以回收内存 |
| Chrome | `MemorySaverModeSavings` | Memory Saver 的节省挡位：Moderate / Balanced / Maximum | 调整回收积极程度，不是固定超时或硬上限 |
| Chrome | `BackgroundModeEnabled` | 关闭最后窗口后是否保留后台 Chrome 进程 | 关闭可减少空闲后台驻留 |
| Chrome | `HardwareAccelerationModeEnabled` | 是否使用 GPU 硬件加速 | 关闭通常把负载移到 CPU，主要用于排障 |
| Chrome | `WindowOcclusionEnabled` | 窗口被遮挡时是否暂停/降低绘制 | 降低被遮挡窗口的 CPU/GPU 唤醒 |
| Firefox | `HardwareAcceleration` | 是否允许 GPU 硬件加速；false 强制软件渲染并锁定 | false 可能增加 CPU 占用与耗电 |
| Firefox | `DisableLaunchOnLogin` | 是否移除 Windows 登录自启动入口并禁止用户重开 | 减少开机自动运行的 Firefox 入口 |
| Firefox | `DisableTelemetry` | 是否停止 Firefox 自身遥测的收集、本地上报归档与上传 | 数据采集/后台上报开关，不是配额 |
| Firefox | `DisableRemoteImprovements` | 是否阻止版本更新之间远程下发的配置变更 | 让版本内行为更固定，不是关闭更新 |
| Firefox | `NetworkPrediction` | 是否允许 HTTP/HTTPS 的 DNS 预取并锁定 | 只减少推测性 DNS 解析，不是主要内容性能项 |
| VS Code | `UpdateMode` | 自动更新检查的时机：none/manual/start/default | 改变更新后台活动，不是 CPU/内存上限 |
| VS Code | `TelemetryLevel` | 产品遥测级别：all/error/crash/off | 数据上报开关，不控制扩展遥测 |
| OneDrive | `EnableAutomaticUploadBandwidthManagement` | 根据可用带宽自动管理上传速率 | 网络吞吐策略，不是 CPU 配额 |
| OneDrive | `AutomaticUploadBandwidthPercentage` | 上传速率占可用上行的百分比（10-99%） | 相对限速，不是固定 KB/s |
| OneDrive | `UploadBandwidthLimit` / `DownloadBandwidthLimit` | 固定上传/下载上限（KB/s） | 同步网络限速，不是 CPU 配额 |
| OneDrive | `PreventNetworkTrafficPreUserSignIn` | 用户登录前是否允许同步客户端产生网络流量 | 仅约束登录前阶段 |
| Zoom | `BandwidthLimitUp` / `BandwidthLimitDown` | 会议媒体发送/接收最大带宽（Kbps） | 影响画质、帧率、流量，不是 CPU 上限 |
| Zoom | `IgnoreBandwidthLimits` | 是否忽略网页门户按 IP 下发的带宽限制 | 让本地策略优先，可能违反组织网络策略 |
| Zoom | `EnableIndependentDataPort` | 是否为音频/屏幕共享/视频启用独立媒体端口 | 便于 QoS/隔离，不直接提速或限 CPU |

## 2. 快速阅读策略类型

- `REG_DWORD`：Windows 32 位整数。布尔策略通常 `1`=开启、`0`=关闭；也接受部分常见别名（如 `on/off`、`true/false`）。
- `REG_SZ`：Windows 字符串。VS Code 的枚举值和 Zoom 的 Kbps 数值以字符串保存。
- Firefox 的五个策略字段都是 `policies.json` 中的 JSON boolean（`true` 或 `false`）。
- **Mandatory（强制）**：策略覆盖用户设置。默认模式。
- **Recommended（推荐）**：仅供支持该能力的策略使用，用户可以覆盖；本工具默认写强制路径，只有显式 `--mode recommended` 才写 `Recommended` 子键。
- **scope**：Edge/Chrome/VS Code/Zoom 支持 `user`（HKCU）或 `machine`（HKLM）；OneDrive 按参数固定 HKCU 或 HKLM；Firefox 是安装目录文件，不使用 scope。
- `--set app.Policy=unset` 可删除某个值，`--set` 的值也可以是带单位的时间或可读枚举名（如 `edge.SleepingTabsTimeout=30m`、`chrome.MemorySaverModeSavings=maximum`）。

## 3. 支持的应用一览

| 应用 | 下发方式 | 策略位置 | 当前支持 |
|---|---|---|---|
| Microsoft Edge | Windows 注册表策略 | `HKLM` 或 `HKCU` 下的 `SOFTWARE\Policies\Microsoft\Edge`；推荐策略加 `\Recommended` | `SleepingTabsEnabled`、`SleepingTabsTimeout`、`BatterySaverModeAvailability` |
| Google Chrome | Windows 注册表策略 | `HKLM` 或 `HKCU` 下的 `SOFTWARE\Policies\Google\Chrome`；推荐策略加 `\Recommended` | `BackgroundModeEnabled`、`HardwareAccelerationModeEnabled`、`WindowOcclusionEnabled`、`HighEfficiencyModeEnabled`、`MemorySaverModeSavings` |
| Mozilla Firefox | 官方企业策略文件 | `<firefox.exe 目录>\distribution\policies.json` | `HardwareAcceleration`、`DisableLaunchOnLogin`、`DisableTelemetry`、`DisableRemoteImprovements`、`NetworkPrediction` |
| Visual Studio Code | Windows 注册表策略（ADMX） | `HKLM` 或 `HKCU` 下的 `Software\Policies\Microsoft\VSCode` | `UpdateMode`、`TelemetryLevel` |
| Microsoft OneDrive 同步客户端 | Windows 注册表策略（OneDrive.admx） | `HKLM\SOFTWARE\Policies\Microsoft\OneDrive`（计算机策略）或 `HKCU\SOFTWARE\Policies\Microsoft\OneDrive`（用户固定限速） | `EnableAutomaticUploadBandwidthManagement`、`AutomaticUploadBandwidthPercentage`、`UploadBandwidthLimit`、`DownloadBandwidthLimit`、`PreventNetworkTrafficPreUserSignIn` |
| Zoom Workplace | Windows 注册表策略（Zoom ADMX） | `HKLM` 或 `HKCU` 下的 `Software\Policies\Zoom\Zoom Meetings\Meetings`；推荐策略用 `...\Zoom Meetings\Recommended\Meetings` | `BandwidthLimitUp`、`BandwidthLimitDown`、`IgnoreBandwidthLimits`、`EnableIndependentDataPort` |

实际使用前可运行 `winperf policy list --app <id>`。v1.2.0 起该命令会为每个策略打印：功能详解、每个允许值的含义、目标位置、是否支持 Recommended、生效边界与代价、官方文档链接；`policy list --json <文件>` 还包含结构化字段 `behavior`、`caveats`、`valueDetails`（每项含 `value`、`label`、`detail`、`aliases`）。安装检测与当前读回值用 `policy show`。

## 4. 策略明细与参数解释

### 4.1 Microsoft Edge

目标路径：强制 `SOFTWARE\Policies\Microsoft\Edge`，推荐 `SOFTWARE\Policies\Microsoft\Edge\Recommended`；默认写 `HKCU`，`--scope machine` 写 `HKLM`。三个策略均支持 `--mode recommended`，官方均支持动态刷新；可在 `edge://policy` 确认。

| 策略 | 类型 | 取值 | 版本 | 功能 |
|---|---|---|---|---|
| `SleepingTabsEnabled` | `REG_DWORD` | `0/1`（也接受 on/off 等） | Edge Windows ≥88 | 休眠标签页总开关 |
| `SleepingTabsTimeout` | `REG_DWORD` | 官方九档秒数（见下） | Edge Windows ≥88 | 后台标签页空闲多久后自动休眠 |
| `BatterySaverModeAvailability` | `REG_DWORD` | `0` 关闭；`1` 电池低电量时启用；`2` 已弃用（等同 1） | Edge Windows ≥160 | 能量节省（原效率模式）触发条件 |

#### 4.1.1 `SleepingTabsEnabled`：后台标签页自动休眠开关

- **它做什么**：开启后，Edge 用启发式规则识别一段时间不活跃的后台标签页并让其休眠，降低这些页面的 CPU、内存与电量消耗。正在播放声音/视频、显示通知等被认为仍在执行有用工作的后台页面会被避开。标签页仍保留在标签栏。
- `1`：开启 Sleeping Tabs；推荐值。配合 `SleepingTabsTimeout` 决定多快进入休眠。
- `0`：在策略层关闭 Sleeping Tabs。官方特别说明：中等内存压力下，系统仍可能先冻结（sleep）标签页，再将其丢弃。
- **未配置**：用户可以自己选择是否开启；Edge 默认开启。
- 要验证超时是否按计划生效，应同时检查 `SleepingTabsEnabled` 与 `SleepingTabsTimeout` 两个值。

#### 4.1.2 `SleepingTabsTimeout`：休眠前的后台空闲时间

- **它做什么**：设置后台标签页持续无活动多久后，Edge 自动将其休眠。单位是**秒**，存为 `REG_DWORD`。它不是“到点强杀进程”，也不是给前台标签页限速。
- **允许值**：只允许 Edge 官方策略选项中的 9 个离散档位，不接受任意秒数；本工具接受裸整数秒或带单位写法，写入前统一换算为秒。

| 秒数（注册表值） | 可直接输入 | 含义 | 倾向与代价 |
|---:|---|---|---|
| 30 | `30`、`30s`、`30秒` | 空闲 30 秒 | 最积极；重载后台标签页最频繁，适合内存紧张 |
| 300 | `300`、`5m`、`5分钟` | 5 分钟 | 回收较积极，重载比 15 分钟档常见 |
| 900 | `900`、`15m`、`15分钟` | 15 分钟 | **官方默认档**；兼顾回收资源与保留后台驻留 |
| 1800 | `1800`、`30m`、`30分钟` | 30 分钟 | 较保守 |
| 3600 | `3600`、`1h`、`1小时` | 1 小时 | 更久保留后台页面状态 |
| 7200 | `7200`、`2h` | 2 小时 | 回收更慢 |
| 10800 | `10800`、`3h` | 3 小时 | 主要回收长时间不活跃页 |
| 21600 | `21600`、`6h` | 6 小时 | 非常保守，基本只处理长期挂起页 |
| 43200 | `43200`、`12h` | 12 小时 | 官方最长档，休眠最不积极 |

- 还接受 `sec/secs/second/seconds`、`min/mins/minute/minutes`、`hr/hrs/hour/hours`、`分/分钟/秒/小时/时` 等单位（大小写不敏感）；例如 `30min`、`1小时`。`10m`、`86400`、`1.5h`、`15x` 等非官方或畸形输入会被拒绝，`dry-run` 也不会生成计划成功结果。
- **默认与条件**：官方默认超时是 900 秒（15 分钟）；未配置该策略时由用户选择。自动休眠要求 `SleepingTabsEnabled` 为 1 或未配置，并且用户启用了休眠标签页设置。
- **与能量节省的关系**：能量节省激活时，Edge 取“本超时”与“能量节省超时”的较短者。能量节省超时为：最大节省模式 5 分钟；其他激活模式 30 分钟，内存小于 6GB 的设备为 15 分钟。
- `edge-savings` 预设把开关设为 1、超时固定为官方默认 900 秒；可直接用 `--edge-sleep-timeout 5m` 或 `--set edge.SleepingTabsTimeout=1800` 调整。

#### 4.1.3 `BatterySaverModeAvailability`：何时启用能量节省

- **它做什么**：配置 Edge 的能量节省（Energy Saver，旧称效率模式）何时启用。启用后 Edge 以减少资源消耗为目标调整后台行为，例如让休眠标签页使用更短的空闲超时。
- `0`：关闭能量节省。`1`：设备带电池、拔出电源且电量低时启用；推荐。`2`：已弃用，Edge 160 起按 1 处理，仅为兼容读取保留。
- **边界**：只对带电池且未接电源的设备有效；台式机或接着电源时看不到效果。旧 `EfficiencyMode` 系列已被 Microsoft 标记为弃用并由本策略取代，本工具不提供，避免把已弃用键当作长期可靠配置。

来源：[SleepingTabsEnabled](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled)、[SleepingTabsTimeout](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabstimeout)、[BatterySaverModeAvailability](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/batterysavermodeavailability)、[EfficiencyMode（已弃用）](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/efficiencymode)。

### 4.2 Google Chrome

目标路径：强制 `SOFTWARE\Policies\Google\Chrome`；`BackgroundModeEnabled` 是 Chrome 当前唯一支持 Recommended 的策略，写 `...\Chrome\Recommended`。其余四项（包括两个 Memory Saver 参数）在 Chromium 官方策略定义中没有 Recommended 标记，只能以 `--mode mandatory` 应用。默认 `HKCU`，`--scope machine` 写 `HKLM`。

#### 4.2.1 Memory Saver：两个策略键分别控制开关和挡位

这是最容易混淆的一点：**Chrome 界面里的 Memory Saver 对应两个独立策略**。Chromium 仍沿用旧名称 High Efficiency Mode 作为策略键名，所以开关键叫 `HighEfficiencyModeEnabled`；节省挡位则由 `MemorySaverModeSavings` 控制。

| 策略 | 类型 | 允许值 | 含义 |
|---|---|---|---|
| `HighEfficiencyModeEnabled` | `REG_DWORD` 布尔 | `0/1`（也接受 off/on、false/true） | `0` 关闭 Memory Saver；`1` 开启。未配置时由用户在 `chrome://settings/performance` 控制。 |
| `MemorySaverModeSavings` | `REG_DWORD` 枚举 | `0`=Moderate、`1`=Balanced、`2`=Maximum；`--set` 也接受可读名称 | 调整 Chrome 判定后台标签页“不活跃”和何时丢弃它们的积极程度。 |

- **`HighEfficiencyModeEnabled=1` 做什么**：Memory Saver 开启后，Chrome 根据节省挡位与内部启发式把一段时间不活跃的后台标签页丢弃（discard）以回收内存。标签页仍留在标签栏，但切回时需要重新加载页面。正在使用音频、被固定或符合 Chrome 豁免规则的页面可能不会被丢弃；实际回收量取决于打开的页面。
- **`HighEfficiencyModeEnabled=0`**：关闭 Memory Saver；Chrome 不再通过该功能主动丢弃后台页来省内存，后台标签页占用可能更高。即使该功能关闭，操作系统或 Chrome 的其他内存压力机制仍可能丢弃标签页。
- **`MemorySaverModeSavings` 做什么**：官方定义说明它影响“如何用启发式决定何时丢弃标签页”，不是固定秒数、内存硬上限或 CPU 配额。**只有 Memory Saver 已通过设置或 `HighEfficiencyModeEnabled=1` 启用时才生效；单独写 `MemorySaverModeSavings` 不会开启 Memory Saver**。未配置该挡位时由用户在 `chrome://settings/performance` 选择。

| UI/官方挡位 | 注册表值 | `--set ...=` 可读值 | 具体行为 | 代价 |
|---|---:|---|---|---|
| Moderate（中度节省） | `0` | `moderate` | 标签页要经历更长的空闲时间才会被视为不活跃；三档中回收最保守 | 后台页面保留最多、重载最少，但内存节省相对最少 |
| Balanced（平衡） | `1` | `balanced` | 官方策略描述为“最优/平衡时间”；回收与体验折中。`chrome-low-background` 预设采用此档 | 折中 |
| Maximum（最大节省） | `2` | `maximum` | 标签页空闲更短时间就被视为可回收，三档中回收最积极 | 省内存最多，但标签页重载与网络流量也最多，适合内存紧张 |

示例：

```powershell
# 推荐档：同时写 HighEfficiencyModeEnabled=1 与 MemorySaverModeSavings=1
.\build\winperf.exe policy apply --app chrome --chrome-memory-saver balanced --scope user --apply

# 在现有预设上改为最大节省：自动启用 Memory Saver 并写挡位 2
.\build\winperf.exe policy apply --profile chrome-low-background --chrome-memory-saver maximum --scope user --apply

# 只调整挡位（前提：Memory Saver 已开启；可用 --set 或可读枚举名）
.\build\winperf.exe policy apply --set chrome.MemorySaverModeSavings=moderate --scope user --apply

# 验证：成功后 chrome://policy 应显示 HighEfficiencyModeEnabled=1、MemorySaverModeSavings=2
```

`--chrome-memory-saver` 的完整取值与写入效果：

| 选项值 | 写入 `HighEfficiencyModeEnabled` | 写入 `MemorySaverModeSavings` | 用途 |
|---|---|---|---|
| `moderate` / `balanced` / `maximum` | `1` | `0` / `1` / `2` | 启用 Memory Saver 并设定对应挡位 |
| `on`（也接受 enable/enabled） | `1` | 不改动（不新增也不删除） | 只启用，保留已有挡位策略；若原本未配置挡位，则由 Chrome/用户设置决定 |
| `off`（也接受 disable/disabled） | `0` | `unset` | 关闭 Memory Saver 并清除残留挡位值 |
| `user`（也接受 default/auto/unset） | `unset` | `unset` | 移除两个策略值，恢复 Chrome 设置页的用户控制 |

版本依据：`HighEfficiencyModeEnabled` Chromium 定义支持 `chrome.*:108-`；`MemorySaverModeSavings` 支持 `chrome.*:126-`。后者在 v1.2.0 新纳入。核对 Chromium 官方策略定义（2026-12-28）：[HighEfficiencyModeEnabled.yaml](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/components/policy/resources/templates/policy_definitions/Miscellaneous/HighEfficiencyModeEnabled.yaml)、[MemorySaverModeSavings.yaml](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/components/policy/resources/templates/policy_definitions/Miscellaneous/MemorySaverModeSavings.yaml)，以及 [Chrome Enterprise 策略列表](https://chromeenterprise.google/policies/)、[Chrome 帮助：自定义 Chrome 性能](https://support.google.com/chrome/answer/12929150?hl=zh-Hans)。

#### 4.2.2 其他 Chrome 参数

| 策略 | 取值与功能 | 代价/边界 |
|---|---|---|
| `BackgroundModeEnabled` | `0` 关闭后台模式：关闭最后一个窗口后不保留后台 Chrome 进程，也不会因后台模式随 Windows 登录启动；`1` 保留后台模式，关闭全部窗口后后台应用/扩展仍可能运行。推荐 `0`；支持 Recommended。 | 若依赖关闭窗口后的后台下载、通知或扩展活动，不应设 0。 |
| `HardwareAccelerationModeEnabled` | `1` 在可用时使用 GPU 做界面合成、视频/图形加速；`0` 禁用 GPU 硬件加速，让更多工作由 CPU 的软件路径完成。仅强制模式。 | **不是通用提速项**：0 可能降低 GPU 占用，但通常提高 CPU 占用、耗电并降低动画/视频性能；仅在驱动崩溃、花屏等排障/兼容性场景考虑。 |
| `WindowOcclusionEnabled` | `1` 启用原生窗口遮挡检测：Chrome 窗口被其他窗口遮挡时视为不可见，暂停/降低绘制、合成与刷新，降低 CPU/GPU 占用；`0` 关闭检测。推荐 `1`；仅强制模式。 | 多窗口重叠且 Chrome 不总在前台时最有效；窗口始终可见或独占前台时基本无差别；远程桌面/虚拟机等遮挡判断需实测。 |

Chrome 策略来源：[Chrome Enterprise 策略列表](https://chromeenterprise.google/policies/)、Chromium `components/policy/resources/templates/policy_definitions/Miscellaneous` 下对应的官方 YAML（`BackgroundModeEnabled.yaml`、`HardwareAccelerationModeEnabled.yaml`、`WindowOcclusionEnabled.yaml`、`HighEfficiencyModeEnabled.yaml`、`MemorySaverModeSavings.yaml`）。

### 4.3 Mozilla Firefox：五个布尔选项到底分别控制什么

Firefox 的选项不是“性能档位”，而是五个彼此独立的企业策略开关。本工具把结果写入 `<firefox.exe 目录>\distribution\policies.json` 的 `"policies"` 对象，例如：

```json
{
  "policies": {
    "HardwareAcceleration": true,
    "DisableLaunchOnLogin": true,
    "DisableTelemetry": true,
    "DisableRemoteImprovements": true,
    "NetworkPrediction": false
  }
}
```

写入时会读取并合并已有 `policies.json`，保留未知策略和顶层字段；修改后需重启 Firefox，在 `about:policies` 查看最终识别情况。文件按字节备份，回滚可精确恢复原内容。以下解释依据 Mozilla 官方管理员参考（页面更新于 2026-12-22，2026-12-28 核对）。

#### 4.3.1 `HardwareAcceleration`：硬件加速（GPU 渲染/合成）

- **控制的功能**：Firefox 是否允许硬件加速，即把部分渲染、合成等工作交给 GPU，而不是全部由 CPU 软件路径承担。对应偏好 `layers.acceleration.disabled`；版本：Firefox ≥60（官方兼容表 Firefox ESR ≥60）。
- `true`：保持硬件加速启用。官方说明这与**不设置该策略相同**；`firefox-low-overhead` 预设写 true，表示不把关闭硬件加速当作默认优化。它也不会绕过 Firefox 自身的 GPU 驱动黑名单；若驱动被判定不兼容，Firefox 仍可能使用软件渲染。
- `false`：禁用硬件加速并锁定，用户无法在设置中重新开启。可能降低 GPU 使用，但常见代价是 CPU 占用升高、动画/视频/高分辨率页面更易掉帧、功耗增加。适合 GPU 驱动崩溃、花屏或需要软件渲染排障的环境，**不是通用性能提升**。
- CLI 示例：`--set firefox.HardwareAcceleration=false`；写回原值用 `--set firefox.HardwareAcceleration=unset` 或回滚备份。

#### 4.3.2 `DisableLaunchOnLogin`：禁止随 Windows 用户登录自动启动

- **控制的功能**：阻止 Firefox 在 Windows 用户登录时自动启动。对应偏好 `browser.startup.windowsLaunchOnLogin.enabled`；版本要求：**Firefox Windows ≥155**。官方兼容表把 Firefox ESR 标为不支持，旧版会忽略该策略。
- `true`：移除已有的登录启动项，同时隐藏“设置 > 常规 > 启动”中的“Open Firefox automatically when your computer starts up / 开机时自动启动 Firefox”复选框，并禁止用户重新启用。这能减少每次登录时自动运行的一个程序入口。
- `false`：只是保留该选项供用户选择，**不会**关闭原先已经开启的登录自启动；效果等同未配置。
- **边界**：只影响 Windows 登录自启动，不影响用户手动打开 Firefox，也不会结束当前已经运行的 Firefox。它不是对 Firefox 进程的 CPU/内存限制，也不能替代运行时调度策略。macOS 156+ 才加入该策略，本工具面向 Windows。

#### 4.3.3 `DisableTelemetry`：停止 Firefox 自身遥测

- **控制的功能**：Firefox 自身遥测数据的收集与上传。涉及偏好 `datareporting.healthreport.uploadEnabled`、`datareporting.policy.dataSubmissionEnabled`、`toolkit.telemetry.archive.enabled`、`datareporting.usage.uploadEnabled`；版本：Firefox ≥60、ESR ≥60。
- `true`：停止遥测的收集与上传，并屏蔽 `about:telemetry` 页面。从 Firefox 83 / ESR 78.5 起，本地遥测数据的存储也会关闭。
- `false`：保持遥测开启，等同未配置。
- **边界与代价**：它是数据采集/后台上报开关，不是 CPU 或内存配额；不会阻止 Firefox 更新、扩展更新、账户同步、正常浏览或网站自身请求。Mozilla 官方提醒不建议禁用遥测，因为诊断数据帮助改进产品；企业需权衡更少的后台采集与失去诊断可观测性。

#### 4.3.4 `DisableRemoteImprovements`：阻止版本更新间隔期的远程改进

- **控制的功能**：Mozilla 可以在不发布完整新版本的情况下，通过远程配置调整 Firefox 的性能、稳定性或功能默认行为。此策略阻止 Firefox 在两次版本更新之间应用这类远程变更，使已安装版本内的行为更固定。官方未列受影响的用户偏好；版本：官方当前列 Firefox 148+、Firefox ESR 153+（Firefox Enterprise 149+）。
- `true`：停止应用更新间隔期远程下发的性能、稳定性与功能改进。适合希望行为在版本内可预测、由受控版本更新窗口统一变更的环境。
- `false`：保持允许远程改进，等同未配置。
- **边界与代价**：仅针对远程配置变更，不等同于停止 Firefox 应用更新、扩展更新或安全更新，也不会把已安装版本降级。代价是可能错过不必升级即可得到的稳定性/性能修复，应通过受控版本更新补上。旧版 Firefox 会忽略它不认识的策略，需在 `about:policies` 核实。

#### 4.3.5 `NetworkPrediction`：DNS 预取（Mozilla 称 network prediction）

- **控制的功能**：Firefox 是否对页面中的链接或资源提前做 DNS 解析，把结果缓存以便后续更快建立连接。对应偏好 `network.dns.disablePrefetch`、`network.dns.disablePrefetchFromHTTPS`；版本：Firefox ≥67、ESR ≥60.7。
- `true`：允许 DNS 预取并锁定该设置，用户不能从选项关闭。它可能缩短首次点击链接时等待 DNS/连接的时间。
- `false`：同时停止 HTTP 与 HTTPS 页面上的 DNS 预取并锁定。可减少推测性的 DNS 查询与少量后台解析/网络活动，但第一次访问相关站点时可能略慢。实际访问时所需的 DNS 解析仍会发生。
- **边界**：预取的是域名解析，不是预下载页面全部内容，也不等于允许后台标签页持续联网。对 CPU/内存的直接节省通常很小；不要把它当作主要省资源手段。原始策略官方页面为 [NetworkPrediction](https://firefox-admin-docs.mozilla.org/reference/policies/networkprediction/)。

#### 4.3.6 Firefox 预设 `firefox-low-overhead` 的含义

| 参数 | 预设值 | 解释 |
|---|---|---|
| `HardwareAcceleration` | `true` | 保持默认 GPU 加速，不用软件渲染换 CPU 负担 |
| `DisableLaunchOnLogin` | `true` | 移除登录自启动入口（需 Firefox 155+；ESR 暂不支持） |
| `DisableTelemetry` | `true` | 停止 Firefox 自身遥测收集、归档与上传 |
| `DisableRemoteImprovements` | `true` | 不在版本更新之间接受远程行为变更 |
| `NetworkPrediction` | `false` | 停止 HTTP/HTTPS 的 DNS 预取 |

这组预设的目标是减少自动启动、后台上报与推测性联网，并让版本内行为更稳定；**它不会关闭正在运行的 Firefox、不会停止浏览器/扩展更新，也不是 CPU/内存配额**。若某些机器/版本没有识别某项策略，以 `about:policies` 为准。来源：[Firefox 企业策略参考](https://firefox-admin-docs.mozilla.org/reference/policies/)、[HardwareAcceleration](https://firefox-admin-docs.mozilla.org/reference/policies/hardwareacceleration/)、[DisableLaunchOnLogin](https://firefox-admin-docs.mozilla.org/reference/policies/disablelaunchonlogin/)、[DisableTelemetry](https://firefox-admin-docs.mozilla.org/reference/policies/disabletelemetry/)、[DisableRemoteImprovements](https://firefox-admin-docs.mozilla.org/reference/policies/disableremoteimprovements/)、[NetworkPrediction](https://firefox-admin-docs.mozilla.org/reference/policies/networkprediction/)、[policies.json 配置指南](https://firefox-admin-docs.mozilla.org/guides/policies-configuration/)。

### 4.4 Visual Studio Code

目标路径：`HKLM` 或 `HKCU` 下的 `Software\Policies\Microsoft\VSCode`，值为 `REG_SZ` 字符串；策略覆盖用户/工作区设置，均为强制模式。

| 策略 | 取值 | 具体行为 | 代价/注意 |
|---|---|---|---|
| `UpdateMode`（≥1.67） | `none` | 禁用更新 | 不获得自动更新；不是长期支持承诺 |
| | `manual` | 关闭自动后台更新检查；用户手动检查更新时仍可获取 | 需要主动维护版本；本预设默认值 |
| | `start` | 只在启动时检查更新，关闭后续自动后台检查 | 适合经常重启的受管桌面 |
| | `default` | 启用周期性自动更新检查（VS Code 默认行为） | 自动更新流量与重启提示 |
| `TelemetryLevel`（≥1.99） | `all` | 发送使用情况数据、错误和崩溃报告 | 最多诊断信息 |
| | `error` | 只发送一般错误遥测和崩溃报告，不发送常规使用数据 | 失去使用情况遥测 |
| | `crash` | 只发送操作系统级崩溃报告 | 只保留崩溃诊断 |
| | `off` | 禁用全部 VS Code 产品遥测 | 扩展可能按自身设置另行发送遥测 |

- `UpdateMode` 改变的是更新检查/下载节奏与相应后台网络活动，不是 CPU/内存上限。推迟更新可能延迟安全与功能修复，应由部署系统分发版本。
- `TelemetryLevel` 只控制 VS Code 核心产品的遥测，不控制扩展自行发送的数据；不阻止扩展市场访问、更新检查或正常联网。
- 可用 `Developer: Policy Diagnostics` 查看 VS Code 实际收到的策略与有效值，或在 Command Palette 的 `Developer: Show Logs` → `Window` 查看策略读取错误。
- 来源：[VS Code Enterprise policies](https://code.visualstudio.com/docs/enterprise/policies)、[policyData.jsonc](https://github.com/microsoft/vscode/blob/main/build/lib/policies/policyData.jsonc)。

### 4.5 Microsoft OneDrive 同步客户端

均为 `SOFTWARE\Policies\Microsoft\OneDrive` 下的 `REG_DWORD`。OneDrive 的参数全部是**网络/同步行为**，不能直接降低 CPU 或内存；修改后需重启 `OneDrive.exe`。

| 策略 | 位置 | 范围/单位 | 功能、取值与边界 |
|---|---|---|---|
| `EnableAutomaticUploadBandwidthManagement` | HKLM | `0/1` | 开启“自动调整上传速率”：OneDrive 根据当前可用带宽动态调整上传速度。`1` 启用，官方优先推荐；`0` 不启用。启用 `1` 时不能同时存在百分比或固定上传限制。 |
| `AutomaticUploadBandwidthPercentage` | HKLM | 整数 10-99，% | 把上传上限设为可用上行吞吐的百分比。它是**相对比例**：`70` 表示约使用 70% 的可用上行，不是 70 KB/s；实际速率随网络条件变化。与自动管理=1、固定上传限速冲突；越低上传越慢但留出更多上行。`onedrive-percent` 预设为 70。 |
| `UploadBandwidthLimit` | HKCU | 整数 50-100000，**KB/s** | 固定上传速率上限，单位千字节每秒（不是 Kbps）。`1024` 约为 1 MiB/s，`2048` 约为 2 MiB/s。官方说明低于 50 会按 50 处理，本工具要求 50-100000。仅在严格限流时使用，并避免与自动/百分比同时配置；值过低显著拖慢上传/同步。`onedrive-fixed` 预设为 1024。 |
| `DownloadBandwidthLimit` | HKCU | 整数 50-100000，**KB/s** | 固定下载速率上限。`4096` 约为 4 MiB/s。只影响下载方向，不限制上传；官方不推荐长期启用，会拖慢同步体验；过低值明显降低下载速度。`onedrive-fixed` 预设为 1024。 |
| `PreventNetworkTrafficPreUserSignIn` | HKLM | `0/1` | `1` 阻止同步客户端在用户登录 Windows 之前产生同步网络流量；`0` 不限制。只约束登录前阶段，登录并启动 OneDrive 后同步仍正常进行；不是永久断网或全局禁用同步。 |

- **冲突规则**：官方要求不要同时启用自动上传管理与百分比/固定上传限制。本工具在写前检查本次变更及已有注册表值：`EnableAutomaticUploadBandwidthManagement=1` 与 `AutomaticUploadBandwidthPercentage`、`UploadBandwidthLimit` 三者只能按“自动管理”或“百分比/固定上传之一”选择；`AutomaticUploadBandwidthPercentage` 与 `UploadBandwidthLimit` 也互斥。冲突时直接失败、不写任何内容；可用同一命令的 `--set onedrive.UploadBandwidthLimit=unset` 或 `--set onedrive.AutomaticUploadBandwidthPercentage=unset` 清理旧值。
- **scope 约束**：自动管理、百分比与登录前流量位于 HKLM（通常需管理员）；固定上下行限制位于 HKCU（无需管理员）。显式 `--scope` 与策略固定单元冲突会报错；模拟后端可模拟 HKLM 写入，但仍遵守单元校验。
- 来源：[IT Admins - Use OneDrive policies to control sync settings](https://learn.microsoft.com/en-us/sharepoint/use-group-policy)。

### 4.6 Zoom Workplace

路径以官方 Zoom ADMX/注册表模板 7.3.0 为准：强制 `Software\Policies\Zoom\Zoom Meetings\Meetings`；推荐 `Software\Policies\Zoom\Zoom Meetings\Recommended\Meetings`。四项均支持 `--mode recommended`。

| 策略 | 类型/取值 | 功能与代价 |
|---|---|---|
| `BandwidthLimitUp` | `REG_SZ` 整数字符串，Kbps，工具范围 800-100000 | 桌面客户端在会议中发送音频、视频、屏幕共享的**最大上行媒体带宽**。值越低，你发出的画质/帧率或共享细节可能越差，但占用上行更少。官方说明低于 800 会按 800 处理。不是 CPU 上限或 Windows QoS。 |
| `BandwidthLimitDown` | `REG_SZ` 整数字符串，Kbps，800-100000 | 会议中接收音频、视频、屏幕共享的**最大下行媒体带宽**。值越低越省下行，但收到的画质/帧率可能越低；同样不是 CPU 配额。 |
| `IgnoreBandwidthLimits` | `REG_DWORD`，`0/1` | `0` 遵循 Zoom 网页门户按 IP 范围下发的带宽限制（网页端可覆盖本地值）；`1` 忽略网页门户下发的限制，让本地策略优先。它**不会取消本地仍生效的限速**，也不会提高物理带宽；可能违背组织管理员的网络策略。 |
| `EnableIndependentDataPort` | `REG_DWORD`，`0/1` | `1` 为会议媒体启用独立端口：音频 8803、屏幕共享 8802、视频 8801，便于 QoS/路由/防火墙按端口识别与隔离；`0` 沿用默认媒体端口行为。不直接增加带宽或降低 CPU，启用前需确认防火墙/代理/网络设备放行端口，否则可能影响音视频连接。 |

- Zoom 的上下行限制单位为 **Kbps（千比特每秒）**，与 OneDrive 固定限速的 **KB/s（千字节每秒）** 不同，两者不可直接换算为同一数值。
- 默认 `zoom-bandwidth` 预设设发送/接收各 1500 Kbps，属较低带宽档，适合严格限流演练；可用 `--set zoom.BandwidthLimitUp=2000` 等调整。网页端限制会覆盖本地限制，除非 `IgnoreBandwidthLimits=1`。
- 来源：[Zoom Mass-deploying with Group Policy Objects（KB0065466）](https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466)、[Zoom Bandwidth Control Settings](https://library.zoom.com/zh-tw/guan-li-yuan-zhuan-qu/network-management/quality-of-service-and-network-best-practices-explainer/bandwidth-control-settings)。

## 5. 预设配置档

| 配置档 | 应用 | 策略值 | 设计意图 |
|---|---|---|---|
| `edge-savings` | Edge | `SleepingTabsEnabled=1`、`SleepingTabsTimeout=900`、`BatterySaverModeAvailability=1` | 开启休眠并固定官方默认 15 分钟；电量低且用电池时启用能量节省。超时可用 `--edge-sleep-timeout` 覆盖。 |
| `chrome-low-background` | Chrome | `BackgroundModeEnabled=0`、`HardwareAccelerationModeEnabled=1`、`WindowOcclusionEnabled=1`、`HighEfficiencyModeEnabled=1`、`MemorySaverModeSavings=1` | 关闭后台模式、保留 GPU 加速、启用遮挡检测和 Memory Saver Balanced。挡位可用 `--chrome-memory-saver` 覆盖。 |
| `firefox-low-overhead` | Firefox | `HardwareAcceleration=true`、`DisableLaunchOnLogin=true`、`DisableTelemetry=true`、`DisableRemoteImprovements=true`、`NetworkPrediction=false` | 减少登录自启、遥测和后台上报/推测 DNS；保留硬件加速。各项有版本门槛，详见 4.3。 |
| `vscode-managed` | VS Code | `UpdateMode=manual`、`TelemetryLevel=off` | 更新检查改为手动，关闭产品遥测。 |
| `onedrive-auto` | OneDrive | `EnableAutomaticUploadBandwidthManagement=1`、`PreventNetworkTrafficPreUserSignIn=1`（HKLM） | 官方优先推荐的自动上传带宽管理 + 登录前无同步流量。 |
| `onedrive-percent` | OneDrive | `AutomaticUploadBandwidthPercentage=70`、`PreventNetworkTrafficPreUserSignIn=1`（HKLM） | 上传最多占可用上行 70%。 |
| `onedrive-fixed` | OneDrive | `UploadBandwidthLimit=1024`、`DownloadBandwidthLimit=1024`（HKCU）、`PreventNetworkTrafficPreUserSignIn=1`（HKLM） | 上传/下载各约 1 MiB/s 的严格限流。 |
| `zoom-bandwidth` | Zoom | `BandwidthLimitUp=1500`、`BandwidthLimitDown=1500` | 严格限制会议媒体上下行各 1500 Kbps。 |
| `zoom-qos` | Zoom | `EnableIndependentDataPort=1` | 独立媒体端口便于 QoS/网络隔离。 |

`winperf policy profiles` 列出配置档；`--app edge` / `--app chrome` 等不带 `--profile`/`--set`/便捷参数时使用该应用默认档。任意配置档项可由便捷参数或 `--set` 覆盖。

## 6. CLI 参考

### 6.1 子命令与全部选项

```text
winperf policy list [--app <id|all>] [--json <文件>]
winperf policy profiles [--app <id|all>] [--json <文件>]
winperf policy show [--app <id|all>] [--simulate-registry <文件>] [--sandbox-registry <子键>] [--firefox-dir <目录>] [--json <文件>]
winperf policy apply [--profile <id>]... [--app <id>] [--set <app.Policy=value>]...
                     [--edge-sleep-timeout <时间>] [--chrome-memory-saver <档位>]
                     [--scope user|machine] [--mode mandatory|recommended]
                     [--apply | --dry-run] [--backup-dir <目录>] [--firefox-dir <目录>]
                     [--simulate-registry <文件> | --sandbox-registry <子键>] [--json <文件>]
winperf policy rollback --backup <备份目录|manifest.json> [--apply | --dry-run] [--json <文件>]
winperf policy demo [--app <id|all>] [--workdir <目录>]
```

| 子命令/选项 | 取值 | 详细作用 |
|---|---|---|
| `policy list` | `--app <id\|all>`、`--json <文件>` | 只读列出支持的策略与预设；每个策略包含功能详解、每个取值的具体含义、边界与代价、官方链接。`--json` 保存结构化版本（`behavior`、`caveats`、`valueDetails` 等）。 |
| `policy profiles` | `--app <id\|all>`、`--json <文件>` | 只读列出每个预设的 id、应用、设计意图、完整策略值列表。 |
| `policy show` | `--app`、`--simulate-registry`、`--sandbox-registry`、`--firefox-dir`、`--json` | 只读查看安装检测与当前策略值。注册表值旁会标注可读含义（如 `1 (0x1) [开启]`、`900 (0x384) [15 分钟，官方默认]`、`2 (0x2) [Maximum / 最大节省]`）。 |
| `policy apply --profile <id>` | 可重复 | 选择一个或多个预设。与 `--app` 同用时，配置档必须属于该应用。 |
| `policy apply --app <id>` | edge/chrome/firefox/vscode/onedrive/zoom | 作为过滤条件限制其它选择参数的应用；在没有 `--profile`/`--set` 时加载该应用默认档；与 `--edge-sleep-timeout`/`--chrome-memory-saver` 同用时会先加载默认档再覆盖。 |
| `policy apply --set <app.Policy=value>` | 可重复 | 逐项设置任意支持的策略，可删除（`unset`）、可用可读枚举值/带单位时间。它始终最后处理，因此覆盖配置档与便捷参数。 |
| `--edge-sleep-timeout <时间>` | 仅 Edge | 设置 `edge.SleepingTabsTimeout`。接受官方 9 档的整数秒或 `30s/5m/15m/30m/1h/2h/3h/6h/12h`（以及 `30sec`、`30min`、`1小时` 等单位，大小写不敏感）。**单独使用时只写超时策略，不自动写 `SleepingTabsEnabled=1`**；要和启用开关一起配置，用 `--app edge`（默认档包含它）或 `--profile edge-savings`。同一命令重复给出时取最后一个；会被后面的 `--set` 覆盖。 |
| `--chrome-memory-saver <档位>` | 仅 Chrome | `moderate`→启用+`MemorySaverModeSavings=0`；`balanced`→启用+`1`；`maximum`→启用+`2`；`on`/`enable`/`enabled`→只写 `HighEfficiencyModeEnabled=1` 保留已有挡位；`off`/`disable`/`disabled`→`HighEfficiencyModeEnabled=0` 并删除挡位值；`user`/`default`/`auto`/`unset`→两项都删除恢复用户控制。名称大小写不敏感，`medium`、`2` 等不明确名称会被拒绝。单独使用即可生效；配 `--app chrome` 会叠加默认档；后面的 `--set` 可再覆盖其中单项。 |
| `--scope <user\|machine>` | 默认 `user` | 注册表策略范围。`user` 写 HKCU、`machine` 写 HKLM（通常需管理员）。OneDrive 固定 HKCU/HKLM 的策略若显式 scope 冲突会报错；Firefox 文件策略忽略并警告。模拟后端仍按目标 hive 名称记录。 |
| `--mode <mandatory\|recommended>` | 默认 `mandatory` | `mandatory` 写强制路径；`recommended` 写 `Recommended` 子路径，仅限支持 Recommended 的策略：Edge 三项、Chrome `BackgroundModeEnabled`、Zoom 四项。不支持者（Chrome 其余四项、VS Code、OneDrive、Firefox）直接报错；Firefox 文件策略忽略并警告。 |
| `--apply` | 标志 | 真正写入并逐项读回验证；先创建备份，失败自动回滚。 |
| `--dry-run` | 标志 | 显式只预览（默认）；与 `--apply` 互斥。预览显示每项当前值、将写入值及中文含义，不创建备份/模拟文件。 |
| `--backup-dir <目录>` | 路径 | 备份目录，必须不存在或为空；默认 `%LOCALAPPDATA%\WindowsPerfAdjuster\policy-backups\<时间戳>`。 |
| `--firefox-dir <目录>` | 路径 | 指定 Firefox 安装目录（含 `firefox.exe`）；写入其下 `distribution\policies.json`。不指定则自动探测。 |
| `--simulate-registry <文件>` | JSON 文件 | 仅测试/演示：注册表读写完全路由到 JSON 模拟后端，可模拟 HKLM 而无需管理员；与 `--sandbox-registry` 互斥。 |
| `--sandbox-registry <子键>` | 以 `Software\WindowsPerfAdjuster\` 开头 | 仅测试/演示：改写 `HKCU\<子键>\<官方策略路径>`，不写真实策略路径。 |
| `--json <文件>` | 路径 | 写出计划/结果 JSON。apply 的 `actions[].value` 始终是规范原始值/JSON 表示，便于机器校验；输出终端另行显示中文含义。 |
| `policy rollback` | `--backup`、`--apply`/`--dry-run`、`--json` | 从 `manifest.json` 恢复原注册表类型/字节与 Firefox 原文件；默认预览，`--apply` 才恢复。模拟后端从 manifest 自动识别，不会误写真实注册表。 |
| `policy demo` | `--app <id\|all>`、`--workdir` | 在 JSON 模拟注册表 + 临时 Firefox 目录上自动执行应用→只读查看→回滚，不触碰真实策略。 |

### 6.2 选择与覆盖优先级

当同一命令混合多个来源时，本工具按固定顺序处理，后处理的来源覆盖前面同名策略：

1. 所有 `--profile`（按出现顺序，后者覆盖前者；默认档由 `--app` 在无选择参数时加入）；
2. 便捷参数 `--edge-sleep-timeout` / `--chrome-memory-saver`（每个只保留本命令最后一次给出的值）；
3. 所有 `--set`（按出现顺序，最后的同名项生效）。

因此 `--app chrome --chrome-memory-saver maximum --set chrome.MemorySaverModeSavings=0` 的最终结果是启用 Memory Saver、挡位 Moderate(0)；`--edge-sleep-timeout 5m --set edge.SleepingTabsTimeout=1h` 最终写入 3600 秒。`--chrome-memory-saver` 与 `--edge-sleep-timeout` 只能用于各自的应用，给 `--app` 指定了不匹配应用会直接报错且不写入。

### 6.3 示例

```powershell
# 0) 先看每个参数是做什么的：尤其推荐先读 Firefox 与 Chrome 的详解
.\build\winperf.exe policy list --app firefox
.\build\winperf.exe policy list --app chrome

# 1) 无风险安全演示：模拟注册表 + 临时 Firefox 目录，自动完成应用→读回→回滚
.\build\winperf.exe policy demo
.\build\winperf.exe policy demo --app edge --workdir .\policy-demo
.\build\winperf.exe policy demo --app chrome --workdir .\policy-demo

# 2) Edge：默认档把后台空闲超时设为 15 分钟(900 秒)，启用休眠和电池能量节省（推荐路径）
.\build\winperf.exe policy apply --app edge --mode recommended
.\build\winperf.exe policy apply --app edge --mode recommended --apply

# Edge：休眠开关保持开启，把后台空闲超时改为 5 分钟；用推荐模式写 HKCU
.\build\winperf.exe policy apply --profile edge-savings --edge-sleep-timeout 5m --scope user --mode recommended --apply
# 或直接调策略值（30s/5m/15m/30m/1h/2h/3h/6h/12h 或官方秒数）
.\build\winperf.exe policy apply --app edge --set edge.SleepingTabsTimeout=1800 --scope machine --apply
# 只调超时、不碰开关（适用于你已通过用户设置或先前策略启用 Sleeping Tabs 的情况）
.\build\winperf.exe policy apply --edge-sleep-timeout 30m --mode recommended --apply

# 3) Chrome：默认档启用 Memory Saver Balanced(1)，同时关闭后台模式、保留硬件加速、启用遮挡检测
.\build\winperf.exe policy apply --app chrome --scope user --apply
# 改为最大节省 Maximum(2)：同时确保 HighEfficiencyModeEnabled=1 与 MemorySaverModeSavings=2
.\build\winperf.exe policy apply --app chrome --chrome-memory-saver maximum --scope user --apply
# 改为中度节省 Moderate(0)
.\build\winperf.exe policy apply --profile chrome-low-background --chrome-memory-saver moderate --scope user --apply
# 关闭 Memory Saver 并清除挡位策略；或移除两项恢复 Chrome 设置控制
.\build\winperf.exe policy apply --profile chrome-low-background --chrome-memory-saver off --scope user --apply
.\build\winperf.exe policy apply --profile chrome-low-background --chrome-memory-saver user --scope user --apply
# 仅想通过通用 --set 调整：可写可读名称或数值，记得先确保 Memory Saver 已启用
.\build\winperf.exe policy apply --set chrome.HighEfficiencyModeEnabled=1 --set chrome.MemorySaverModeSavings=maximum --scope user --apply

# 4) Chrome：写 HKLM 强制策略（需要管理员）；关闭硬件加速仅用于排障
.\build\winperf.exe policy apply --profile chrome-low-background --scope machine --apply
.\build\winperf.exe policy apply --profile chrome-low-background --set chrome.HardwareAccelerationModeEnabled=0 --scope user --apply

# 5) Firefox：合并写入安装目录下的 distribution\policies.json；建议只覆盖你真正理解的项
.\build\winperf.exe policy apply --profile firefox-low-overhead --firefox-dir "C:\Program Files\Mozilla Firefox" --apply
# 仅停止遥测；只删除这个值（或直接恢复备份）
.\build\winperf.exe policy apply --set firefox.DisableTelemetry=true --firefox-dir "C:\Program Files\Mozilla Firefox" --apply
.\build\winperf.exe policy apply --set firefox.DisableTelemetry=unset --firefox-dir "C:\Program Files\Mozilla Firefox" --apply

# 6) VS Code / OneDrive / Zoom 的可调参数
.\build\winperf.exe policy apply --profile vscode-managed --set vscode.UpdateMode=start --scope user --apply
.\build\winperf.exe policy apply --profile onedrive-auto --apply
.\build\winperf.exe policy apply --profile onedrive-percent --set onedrive.AutomaticUploadBandwidthPercentage=40 --apply
.\build\winperf.exe policy apply --profile onedrive-fixed --set onedrive.UploadBandwidthLimit=2048 --set onedrive.DownloadBandwidthLimit=4096 --apply
.\build\winperf.exe policy apply --profile onedrive-auto --set onedrive.UploadBandwidthLimit=unset --set onedrive.AutomaticUploadBandwidthPercentage=unset --apply
.\build\winperf.exe policy apply --profile zoom-bandwidth --set zoom.BandwidthLimitUp=2000 --set zoom.BandwidthLimitDown=2000 --apply
.\build\winperf.exe policy apply --profile zoom-qos --apply

# 7) 回滚（先预览，再执行）
.\build\winperf.exe policy rollback --backup <备份目录>
.\build\winperf.exe policy rollback --backup <备份目录> --apply
```

## 7. 三种注册表后端、备份与回滚

| 模式 | 选项 | 行为 | 用途 |
|---|---|---|---|
| 真实策略 | 默认 | 读写 `HKLM`/`HKCU` 下官方策略路径 | 实际部署；`--apply` 必须显式给出；HKLM 通常需要管理员权限 |
| 沙箱键 | `--sandbox-registry <子键>` | 改用 `HKCU\<子键>\<官方路径>`，不写真实策略路径；子键必须以 `Software\WindowsPerfAdjuster\` 开头 | 在真实注册表上做可回滚演练（不需要管理员） |
| 模拟文件 | `--simulate-registry <json文件>` | 注册表读写完全路由到 JSON 文件，可模拟 HKLM 而无需权限；与沙箱键互斥 | 安全演示、CI、自动化验证 |

- 不带 `--apply` 时，`policy apply` 永远只做 **DRY-RUN**：显示目标、当前值和计划，不写注册表、不写文件、不创建备份。
- 加 `--apply` 时，先创建备份目录与 `manifest.json`（记录存在性、原注册表类型/原始字节、Firefox 原文件字节），再写入并逐项读回验证；任何一步失败都会尝试按清单自动回滚。
- `policy rollback --backup <备份目录> --apply` 可恢复旧值/旧类型/原文件；原本不存在的值/文件会被删除。一次性回滚不会猜测或触碰清单之外的策略。

## 8. 如何确认策略真的生效

本工具只能验证“官方策略值已按正确类型写入正确位置”；应用是否采纳及实际性能效果由应用确认。

- **Edge**：打开 `edge://policy`，确认 `SleepingTabsEnabled`、`SleepingTabsTimeout`、`BatterySaverModeAvailability` 的值、来源、是否被覆盖；重启 Edge 或等待动态策略刷新。推荐模式下用户本地设置可能优先，需同时检查用户设置（如睡眠标签页开关与超时）。
- **Chrome**：打开 `chrome://policy`，确认 `HighEfficiencyModeEnabled` 与 `MemorySaverModeSavings`（或其它策略）及来源；必要时重启 Chrome。在 `chrome://settings/performance` 可观察 Memory Saver 开关/挡位和后台标签页丢弃表现。实际何时丢弃标签页不是固定秒数，需以浏览器行为和内存指标为准。
- **Firefox**：重启后打开 `about:policies`，确认策略状态为有效/已启用；若出现 JSON 语法错误 Firefox 会忽略，可用 `winperf policy show --app firefox` 或 JSON 解析器检查。若版本太旧（如 `DisableLaunchOnLogin` 需 Firefox 155+ 且 ESR 暂不支持），该策略可能显示未知/不生效。
- **VS Code**：使用 `Developer: Policy Diagnostics` 或 Window Log 检查策略读取；用 `winperf policy show --app vscode` 核对写入值。TelemetryLevel 不影响扩展自行发送的遥测。
- **OneDrive**：重启 `OneDrive.exe`；在 OneDrive 设置/同步状态观察上传/下载限速；策略覆盖用户设置。登录前流量只能通过登录前的网络活动核对。
- **Zoom**：重启 Zoom 客户端；本地带宽限制可能被网页端策略覆盖，必要时设 `IgnoreBandwidthLimits=1` 并在 Zoom 设置/管理端验证。独立媒体端口需防火墙/网络设备放行并在抓包/连接信息中确认。

本仓库的自动化策略回归（`scripts/verify-policies.ps1`）使用模拟注册表/临时 Firefox 文件验证值、类型、路径、推荐模式、冲突、读回与回滚，不写入真实浏览器策略；“写入后是否被应用采纳”应在目标机器按上述页面确认。

## 9. 安全与不纳入范围

- 真实写入仅在显式 `--apply` 时发生，默认 DRY-RUN。每次真实写入先备份，失败自动回滚，并支持手动 `rollback`。
- 修改真实策略需要 HKCU 写入权限、管理员对 HKLM 权限或向 Firefox 安装目录写入的权限；受保护进程、安全软件或权限不足导致失败时会报错并回滚。
- 本工具不会修改应用可执行文件、`app.asar`、用户私有配置、内存/注入，不使用 Chrome flags、不写 IFEO、不关闭 OneDrive/Zoom 服务。Firefox 的 `distribution\policies.json` 是 Mozilla 官方企业策略文件，不是私有配置。

以下应用/做法不纳入，因为研究报告未确认存在稳定、版本化的官方 Windows 性能策略：

- **Slack**：未确认官方 Windows GPO 性能参数，不修改 `app.asar` 或私有 settings。
- **Adobe Creative Cloud**：未确认统一的公开 CPU/内存上限 GPO；停止 Core/Update/Notification 服务可能破坏许可、同步与更新。
- **Microsoft Teams**：经典版与新版策略差异大，缺少统一稳定的每进程 CPU/内存策略；不把 Appx 启动任务存储细节当作 Teams 策略。
- **Microsoft 365 / Office**：除用户级 PowerPoint 硬件加速设置外，未确认跨应用现代统一 GPO 性能键。
- **Steam / Epic / Riot 与游戏**：帧率、画质、下载限速由游戏/启动器自行定义，无统一 Windows GPO；社区启动参数不纳入。
- **Chrome flags / 隐藏命令行开关 / 逆向注册表值**：不是受支持的类别 A 接口，Chrome 官方提醒 flags 可能无预警移除。

## 10. 参考来源（核对日期：2026-12-28）

- Microsoft Edge：[SleepingTabsEnabled](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled)、[SleepingTabsTimeout](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabstimeout)、[BatterySaverModeAvailability](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/batterysavermodeavailability)、[EfficiencyMode（已弃用）](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/efficiencymode)。
- Google Chrome / Chromium：[Chrome Enterprise 策略列表](https://chromeenterprise.google/policies/)、[Chrome 帮助：自定义 Chrome 性能](https://support.google.com/chrome/answer/12929150?hl=zh-Hans)、Chromium 官方策略目录 `components/policy/resources/templates/policy_definitions/Miscellaneous` 下对应 YAML，重点为 [HighEfficiencyModeEnabled.yaml](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/components/policy/resources/templates/policy_definitions/Miscellaneous/HighEfficiencyModeEnabled.yaml) 与 [MemorySaverModeSavings.yaml](https://chromium.googlesource.com/chromium/src/+/refs/heads/main/components/policy/resources/templates/policy_definitions/Miscellaneous/MemorySaverModeSavings.yaml)。
- Mozilla Firefox：[Firefox 管理员策略参考](https://firefox-admin-docs.mozilla.org/reference/policies/)、[policy-templates](https://mozilla.github.io/policy-templates/)、[policies.json 配置指南](https://firefox-admin-docs.mozilla.org/guides/policies-configuration/) 及 4.3 各策略官方页面。
- Visual Studio Code：[Enterprise policies](https://code.visualstudio.com/docs/enterprise/policies)、[policyData.jsonc](https://github.com/microsoft/vscode/blob/main/build/lib/policies/policyData.jsonc)。
- Microsoft OneDrive：[Use OneDrive policies to control sync settings](https://learn.microsoft.com/en-us/sharepoint/use-group-policy)、[Network utilization planning](https://learn.microsoft.com/en-us/sharepoint/network-utilization-planning)。
- Zoom：[Mass-deploying with Group Policy Objects（KB0065466）](https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466)、Zoom 官方 ADMX/注册表模板 `Zoom_7.3.0.zip`、[Bandwidth Control Settings](https://library.zoom.com/zh-tw/guan-li-yuan-zhuan-qu/network-management/quality-of-service-and-network-best-practices-explainer/bandwidth-control-settings)。
