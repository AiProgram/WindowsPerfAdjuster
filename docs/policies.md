# 类别 A 厂商策略支持说明

本文档详细说明 `winperf policy` 支持的官方厂商策略、预设配置档、CLI 选项、备份与回滚机制，以及各类策略的适用边界。

这些机制对应研究报告中的**类别 A**：策略由 Edge、Chrome、Firefox、VS Code、OneDrive 或 Zoom 自己解释并执行；本工具只写入官方文档规定的注册表位置或 `policies.json`，不修改应用的私有配置、可执行文件或内存。

> 类别 A 也不是“必然提速”的承诺。浏览器休眠标签页、能量节省、OneDrive 限速等都有各自适用的场景；请结合实际指标和厂商策略页面验证。

## 支持的应用

| 应用 | 下发方式 | 策略位置 | 当前支持 |
|---|---|---|---|
| Microsoft Edge | Windows 注册表策略 | `HKLM` 或 `HKCU` 下的 `SOFTWARE\Policies\Microsoft\Edge`；推荐策略加 `\Recommended` | `SleepingTabsEnabled`、`BatterySaverModeAvailability` |
| Google Chrome | Windows 注册表策略 | `HKLM` 或 `HKCU` 下的 `SOFTWARE\Policies\Google\Chrome`；推荐策略加 `\Recommended` | `BackgroundModeEnabled`、`HardwareAccelerationModeEnabled`、`WindowOcclusionEnabled` |
| Mozilla Firefox | 官方企业策略文件 | `<firefox.exe 目录>\distribution\policies.json` | `HardwareAcceleration`、`DisableLaunchOnLogin`、`DisableTelemetry`、`DisableRemoteImprovements`、`NetworkPrediction` |
| Visual Studio Code | Windows 注册表策略（ADMX） | `HKLM` 或 `HKCU` 下的 `Software\Policies\Microsoft\VSCode` | `UpdateMode`、`TelemetryLevel` |
| Microsoft OneDrive 同步客户端 | Windows 注册表策略（OneDrive.admx） | `HKLM\SOFTWARE\Policies\Microsoft\OneDrive`（计算机策略）或 `HKCU\SOFTWARE\Policies\Microsoft\OneDrive`（用户固定限速） | `EnableAutomaticUploadBandwidthManagement`、`AutomaticUploadBandwidthPercentage`、`UploadBandwidthLimit`、`DownloadBandwidthLimit`、`PreventNetworkTrafficPreUserSignIn` |
| Zoom Workplace | Windows 注册表策略（Zoom ADMX） | `HKLM` 或 `HKCU` 下的 `Software\Policies\Zoom\Zoom Meetings\Meetings`；推荐策略使用 `...\Zoom Meetings\Recommended\Meetings` | `BandwidthLimitUp`、`BandwidthLimitDown`、`IgnoreBandwidthLimits`、`EnableIndependentDataPort` |

## 策略明细

### Microsoft Edge

| 策略 | 类型 | 取值 | 版本 | 推荐模式 | 说明 |
|---|---|---|---|---|---|
| `SleepingTabsEnabled` | `REG_DWORD` | `0` 或 `1` | Edge Windows ≥ 88 | 支持 | 允许 Edge 自动休眠后台标签页，以降低后台 CPU/内存占用；推荐 `1`。 |
| `BatterySaverModeAvailability` | `REG_DWORD` | `0`=关闭；`1`=拔出电源且电量低时启用；`2`=已弃用（等同 `1`） | Edge Windows ≥ 160 | 支持 | 配置能量节省（原效率模式）何时激活；策略只在带电池且未接电源的设备上生效。推荐 `1`。 |

- 目标路径：强制模式为 `SOFTWARE\Policies\Microsoft\Edge`，推荐模式为 `SOFTWARE\Policies\Microsoft\Edge\Recommended`；默认写入 `HKCU`，可用 `--scope machine` 写入 `HKLM`。
- `EfficiencyMode`、`EfficiencyModeEnabled`、`EfficiencyModeOnPowerEnabled` 已被 Microsoft 标记为弃用，并由 `BatterySaverModeAvailability` 取代；本工具**不提供**这些旧策略，以免把已弃用键当作长期可靠配置。
- 在 `edge://policy` 中可确认最终生效值。Edge 重启或动态策略刷新后生效（`SleepingTabsEnabled` 与 `BatterySaverModeAvailability` 均支持动态刷新）。
- 来源：[SleepingTabsEnabled](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled)、[BatterySaverModeAvailability](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/batterysavermodeavailability)、[EfficiencyMode（弃用说明）](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/efficiencymode)。

### Google Chrome

| 策略 | 类型 | 取值 | 版本 | 推荐模式 | 说明 |
|---|---|---|---|---|---|
| `BackgroundModeEnabled` | `REG_DWORD` | `0` 或 `1` | Chrome Windows ≥ 19 | 支持 | `0`：关闭最后一个窗口后不保留后台 Chrome 进程，也不在登录时启动后台模式。推荐 `0`。 |
| `HardwareAccelerationModeEnabled` | `REG_DWORD` | `0` 或 `1` | Chrome Windows ≥ 46 | 不支持 | `0` 禁用图形加速，可能把负载转移到 CPU；通常不建议为性能关闭，仅供排障/兼容性选择。 |
| `WindowOcclusionEnabled` | `REG_DWORD` | `0` 或 `1` | Chrome Windows ≥ 90 | 不支持 | 开启窗口遮挡检测后，窗口被遮挡时暂停绘制以降低 CPU/功耗。推荐 `1`。 |

- 目标路径：强制模式为 `SOFTWARE\Policies\Google\Chrome`，推荐模式为 `SOFTWARE\Policies\Google\Chrome\Recommended`；默认写入 `HKCU`，可用 `--scope machine` 写入 `HKLM`。
- 因为 `HardwareAccelerationModeEnabled` 与 `WindowOcclusionEnabled` 不支持 Recommended，`--mode recommended` 不能用于包含它们的配置档；工具会直接报错。
- 在 `chrome://policy` 中确认生效值。不会使用 `chrome://flags` 或未公开命令行开关。
- 来源：[Chrome Enterprise 策略列表](https://chromeenterprise.google/policies/)、Chromium 官方策略定义（`BackgroundModeEnabled.yaml`、`HardwareAccelerationModeEnabled.yaml`、`WindowOcclusionEnabled.yaml`）。

### Mozilla Firefox

策略写入 `<firefox.exe 目录>\distribution\policies.json` 的 `policies` 对象；已有文件中的未知键和顶层字段会被保留。

| 策略 | 类型 | 说明 |
|---|---|---|
| `HardwareAcceleration` | JSON boolean | `false` 禁用硬件加速且用户无法重新开启；可能增加 CPU 使用，按需设置。 |
| `DisableLaunchOnLogin` | JSON boolean | `true` 禁止登录时自动启动 Firefox。 |
| `DisableTelemetry` | JSON boolean | `true` 禁止遥测上传。 |
| `DisableRemoteImprovements` | JSON boolean | `true` 阻止更新之间远程启用性能、稳定性或功能变化。 |
| `NetworkPrediction` | JSON boolean | `false` 关闭 DNS 预取/网络预测，减少后台网络活动（可能略增首次访问延迟）。 |

- 安装目录自动探测顺序：注册表 `HKLM`/`HKCU` 下 `SOFTWARE\Mozilla\Mozilla Firefox`（包括 `WOW6432Node`）的 `CurrentVersion` 与 `Main\Install Directory` / `Main\PathToExe`，再到常见的 Program Files/LocalAppData 路径；也可用 `--firefox-dir` 显式指定。
- 默认配置档 `firefox-low-overhead` 保留 `HardwareAcceleration=true`，只关闭后台/网络开销项；如需禁用硬件加速，用 `--set firefox.HardwareAcceleration=false`。
- 修改需要写入 Firefox 安装目录（Program Files 下通常需要管理员权限）；重启 Firefox 后生效，可在 `about:policies` 中确认。
- 来源：[Firefox 企业策略参考](https://firefox-admin-docs.mozilla.org/reference/policies/)、[Mozilla policy-templates](https://mozilla.github.io/policy-templates/)。

### Visual Studio Code

| 策略 | 类型 | 取值 | 版本 | 说明 |
|---|---|---|---|---|
| `UpdateMode` | `REG_SZ` | `none`、`manual`、`start`、`default` | VS Code ≥ 1.67 | 控制自动更新检查。`manual` 仅手动检查；`start` 仅启动时检查；`none` 禁用更新；`default` 自动检查。 |
| `TelemetryLevel` | `REG_SZ` | `all`、`error`、`crash`、`off` | VS Code ≥ 1.99 | 控制 VS Code 产品遥测；不影响扩展自行发送的遥测。 |

- 目标路径：`HKLM` 或 `HKCU` 下的 `Software\Policies\Microsoft\VSCode`；值为字符串（REG_SZ）。默认写入 `HKCU`，可用 `--scope machine` 写入 `HKLM`。
- 策略覆盖默认、用户和工作区设置；企业环境中应把更新节奏交给受控流程，而不是把 `UpdateMode` 当作 CPU/内存上限。
- 策略语法或值错误不会生效，可在 VS Code 的 Window Log 中查看错误；可用 `winperf policy show --app vscode` 读回工具写入的值。
- 来源：[VS Code Enterprise policies](https://code.visualstudio.com/docs/enterprise/policies)、[VS Code policyData.jsonc](https://github.com/microsoft/vscode/blob/main/build/lib/policies/policyData.jsonc)。

### Microsoft OneDrive

| 策略 | 类型 | 取值 | 配置单元 | 说明 |
|---|---|---|---|---|
| `EnableAutomaticUploadBandwidthManagement` | `REG_DWORD` | `0` 或 `1` | `HKLM` | 启用自动上传带宽管理（Adjust automatically）；会覆盖百分比/固定上传限制。官方推荐优先使用。 |
| `AutomaticUploadBandwidthPercentage` | `REG_DWORD` | 整数 10-99 | `HKLM` | 上传限制为可用吞吐的百分比；与自动管理冲突。 |
| `UploadBandwidthLimit` | `REG_DWORD` | 整数 50-100000（KB/s） | `HKCU` | 固定上传上限；官方文档说明输入值低于 50 时实际按 50 KB/s 生效，因此本工具要求至少 50。 |
| `DownloadBandwidthLimit` | `REG_DWORD` | 整数 50-100000（KB/s） | `HKCU` | 固定下载上限；官方不推荐长期启用。 |
| `PreventNetworkTrafficPreUserSignIn` | `REG_DWORD` | `0` 或 `1` | `HKLM` | 登录前不产生同步网络流量。 |

路径均为 `SOFTWARE\Policies\Microsoft\OneDrive`（按官方文档示例分别位于 `HKLM` 或 `HKCU`）。

- 冲突处理：官方明确要求不要同时启用自动上传带宽管理与百分比/固定上传限制；本工具在计划阶段就会检测当前注册表值和本次变更，若应用后会冲突则报错，不写入。可在同一命令中用 `--set onedrive.UploadBandwidthLimit=unset`、`--set onedrive.AutomaticUploadBandwidthPercentage=unset` 或 `--set onedrive.EnableAutomaticUploadBandwidthManagement=0` 解决。
- 修改后需重启 `OneDrive.exe` 才生效。固定限速是**网络吞吐**限制，不是 CPU 配额；自动管理官方推荐优先于固定限速。
- `--scope` 会受策略所在单元约束：固定上下行限制只接受 `user`/默认，自动管理和登录前流量只接受 `machine`/默认。`--simulate-registry` 可以在无需管理员权限的情况下模拟写入 HKLM，但显式 `--scope` 冲突仍会报错。
- 来源：[IT Admins - Use OneDrive policies to control sync settings](https://learn.microsoft.com/en-us/sharepoint/use-group-policy)。

### Zoom Workplace

位置以官方 Zoom ADMX/注册表模板 7.3.0 为准：强制模式为 `Software\Policies\Zoom\Zoom Meetings\Meetings`，推荐模式为 `Software\Policies\Zoom\Zoom Meetings\Recommended\Meetings`；Zoom 帮助页面的 “General/Meetings” 分类列与 ADMX 实际键路径存在差异，本工具以 ADMX 和 `.reg` 模板为准。

| 策略 | 类型 | 取值 | 推荐模式 | 说明 |
|---|---|---|---|---|
| `BandwidthLimitUp` | `REG_SZ` | 整数字符串，单位 Kbps；Zoom 文档说明低于 800 会按 800 Kbps 处理；本工具要求 800-100000 | 支持 | 最大发送带宽。 |
| `BandwidthLimitDown` | `REG_SZ` | 同上，800-100000 Kbps | 支持 | 最大接收带宽。 |
| `IgnoreBandwidthLimits` | `REG_DWORD` | `0` 或 `1` | 支持 | 忽略 Zoom 网页门户按 IP 范围下发的带宽限制（例外场景）。 |
| `EnableIndependentDataPort` | `REG_DWORD` | `0` 或 `1` | 支持 | 使用独立媒体端口：音频 8803、屏幕共享 8802、视频 8801，便于 QoS/网络隔离。 |

- 网页端设置的带宽限制会覆盖本地 MSI/GPO/注册表限制，除非 `IgnoreBandwidthLimits=1`。默认配置档 `zoom-bandwidth` 设发送/接收各 1500 Kbps，可用 `--set zoom.BandwidthLimitUp=...` 覆盖。
- 带宽限制会降低画质/帧率，不等同于 CPU 性能优化；不建议在未评估网络条件时全局启用过低限速。
- 来源：[Zoom Mass-deploying with Group Policy Objects (KB0065466)](https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466)、[Zoom Bandwidth Control Settings](https://library.zoom.com/zh-tw/guan-li-yuan-zhuan-qu/network-management/quality-of-service-and-network-best-practices-explainer/bandwidth-control-settings)。

## 预设配置档

| 配置档 | 应用 | 策略值 |
|---|---|---|
| `edge-savings` | Edge | `SleepingTabsEnabled=1`、`BatterySaverModeAvailability=1` |
| `chrome-low-background` | Chrome | `BackgroundModeEnabled=0`、`HardwareAccelerationModeEnabled=1`、`WindowOcclusionEnabled=1` |
| `firefox-low-overhead` | Firefox | `HardwareAcceleration=true`、`DisableLaunchOnLogin=true`、`DisableTelemetry=true`、`DisableRemoteImprovements=true`、`NetworkPrediction=false` |
| `vscode-managed` | VS Code | `UpdateMode=manual`、`TelemetryLevel=off` |
| `onedrive-auto` | OneDrive | `EnableAutomaticUploadBandwidthManagement=1`、`PreventNetworkTrafficPreUserSignIn=1`（HKLM） |
| `onedrive-percent` | OneDrive | `AutomaticUploadBandwidthPercentage=70`、`PreventNetworkTrafficPreUserSignIn=1`（HKLM） |
| `onedrive-fixed` | OneDrive | `UploadBandwidthLimit=1024`、`DownloadBandwidthLimit=1024`（HKCU）、`PreventNetworkTrafficPreUserSignIn=1`（HKLM） |
| `zoom-bandwidth` | Zoom | `BandwidthLimitUp=1500`、`BandwidthLimitDown=1500` |
| `zoom-qos` | Zoom | `EnableIndependentDataPort=1` |

`winperf policy profiles` 可列出当前配置档；任意配置档值都可以用 `--set` 覆盖。

## 三种注册表后端

| 模式 | 选项 | 行为 | 用途 |
|---|---|---|---|
| 真实策略 | 默认 | 读写 `HKLM`/`HKCU` 下官方策略路径 | 实际部署；`--apply` 必须显式给出；`HKLM` 通常需要管理员权限 |
| 沙箱键 | `--sandbox-registry <子键>` | 改用 `HKCU\<子键>\<官方路径>`，不写真实策略路径；`<子键>` 必须以 `Software\WindowsPerfAdjuster\` 开头 | 在真实注册表上做可回滚演练（不需要管理员） |
| 模拟文件 | `--simulate-registry <json文件>` | 注册表读写完全路由到 JSON 文件，可模拟 `HKLM` 而无需权限；与 `--sandbox-registry` 互斥 | 安全演示、CI、自动化验证 |

- 不带 `--apply` 时，`policy apply` 永远只做 **DRY-RUN**：显示目标、当前值和备份计划，不写注册表、不写文件、不创建备份。
- 加 `--apply` 时，先创建备份目录和 `manifest.json`，再写入并逐项读回验证；任何一步失败都会尝试自动回滚。
- 回滚命令：`winperf policy rollback --backup <备份目录> --apply`。备份清单记录原始值类型和字节，可精确恢复；Firefox 文件按字节备份。
- `policy rollback` 的模拟后端由 manifest 中的 `registryBackend` 和 `simulateRegistry` 自动识别，不会误写真实注册表。

## CLI 参考

```text
winperf policy list [--app <id|all>] [--json <文件>]
winperf policy profiles [--app <id|all>] [--json <文件>]
winperf policy show [--app <id|all>] [--simulate-registry <文件>] [--sandbox-registry <子键>] [--firefox-dir <目录>] [--json <文件>]
winperf policy apply [--profile <id>]... [--set <app.Policy=value>]... [--app <id>]
                     [--scope user|machine] [--mode mandatory|recommended]
                     [--apply | --dry-run] [--backup-dir <目录>] [--firefox-dir <目录>]
                     [--simulate-registry <文件> | --sandbox-registry <子键>] [--json <文件>]
winperf policy rollback --backup <备份目录|manifest.json> [--apply | --dry-run] [--json <文件>]
winperf policy demo [--app <id|all>] [--workdir <目录>]
```

### apply 选项

| 选项 | 说明 |
|---|---|
| `--profile <id>` | 使用预设配置档，可重复；未指定 `--profile`/`--set` 但指定了 `--app` 时使用该应用默认配置档 |
| `--app <id>` | 限制/选择应用；`--set` 或 `--profile` 属于其它应用时直接报错 |
| `--set <app.Policy=value>` | 逐项设置任意支持的策略，可重复；后出现的值覆盖配置档中的同项；`value` 为 `unset` 表示删除 |
| `--scope user|machine` | 注册表策略范围；默认 `user`（HKCU）。`ByScope` 策略按此选择；OneDrive 固定 HKCU/HKLM 策略若显式 scope 冲突会报错；Firefox 文件策略忽略（提示警告）；模拟后端仍会为目标使用对应 hive 名称 |
| `--mode mandatory|recommended` | 强制或推荐策略；默认 `mandatory`。仅对明确支持 Recommended 的策略有效（Edge 两个策略、Chrome `BackgroundModeEnabled`、Zoom 四个策略）；不支持者会报错。Firefox 不受此选项影响 |
| `--apply` | 真正写入并读回验证；失败自动回滚 |
| `--dry-run` | 显式只预览（默认行为）；与 `--apply` 互斥 |
| `--backup-dir <目录>` | 备份目录；必须为空或不存在；默认 `%LOCALAPPDATA%\WindowsPerfAdjuster\policy-backups\<时间戳>` |
| `--firefox-dir <目录>` | Firefox 安装目录（其中包含 `firefox.exe`），写入其下 `distribution\policies.json` |
| `--simulate-registry <文件>` | JSON 模拟注册表后端（演示/测试） |
| `--sandbox-registry <子键>` | HKCU 沙箱前缀（真实注册表演示/测试） |
| `--json <文件>` | 写出计划/结果 JSON |

### 取值规则

- `REG_DWORD` 布尔策略接受 `0/1`，以及 `on/off`、`true/false`、`yes/no`（依策略而定）；`REG_DWORD` 数值策略接受十进制或 `0x` 十六进制。
- 枚举策略（如 VS Code `UpdateMode`、`TelemetryLevel`）不区分大小写，工具会以官方规范值写入。
- 所有策略都接受 `unset` 作为 `--set` 值，用于删除对应值；对 OneDrive 冲突，可在同一命令里删除旧限制。
- 策略值校验范围在 `winperf policy list --app <id>` 中列出。

### 示例

```powershell
# 只读查看所有支持的策略、位置与预设配置档
.\build\winperf.exe policy list

# 只读查看当前真实策略状态（可加 --json）
.\build\winperf.exe policy show --app edge

# 无风险安全演示：模拟注册表 + 临时 Firefox 目录；应用、读回、回滚全部自动完成
.\build\winperf.exe policy demo
.\build\winperf.exe policy demo --app edge --workdir .\policy-demo

# Edge：先看计划，再写入 HKCU 强制策略；使用推荐模式
.\build\winperf.exe policy apply --app edge --mode recommended
.\build\winperf.exe policy apply --profile edge-savings --scope user --mode recommended --apply

# Chrome：写入 HKLM 强制策略（需要管理员权限）
.\build\winperf.exe policy apply --profile chrome-low-background --scope machine --apply

# Chrome：覆盖单个值
.\build\winperf.exe policy apply --profile chrome-low-background --set chrome.HardwareAccelerationModeEnabled=0 --scope user --apply

# Firefox：合并写入安装目录下的 distribution\policies.json
.\build\winperf.exe policy apply --profile firefox-low-overhead --firefox-dir "C:\Program Files\Mozilla Firefox" --apply
.\build\winperf.exe policy apply --profile firefox-low-overhead --set firefox.HardwareAcceleration=false --firefox-dir "C:\Program Files\Mozilla Firefox" --apply

# VS Code：只改更新模式
.\build\winperf.exe policy apply --profile vscode-managed --set vscode.UpdateMode=start --scope user --apply

# OneDrive：自动上传管理（HKLM）；切换前先移除旧的固定/百分比限制
.\build\winperf.exe policy apply --profile onedrive-auto --apply
.\build\winperf.exe policy apply --profile onedrive-fixed --set onedrive.UploadBandwidthLimit=2048 --set onedrive.DownloadBandwidthLimit=4096 --apply
.\build\winperf.exe policy apply --profile onedrive-auto --set onedrive.UploadBandwidthLimit=unset --set onedrive.AutomaticUploadBandwidthPercentage=unset --apply

# Zoom：调整上下行限速（Kbps）
.\build\winperf.exe policy apply --profile zoom-bandwidth --set zoom.BandwidthLimitUp=2000 --set zoom.BandwidthLimitDown=2000 --apply

# 回滚（先预览，再执行）
.\build\winperf.exe policy rollback --backup <备份目录>
.\build\winperf.exe policy rollback --backup <备份目录> --apply
```

## 如何确认策略真的生效

本工具只能验证“官方策略值已按正确类型写入正确位置”；应用是否采纳以及实际性能效果，需要由应用自身确认：

- Edge：打开 `edge://policy`，确认策略名、值、来源和是否被用户设置覆盖；重启 Edge 或等待动态刷新。
- Chrome：打开 `chrome://policy`，确认值及策略来源；`HardwareAccelerationModeEnabled=0` 可能需要重启浏览器。
- Firefox：重启 Firefox 后打开 `about:policies`；如在 `distribution\policies.json` 中出现 JSON 语法错误，Firefox 会忽略策略，可用 `winperf policy show --app firefox` 或 JSON 解析器检查。
- VS Code：策略值错误时查看 Window Log；可用 `winperf policy show --app vscode` 核对注册表读回值。TelemetryLevel 不影响扩展自行发送的遥测。
- OneDrive：重启 `OneDrive.exe`；在 OneDrive 设置中查看上传/下载速率是否被锁定（策略覆盖用户设置）。
- Zoom：重启 Zoom 客户端；本地带宽限制可能被网页端策略覆盖，必要时设置 `IgnoreBandwidthLimits=1` 并在 Zoom 设置/管理端验证。

性能类策略的常见边界：

- `SleepingTabsEnabled=1` 只在标签页空闲/后台一段时间后起作用，不会给前台标签页限速。
- `BatterySaverModeAvailability` 只在带电池且拔出电源时生效；接入电源的台式机上看不到能量节省效果。
- 关闭 Chrome 硬件加速可能降低 GPU 使用但提高 CPU 使用，不是通用性能优化。
- OneDrive 限速只影响网络吞吐，不降低 CPU；固定限速官方只建议在严格限流场景使用。
- Zoom 限速会降低画质/帧率；它不是 CPU 优化。

## 安全与不纳入范围

- 真实写入只在显式 `--apply` 时发生；默认 DRY-RUN。每次写入前创建备份清单，失败自动回滚，并支持手动 `rollback`。
- 修改真实策略需要当前用户对 `HKCU` 或管理员对 `HKLM` 的写入权限；受保护进程/安全软件阻止时会失败并回滚。
- 本工具不会：修改应用可执行文件、安装目录中的非官方配置文件、`app.asar`、用户配置 JSON、memory/注入、使用 Chrome flags、写 IFEO、关闭 OneDrive/Zoom 服务。
- Firefox 例外说明：`distribution\policies.json` 是 Mozilla 官方企业策略文件，不是私有配置。

以下应用/做法不纳入，因为研究报告中未确认存在稳定、版本化的官方 Windows 性能策略：

- Slack：未确认官方 Windows GPO 性能参数，不修改 `app.asar` 或私有 JSON。
- Adobe Creative Cloud：未确认统一公开的 CPU/内存上限 GPO；停止 Core/Update/Interop 服务可能破坏许可、同步和更新。
- Microsoft Teams：经典版与新版策略差异大，缺少统一稳定的每进程 CPU/内存策略；不把 Appx 启动任务注册表存储细节当成 Teams 策略。
- Microsoft 365 / Office：除用户级 PowerPoint 硬件加速设置外，未确认跨应用的现代统一 GPO 性能键。
- Steam/Epic/Riot 与游戏：画质、帧率、下载限速等由各游戏/启动器定义，无统一 Windows GPO；社区启动参数不纳入。
- Chrome flags、隐藏命令行开关、逆向出的注册表值：不是受支持的类别 A 接口。

## 参考来源（核对日期：2026-12-23）

- Microsoft Edge：[SleepingTabsEnabled](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled)、[BatterySaverModeAvailability](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/batterysavermodeavailability)、[EfficiencyMode（已弃用）](https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/efficiencymode)。
- Google Chrome / Chromium：[Chrome Enterprise 策略列表](https://chromeenterprise.google/policies/)、Chromium `components/policy/resources/templates/policy_definitions/Miscellaneous` 下对应 YAML。
- Mozilla Firefox：[Firefox 企业策略参考](https://firefox-admin-docs.mozilla.org/reference/policies/)、[policy-templates](https://mozilla.github.io/policy-templates/)、[policies.json 配置指南](https://firefox-admin-docs.mozilla.org/guides/policies-configuration)。
- Visual Studio Code：[Enterprise policies](https://code.visualstudio.com/docs/enterprise/policies)、[policyData.jsonc](https://github.com/microsoft/vscode/blob/main/build/lib/policies/policyData.jsonc)。
- Microsoft OneDrive：[Use OneDrive policies to control sync settings](https://learn.microsoft.com/en-us/sharepoint/use-group-policy)、[Network utilization planning](https://learn.microsoft.com/en-us/sharepoint/network-utilization-planning)。
- Zoom：[Mass-deploying with Group Policy Objects (KB0065466)](https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466)、Zoom 官方 ADMX/注册表模板 `Zoom_7.3.0.zip`、[Bandwidth Control Settings](https://library.zoom.com/zh-tw/guan-li-yuan-zhuan-qu/network-management/quality-of-service-and-network-best-practices-explainer/bandwidth-control-settings)。
