#include "policy_catalog.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <stdexcept>

#include "registry.h"

namespace wp {

namespace {

std::string lowerAscii(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

std::wstring lowerWide(std::wstring value) {
    return toLower(std::move(value));
}

const std::vector<std::string>& boolValues() {
    static const std::vector<std::string> values = {"0", "1"};
    return values;
}

const std::vector<std::wstring>& boolLabels() {
    static const std::vector<std::wstring> labels = {L"关闭", L"开启"};
    return labels;
}

bool parseInteger(const std::wstring& raw, long long& value) {
    std::wstring text = trim(raw);
    if (text.empty()) {
        return false;
    }
    int base = 10;
    if (text.size() > 2 && text[0] == L'0' && (text[1] == L'x' || text[1] == L'X')) {
        base = 16;
        text = text.substr(2);
        if (text.empty()) {
            return false;
        }
    }
    for (wchar_t c : text) {
        const bool digit = c >= L'0' && c <= L'9';
        const bool hex = base == 16 && ((c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'));
        if (!digit && !hex) {
            return false;
        }
    }
    try {
        value = std::stoll(text, nullptr, base);
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

const std::vector<PolicyAppInfo>& buildApps() {
    static const std::vector<PolicyAppInfo> apps = {
        {"edge", L"Microsoft Edge", L"Windows 注册表策略（GPO/ADMX）",
         L"Edge 自己解释并执行休眠标签页、能量节省等策略；属于研究报告中的类别 A。",
         L"Tab 休眠由 SleepingTabsEnabled 开关和 SleepingTabsTimeout 空闲超时共同控制；超时只接受官方 9 个秒数档位。旧的 EfficiencyMode 已在 Edge 160 起弃用并由 BatterySaverModeAvailability 取代，不再提供。能量节省仅在带电池且未接电源的设备上激活。",
         L"https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled"},
        {"chrome", L"Google Chrome", L"Windows 注册表策略（GPO/ADMX）",
         L"Chrome 官方企业策略控制后台模式、图形加速、窗口遮挡绘制，以及 Memory Saver 的开关与节省挡位。",
         L"Memory Saver 的开关策略键仍叫 HighEfficiencyModeEnabled（旧称 High Efficiency Mode），力度由 MemorySaverModeSavings 的 Moderate=0、Balanced=1、Maximum=2 控制；挡位只在 Memory Saver 启用时生效。不要把 chrome://flags 当作企业策略；关闭硬件加速可能把负载转移到 CPU，除非排障或兼容性需要，不建议作为通用性能优化。",
         L"https://chromeenterprise.google/policies/"},
        {"firefox", L"Mozilla Firefox", L"安装目录 distribution\\policies.json",
         L"Firefox 官方企业策略文件，由 Firefox 自己解释；Windows 下位于 firefox.exe 同级的 distribution\\policies.json。",
         L"写入前会合并已有 policies.json 并保留未知键；修改后需重启 Firefox，并在 about:policies 确认。每项都是 JSON boolean：HardwareAcceleration 的 true 等同未配置、false 强制软件渲染；DisableLaunchOnLogin 仅移除 Windows 登录自启动（Firefox 155+）；DisableTelemetry 停止遥测收集上传；DisableRemoteImprovements 阻止更新间隔期的远程配置变更；NetworkPrediction=false 只停止 HTTP/HTTPS 的 DNS 预取。用 policy list --app firefox 查看每个取值的具体含义与代价。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/"},
        {"vscode", L"Visual Studio Code", L"Windows 注册表策略（ADMX）",
         L"VS Code 自 1.69 起随安装包提供 ADMX；UpdateMode 控制更新检查节奏，TelemetryLevel 控制产品遥测级别。",
         L"策略覆盖默认、用户和工作区设置；TelemetryLevel 不控制扩展自行发送的遥测。UpdateMode 不能替代部署系统的版本管理。",
         L"https://code.visualstudio.com/docs/enterprise/policies"},
        {"onedrive", L"Microsoft OneDrive 同步客户端", L"Windows 注册表策略（OneDrive.admx）",
         L"OneDrive 官方策略控制上传带宽自动管理、百分比或固定速率上限，以及登录前网络流量。",
         L"固定限速位于 HKCU，自动上传带宽管理和百分比策略位于 HKLM（按官方文档示例）。自动管理会覆盖百分比/固定上传策略，不能同时启用。修改后需重启 OneDrive.exe。",
         L"https://learn.microsoft.com/en-us/sharepoint/use-group-policy"},
        {"zoom", L"Zoom Workplace 桌面客户端", L"Windows 注册表策略（Zoom ADMX）",
         L"Zoom 官方策略可以限制发送/接收带宽、忽略网页端限制或启用独立媒体端口。",
         L"BandwidthLimitUp/Down 是 Kbps 字符串，低于 800 会被当作 800；网页端设置的带宽限制会覆盖本地限制，除非启用 IgnoreBandwidthLimits。带宽限制会降低画质/帧率，不是 CPU 配额。",
         L"https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466"},
    };
    return apps;
}

const std::vector<PolicySpec>& buildSpecs() {
    static std::vector<PolicySpec> specs = {
        // Microsoft Edge
        {"edge", "SleepingTabsEnabled", L"休眠标签页", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, true, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Microsoft\\Edge", "SOFTWARE\\Policies\\Microsoft\\Edge\\Recommended",
         L"Edge Windows ≥ 88",
         L"允许 Edge 将空闲的后台标签页休眠，以减少后台 CPU、内存与电池消耗；推荐值 1（开启）。",
         L"https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled"},
        {"edge", "SleepingTabsTimeout", L"休眠标签页空闲超时", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, true, PolicyValueKind::Duration, {"30", "300", "900", "1800", "3600", "7200", "10800", "21600", "43200"},
         {L"30 秒", L"5 分钟", L"15 分钟，官方默认", L"30 分钟", L"1 小时", L"2 小时", L"3 小时", L"6 小时", L"12 小时"},
         0, 0, false,
         "SOFTWARE\\Policies\\Microsoft\\Edge", "SOFTWARE\\Policies\\Microsoft\\Edge\\Recommended",
         L"Edge Windows ≥ 88",
         L"设置后台标签页持续无活动多久后被自动休眠，单位秒（REG_DWORD）。只接受 Edge 官方列出的 9 个档位，如 300=5 分钟、900=15 分钟、1800=30 分钟、3600=1 小时。",
         L"https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabstimeout"},
        {"edge", "BatterySaverModeAvailability", L"能量节省（原效率模式）", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, true, PolicyValueKind::Enum, {"0", "1", "2"},
         {L"关闭", L"拔出电源且电量低时启用", L"已弃用（等同 1）"}, 0, 0, false,
         "SOFTWARE\\Policies\\Microsoft\\Edge", "SOFTWARE\\Policies\\Microsoft\\Edge\\Recommended",
         L"Edge Windows ≥ 160",
         L"配置 Edge 何时启用能量节省以降低资源使用；仅在带电池且未接电源的设备上生效。推荐值 1。",
         L"https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/batterysavermodeavailability"},
        // Google Chrome
        {"chrome", "BackgroundModeEnabled", L"后台模式", PolicyValueType::Dword, PolicyHiveMode::ByScope,
         true, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Google\\Chrome", "SOFTWARE\\Policies\\Google\\Chrome\\Recommended",
         L"Chrome Windows ≥ 19",
         L"设为 0 时，关闭最后一个窗口后不再保留后台 Chrome 进程，也不会在登录时启动后台模式。推荐值 0。",
         L"https://chromeenterprise.google/policies/#BackgroundModeEnabled"},
        {"chrome", "HardwareAccelerationModeEnabled", L"图形加速", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, false, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Google\\Chrome", "", L"Chrome Windows ≥ 46",
         L"控制是否在可用时使用 GPU 图形加速。设为 0 可能把负载转移到 CPU，通常不推荐作为性能优化；按需用于排查。",
         L"https://chromeenterprise.google/policies/#HardwareAccelerationModeEnabled"},
        {"chrome", "WindowOcclusionEnabled", L"窗口遮挡检测", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, false, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Google\\Chrome", "", L"Chrome Windows ≥ 90",
         L"设为 1 时，窗口被其他窗口遮挡后暂停绘制以降低 CPU 与功耗；推荐值 1。",
         L"https://chromeenterprise.google/policies/#WindowOcclusionEnabled"},
        {"chrome", "HighEfficiencyModeEnabled", L"内存节省模式（Memory Saver）", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, false, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Google\\Chrome", "", L"Chrome Windows ≥ 108",
         L"开启或关闭 Chrome 的 Memory Saver（内存节省模式，策略键沿用 HighEfficiencyModeEnabled）：开启后 Chrome 会按启发式规则丢弃一段时间不活跃的后台标签页以回收内存，重新打开该标签页时会重新加载页面。",
         L"https://chromeenterprise.google/policies/#HighEfficiencyModeEnabled"},
        {"chrome", "MemorySaverModeSavings", L"Memory Saver 节省挡位", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, false, PolicyValueKind::Enum, {"0", "1", "2"},
         {L"Moderate / 中度节省", L"Balanced / 平衡", L"Maximum / 最大节省"}, 0, 0, false,
         "SOFTWARE\\Policies\\Google\\Chrome", "", L"Chrome Windows ≥ 126",
         L"选择 Memory Saver 的回收积极程度：0=Moderate（中度）、1=Balanced（平衡）、2=Maximum（最大）。它只调整何时丢弃不活跃标签页的启发式，不是固定分钟数或硬内存上限，并且只在 Memory Saver 已启用时生效。",
         L"https://chromeenterprise.google/policies/#MemorySaverModeSavings"},
        // Mozilla Firefox
        {"firefox", "HardwareAcceleration", L"硬件加速", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"禁用", L"启用"}, 0, 0,
        true, "", "", L"Firefox ≥60",
        L"控制 Firefox 是否允许硬件加速（GPU 渲染/合成）。true 保持启用，等同不设置；false 禁用并锁定，用户无法在设置中重新开启。",
        L"https://firefox-admin-docs.mozilla.org/reference/policies/hardwareacceleration/"},
        {"firefox", "DisableLaunchOnLogin", L"禁止随 Windows 登录自动启动", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"不限制", L"禁用登录启动"}, 0, 0,
         true, "", "", L"Firefox Windows ≥155（ESR 暂不支持）",
         L"true 会移除已有的登录启动项，并隐藏“设置 > 常规 > 启动”中的随系统登录启动复选框且禁止用户重新启用；false 等同未配置。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/disablelaunchonlogin/"},
        {"firefox", "DisableTelemetry", L"禁用遥测", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"不限制", L"禁用遥测"}, 0, 0,
         true, "", "", L"Firefox ≥60 / ESR ≥60",
         L"true 停止 Firefox 自身遥测数据的收集和上传，并屏蔽 about:telemetry；false 等同未配置。它是数据采集开关，不是 CPU 或内存配额。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/disabletelemetry/"},
        {"firefox", "DisableRemoteImprovements", L"禁用更新间隔期的远程改进", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"不限制", L"禁用远程改进"}, 0, 0,
         true, "", "", L"Firefox ≥148 / ESR ≥153",
         L"true 阻止 Firefox 在两次版本更新之间应用远程下发的性能、稳定性或功能改进；false 保持允许，等同未配置。它不阻止 Firefox 自身或扩展更新，也不等于关闭安全更新。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/disableremoteimprovements/"},
        {"firefox", "NetworkPrediction", L"网络预测/DNS 预取", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"禁用网络预测", L"启用网络预测"},
         0, 0, true, "", "", L"Firefox ≥67 / ESR ≥60.7",
         L"控制浏览器是否对页面链接/资源提前做 DNS 解析（DNS 预取），并锁定该设置。false 同时停止 HTTP 与 HTTPS 的 DNS 预取，可能略增首次访问延迟；它不阻止实际访问时的 DNS 查询。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/networkprediction/"},
        // Visual Studio Code
        {"vscode", "UpdateMode", L"更新检查模式", PolicyValueType::String, PolicyHiveMode::ByScope, false,
         PolicyValueKind::Enum, {"none", "manual", "start", "default"},
         {L"禁用更新", L"仅手动检查", L"仅启动时检查", L"自动更新"}, 0, 0, false,
         "Software\\Policies\\Microsoft\\VSCode", "", L"VS Code ≥ 1.67",
         L"控制 VS Code 的自动更新检查。推荐 manual 或 start，把更新节奏交给受控流程；它不设置 CPU/内存上限。",
         L"https://code.visualstudio.com/docs/enterprise/policies"},
        {"vscode", "TelemetryLevel", L"遥测级别", PolicyValueType::String, PolicyHiveMode::ByScope, false,
         PolicyValueKind::Enum, {"all", "error", "crash", "off"}, {L"全部", L"错误", L"崩溃", L"关闭"}, 0, 0,
         false, "Software\\Policies\\Microsoft\\VSCode", "", L"VS Code ≥ 1.99",
         L"限制 VS Code 产品遥测级别；推荐 off。扩展可能自行发送遥测，不受此策略控制。",
         L"https://code.visualstudio.com/docs/enterprise/policies"},
        // Microsoft OneDrive
        {"onedrive", "EnableAutomaticUploadBandwidthManagement", L"自动上传带宽管理", PolicyValueType::Dword,
         PolicyHiveMode::MachineOnly, false, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Microsoft\\OneDrive", "", L"OneDrive 同步客户端",
         L"启用后按可用带宽自动调整上传速率（Adjust automatically），并覆盖固定/百分比上传限制；官方推荐优先使用。",
         L"https://learn.microsoft.com/en-us/sharepoint/use-group-policy"},
        {"onedrive", "AutomaticUploadBandwidthPercentage", L"上传吞吐百分比限制", PolicyValueType::Dword,
         PolicyHiveMode::MachineOnly, false, PolicyValueKind::IntRange, {}, {}, 10, 99, false,
         "SOFTWARE\\Policies\\Microsoft\\OneDrive", "", L"OneDrive 同步客户端",
         L"将上传速率限制为吞吐量的 10-99%。与 EnableAutomaticUploadBandwidthManagement 冲突，后者优先。",
         L"https://learn.microsoft.com/en-us/sharepoint/use-group-policy"},
        {"onedrive", "UploadBandwidthLimit", L"固定上传限速 (KB/s)", PolicyValueType::Dword,
         PolicyHiveMode::UserOnly, false, PolicyValueKind::IntRange, {}, {}, 50, 100000, false,
         "SOFTWARE\\Policies\\Microsoft\\OneDrive", "", L"OneDrive 同步客户端",
         L"固定上传速率上限（KB/s，50-100000；官方文档说明低于 50 会按 50 处理，UI 可输入 1-100000）。仅在严格限流时使用，并避免与自动/百分比上传策略同时启用。",
         L"https://learn.microsoft.com/en-us/sharepoint/use-group-policy"},
        {"onedrive", "DownloadBandwidthLimit", L"固定下载限速 (KB/s)", PolicyValueType::Dword,
         PolicyHiveMode::UserOnly, false, PolicyValueKind::IntRange, {}, {}, 50, 100000, false,
         "SOFTWARE\\Policies\\Microsoft\\OneDrive", "", L"OneDrive 同步客户端",
         L"固定下载速率上限（KB/s，50-100000）。官方不推荐长期启用，可能降低同步性能与体验。修改后需重启 OneDrive.exe。",
         L"https://learn.microsoft.com/en-us/sharepoint/use-group-policy"},
        {"onedrive", "PreventNetworkTrafficPreUserSignIn", L"登录前不产生网络流量", PolicyValueType::Dword,
         PolicyHiveMode::MachineOnly, false, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Microsoft\\OneDrive", "", L"OneDrive 同步客户端",
         L"在用户登录 OneDrive 之前阻止同步客户端产生网络流量；推荐值 1。",
         L"https://learn.microsoft.com/en-us/sharepoint/use-group-policy"},
        // Zoom Workplace
        {"zoom", "BandwidthLimitUp", L"最大发送带宽 (Kbps)", PolicyValueType::String,
         PolicyHiveMode::ByScope, true, PolicyValueKind::IntRange, {}, {}, 800, 100000, false,
         "Software\\Policies\\Zoom\\Zoom Meetings\\Meetings",
         "Software\\Policies\\Zoom\\Zoom Meetings\\Recommended\\Meetings", L"Zoom Workplace 桌面客户端",
         L"桌面客户端最大发送带宽，字符串形式、单位 Kbps；低于 800 会被 Zoom 按 800 处理。网页端限制会覆盖本地值，除非启用 IgnoreBandwidthLimits。",
         L"https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466"},
        {"zoom", "BandwidthLimitDown", L"最大接收带宽 (Kbps)", PolicyValueType::String,
         PolicyHiveMode::ByScope, true, PolicyValueKind::IntRange, {}, {}, 800, 100000, false,
         "Software\\Policies\\Zoom\\Zoom Meetings\\Meetings",
         "Software\\Policies\\Zoom\\Zoom Meetings\\Recommended\\Meetings", L"Zoom Workplace 桌面客户端",
         L"桌面客户端最大接收带宽，字符串形式、单位 Kbps；低于 800 会被 Zoom 按 800 处理。较低带宽会影响画质与帧率。",
         L"https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466"},
        {"zoom", "IgnoreBandwidthLimits", L"忽略网页端带宽限制", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, true, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "Software\\Policies\\Zoom\\Zoom Meetings\\Meetings",
         "Software\\Policies\\Zoom\\Zoom Meetings\\Recommended\\Meetings", L"Zoom Workplace 桌面客户端",
         L"忽略 Zoom 网页门户按 IP 范围下发的带宽限制；用于例外场景，可能突破组织网络策略。",
         L"https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466"},
        {"zoom", "EnableIndependentDataPort", L"独立媒体数据端口", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, true, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "Software\\Policies\\Zoom\\Zoom Meetings\\Meetings",
         "Software\\Policies\\Zoom\\Zoom Meetings\\Recommended\\Meetings", L"Zoom Workplace 桌面客户端",
         L"为音视频与屏幕共享启用独立媒体端口（音频 8803、屏幕共享 8802、视频 8801），便于 QoS/网络隔离；不直接限制 CPU。",
         L"https://support.zoom.com/hc/en/article?id=zm_kb&sysparm_article=KB0065466"},
    };

    auto describe = [&](const char* app, const char* name, std::wstring behavior, std::wstring caveats,
                        std::vector<std::wstring> details) {
        for (PolicySpec& spec : specs) {
            if (spec.app == app && spec.name == name) {
                spec.behavior = std::move(behavior);
                spec.caveats = std::move(caveats);
                spec.enumDetails = std::move(details);
                return;
            }
        }
        throw std::logic_error(std::string("policy catalog description missing: ") + app + "." + name);
    };
    auto addAliases = [&](const char* app, const char* name, std::vector<std::vector<std::string>> aliases) {
        for (PolicySpec& spec : specs) {
            if (spec.app == app && spec.name == name) {
                spec.enumAliases = std::move(aliases);
                return;
            }
        }
        throw std::logic_error(std::string("policy catalog aliases missing: ") + app + "." + name);
    };

    // Microsoft Edge
    describe("edge", "SleepingTabsEnabled",
        L"决定 Edge 是否启用 Sleeping Tabs（休眠标签页）。启用后，Edge 用启发式规则识别一段时间不活跃的后台标签页并将其休眠，降低这些页面的 CPU、内存与电量消耗；正在播放声音/视频、显示通知等被认为仍在工作的页面会被避开。标签页仍留在标签栏，切回时恢复显示，部分页面会重新加载资源。",
        L"1 开启、0 关闭；未配置时由用户决定。策略设为关闭时，系统在中等内存压力下仍可能先冻结、再丢弃标签页。要让后台空闲多久才休眠按指定值生效，应同时配置 SleepingTabsTimeout。支持 --mode recommended。",
        {L"0（关闭）：不通过 Sleeping Tabs 主动休眠后台闲置标签页；后台页面可能继续驻留更多内存。",
         L"1（开启）：满足空闲超时且适合休眠的后台标签页由 Edge 自动休眠，回收其占用的资源；推荐。"});
    describe("edge", "SleepingTabsTimeout",
        L"设置后台标签页持续无活动多久后，Edge 才会将其自动休眠。它调整的是休眠前的空闲等待时间（单位：秒，REG_DWORD），不是强制关闭标签页。例如 300=5 分钟、900=15 分钟、1800=30 分钟、3600=1 小时。",
        L"官方只允许 9 个档位：30、300、900、1800、3600、7200、10800、21600、43200 秒；本工具接受整数秒或带单位写法（如 30s、5m、15m、1h），会拒绝其他数值，避免写入非官方档位。900 秒是官方默认；不配置时由用户选择。自动休眠要求 SleepingTabsEnabled 为 1 或未配置，且用户已开启休眠标签页。能量节省激活时取本超时与能量节省超时的较短者：最大节省模式为 5 分钟，其他激活模式为 30 分钟，内存小于 6GB 的设备为 15 分钟。时间越短越早省资源，但切回标签页时重载更频繁；支持 --mode recommended。",
        {L"30 秒（30）：空闲半分钟即可休眠，最积极；适合内存紧张且能接受频繁重载。",
         L"5 分钟（300）：回收较积极，重载比 15 分钟档更常见。",
         L"15 分钟（900）：官方默认档，在资源回收与保留后台驻留之间较均衡。",
         L"30 分钟（1800）：较保守，后台标签页需要更久空闲才会休眠。",
         L"1 小时（3600）：适合希望较长时间保留后台页面状态。",
         L"2 小时（7200）：回收更慢，适合后台页面有较长间隔使用的情况。",
         L"3 小时（10800）：仅对长时间空闲的后台标签页休眠。",
         L"6 小时（21600）：非常保守，基本只处理长期挂起的标签页。",
         L"12 小时（43200）：官方最长档，休眠最不积极，保留后台驻留最久。"});
    describe("edge", "BatterySaverModeAvailability",
        L"配置 Edge 的能量节省（Energy Saver，旧称效率模式 Efficiency Mode）何时启用。启用后 Edge 会以减少资源消耗为目标调整后台活动；例如进入能量节省后，休眠标签页会采用更短的超时。",
        L"仅对带电池且未接电源的设备有意义；台式机或接着电源时通常看不到效果。推荐 1；2 已弃用，官方从 Edge 160 起按 1 处理，新配置不应使用。旧的 EfficiencyMode 系列不再提供。支持 --mode recommended。",
        {L"0：关闭能量节省策略。",
         L"1：带电池设备拔出电源且电量低时启用能量节省；推荐。",
         L"2：已弃用，等同 1；仅保留用于兼容读取。"});

    // Google Chrome
    describe("chrome", "BackgroundModeEnabled",
        L"决定 Chrome 关闭最后一个窗口后是否继续在后台驻留进程，以及是否允许随 Windows 登录启动后台模式。设为 0 时，Chrome 随最后窗口退出，后台扩展/应用不能靠后台模式继续驻留；设为 1 时，关闭全部窗口后后台 Chrome 仍可能运行。",
        L"如果需要关闭窗口后继续后台下载、通知或扩展活动，不应设为 0。推荐 0，可减少空闲后台驻留的进程、内存与 CPU 唤醒；它是 Chrome 官方策略中支持 --mode recommended 的一项。",
        {L"0（关闭）：最后一个窗口关闭后不保留后台 Chrome 进程，也不会因后台模式在登录时启动；推荐。",
         L"1（开启）：启用后台模式；关闭窗口后仍可保留后台进程，并允许随登录启动后台模式。"});
    describe("chrome", "HardwareAccelerationModeEnabled",
        L"决定 Chrome 在可用时是否使用 GPU 做硬件加速（例如界面合成、视频等图形路径）。1 在可用时启用 GPU 加速；0 禁用 GPU 硬件加速，让更多渲染/解码工作由 CPU 的软件路径完成。",
        L"这是兼容性/排障开关，不是通用性能优化。设为 0 时 GPU 占用可能下降，但通常会把负载移到 CPU、提高功耗并降低动画或视频性能；只在 GPU 驱动崩溃、花屏等排障需要时考虑。Chromium 官方策略定义不支持 Recommended，只能以 mandatory 应用。",
        {L"0（关闭）：禁用 GPU 硬件加速，更多工作转由 CPU 承担；可能降低 GPU 负载但提高 CPU 占用。",
         L"1（开启）：在可用时使用 GPU 硬件加速；通常应保留为 1。"});
    describe("chrome", "WindowOcclusionEnabled",
        L"决定 Chrome 是否检测其窗口被其他窗口遮挡。开启后，被遮挡的 Chrome 窗口会被视为不可见，暂停或降低绘制、合成与刷新工作，从而降低这类后台窗口的 CPU/GPU 占用和功耗。",
        L"推荐 1；在多个窗口重叠、Chrome 不总在前台时效果最明显，窗口始终可见时基本无差别。Chromium 策略定义不支持 Recommended。远程桌面、虚拟机或某些多显示器环境对遮挡的判断可能不同，应结合 chrome://policy 和实际指标验证。",
        {L"0（关闭）：关闭原生窗口遮挡检测，被其他窗口遮挡时不会因该功能暂停绘制。",
         L"1（开启）：启用窗口遮挡检测，被遮挡窗口暂停/降低渲染工作；推荐。"});
    describe("chrome", "HighEfficiencyModeEnabled",
        L"开启或关闭 Chrome 的 Memory Saver（内存节省模式）。策略键沿用旧称 High Efficiency Mode，所以官方键名仍是 HighEfficiencyModeEnabled。设为 1 时，Chrome 根据节省挡位与内部启发式规则，把一段时间不活跃的后台标签页丢弃（discard）以回收其内存；标签页仍留在标签栏，切回时页面会重新加载。设为 0 关闭此功能。",
        L"本策略只决定是否启用 Memory Saver，不设置回收积极程度；具体挡位由 MemorySaverModeSavings（Moderate/Balanced/Maximum）控制。未配置时由用户在 chrome://settings/performance 控制。即使关闭本功能，Chrome 仍可能在系统或浏览器内存压力下丢弃标签页。Chromium 官方策略定义不支持 Recommended，只能以 mandatory 应用。",
        {L"0（关闭）：关闭 Memory Saver，不通过该功能主动丢弃后台标签页来回收内存。",
         L"1（开启）：启用 Memory Saver，不活跃后台标签页可能在稍后被丢弃以回收内存；切回时重新加载。"});
    describe("chrome", "MemorySaverModeSavings",
        L"调整 Memory Saver 的节省强度，即 Chrome 判断后台标签页“不活跃”并决定何时丢弃它们的启发式有多积极。Moderate（中度）会让标签页经历更长的空闲时间才被视为不活跃；Balanced（平衡）采用官方策略定义中的折中/最优时间；Maximum（最大）会在更短空闲后就把标签页视为可回收。",
        L"它不是固定分钟数、内存硬上限或 CPU 配额；实际何时丢弃还取决于 Chrome 的内部启发式、页面活动和内存压力。官方明确：只有 Memory Saver 已通过设置或 HighEfficiencyModeEnabled 策略启用时才生效，单独设置本策略不会开启 Memory Saver。未配置时由用户在 chrome://settings/performance 选择。档位越高越省内存，但标签页重载更频繁，可能影响体验并消耗更多网络流量。Chromium 官方策略定义不支持 Recommended，只能 mandatory。",
        {L"0 = Moderate（中度节省）：空闲更久才被判定为不活跃，三档中最积极保留后台页面、重载最少，内存节省相对最少。",
         L"1 = Balanced（平衡）：在不活跃判定与回收之间折中；chrome-low-background 预设采用此档。",
         L"2 = Maximum（最大节省）：更短空闲就会判定不活跃并更积极丢弃，内存节省最多，但重载与网络流量也最多；适合内存紧张。"});
    addAliases("chrome", "MemorySaverModeSavings", {{"moderate"}, {"balanced"}, {"maximum"}});

    // Mozilla Firefox
    describe("firefox", "HardwareAcceleration",
        L"控制 Firefox 是否启用硬件加速，即由 GPU 承担部分页面渲染、合成等工作，而不是全部走 CPU 软件路径。true 保持启用，官方说明等同不设置该策略；false 禁用硬件加速并锁定设置，用户不能自行重新开启，底层会影响 layers.acceleration.disabled 偏好。",
        L"false 可能减少 GPU 使用，但常见代价是 CPU 占用升高、视频/动画/高分辨率页面更易掉帧、耗电增加；只在 GPU 驱动崩溃、花屏或兼容性排障等明确需要软件渲染时使用，不是通用提速项。true 也不会绕过 Firefox 的驱动黑名单强制启用不兼容 GPU。写入后需重启 Firefox，并在 about:policies 验证。",
        {L"false（禁用）：强制关闭硬件加速，用户无法在设置中恢复；可能增加 CPU 渲染负担与耗电。",
         L"true（启用）：保持硬件加速开启，等同不配置；firefox-low-overhead 预设采用此值。"});
    describe("firefox", "DisableLaunchOnLogin",
        L"阻止 Firefox 随 Windows 用户登录自动启动。true 会移除已有的登录启动项，并隐藏“设置 > 常规 > 启动”中的“Open Firefox automatically when your computer starts up / 开机时自动启动 Firefox”复选框，用户也不能重新启用。它减少一个每次登录自动运行的程序入口。",
        L"只影响登录时自动启动：不影响手动打开 Firefox，也不会结束当前已运行的 Firefox，不能替代对运行中后台进程的管理。false 仅保留该选项，不会替你关闭原先已开启的自启动，等同未配置。需要 Firefox Windows ≥155；官方兼容表标注 Firefox ESR 暂不支持 DisableLaunchOnLogin，旧版会忽略未知策略。修改后重启并在 about:policies 确认。",
        {L"false（不禁用）：保留登录启动选项供用户选择；原先已开启的不会因此关闭，等同未配置。",
         L"true（禁用）：删除现有登录启动项、隐藏相关复选框并禁止用户重新启用；推荐用于减少开机自启动。"});
    describe("firefox", "DisableTelemetry",
        L"停止 Firefox 自身遥测数据的收集与上传。true 后浏览器停止遥测上报、屏蔽 about:telemetry 页面；从 Firefox 83 / ESR 78.5 起还会关闭本地遥测数据的存储。涉及健康报告上传、数据提交、遥测归档和用量上传等偏好。",
        L"这是数据采集与后台上报开关，不是 CPU 或内存限制。它不阻止 Firefox 更新、扩展更新、账户同步、正常浏览或网站自身请求。Mozilla 官方提醒不建议禁用遥测，因为诊断数据用于改进产品；企业应权衡减少后台收集与失去诊断可观测性的代价。false 保持遥测开启，等同未配置。修改后需重启 Firefox。",
        {L"false（保持遥测开启）：等同未配置，维持 Firefox 默认的遥测收集与上报。",
         L"true（停止遥测）：停止 Firefox 自身遥测的收集、本地上报归档与上传，并屏蔽 about:telemetry；不影响正常联网。"});
    describe("firefox", "DisableRemoteImprovements",
        L"阻止 Firefox 在两次版本更新之间应用厂商远程下发的变更。Mozilla 可通过远程配置在不大版本升级的情况下调整性能、稳定性或功能默认行为；true 后浏览器不应用这类更新间隔期的远程改进，使行为在当前已安装版本内更固定。",
        L"只针对远程下发的更新间隔期变更，不等同于停止 Firefox 应用更新、扩展更新或安全更新，也不会把已安装版本本身降级或回退。代价是可能错过无需升级即可获得的性能与稳定性改进，应由受控的版本更新节奏补上。false 保持允许，等同未配置。需要支持该策略的版本（官方当前列 Firefox 148+，ESR 153+）；旧版忽略未知策略，修改后重启并在 about:policies 确认。",
        {L"false（允许远程改进）：等同未配置，Firefox 可在版本更新之间应用厂商下发的远程改进。",
         L"true（阻止远程改进）：停止应用两次版本更新之间的远程性能、稳定性与功能变更；仍需按计划更新浏览器。"});
    describe("firefox", "NetworkPrediction",
        L"控制 Firefox 的 DNS 预取（Mozilla 称为 network prediction）。启用时，Firefox 会提前解析当前页面中链接或资源可能用到的域名并缓存 DNS 结果，用户点击时可能更快建立连接。它预热的是域名解析，不是预下载页面内容，也不等于让后台标签页持续联网。false 会同时停止 HTTP 与 HTTPS 的 DNS 预取并锁定该设置。",
        L"false 可减少推测性 DNS 查询及少量后台网络/解析开销，但首次访问相关站点可能略慢；真正访问时所需的 DNS 解析照常进行。对 CPU/内存的直接节省通常很小，不应把它当作主要的省资源手段。true 允许并锁定 DNS 预取，用户不能在设置中关闭。修改后需重启 Firefox。",
        {L"false（停止 DNS 预取）：禁止对 HTTP/HTTPS 页面提前做 DNS 解析并锁定；减少推测性查询，首次点击可能略慢。",
         L"true（允许 DNS 预取）：保持推测性 DNS 解析并锁定，用户不能关闭；可能缩短首次访问的连接建立等待。"});

    // Visual Studio Code
    describe("vscode", "UpdateMode",
        L"控制 VS Code 是否以及何时自动检查更新，更新来自 Microsoft 在线服务；策略覆盖用户的 update.mode 设置。none 禁用更新；manual 禁用自动后台检查，只有手动检查更新时才获取；start 只在启动时检查一次，禁用后续自动后台检查；default 周期性自动检查更新。",
        L"改变的是更新检查/下载节奏与相应后台网络活动，不是 CPU 或内存上限。none/manual/start 可能延迟安全与功能更新，应通过受控渠道分发版本；none 是禁用更新机制，不代表已安装版本获得长期支持。仅强制模式，不支持 Recommended。官方建议用 Developer: Policy Diagnostics 或 Window Log 验证是否被读取。",
        {L"none：禁用更新。",
         L"manual：关闭自动后台更新检查；需要时可由用户手动检查并获取更新。",
         L"start：仅在启动时检查更新，关闭自动后台检查；适合常重启的受管设备。",
         L"default：启用周期性自动更新检查（默认行为）。"});
    describe("vscode", "TelemetryLevel",
        L"控制 VS Code 产品自身发送遥测的详细程度，并覆盖用户/工作区遥测设置。all 发送使用情况数据、错误和崩溃报告；error 只发送一般错误遥测和崩溃报告，不发送常规使用数据；crash 只发送操作系统级崩溃报告；off 禁用全部产品遥测。",
        L"限制的是 VS Code 核心产品遥测；扩展可能按自己的设置另行发送遥测，需要单独审查。该策略不阻止扩展市场访问、更新检查或正常联网，也不是 CPU/内存配额。off 会减少诊断数据，企业应结合合规与排障需求选择。仅强制模式，不支持 Recommended。",
        {L"all：发送使用情况数据、错误和崩溃报告。",
         L"error：只发送一般错误遥测和崩溃报告，不发送常规使用情况数据。",
         L"crash：只发送操作系统级崩溃报告。",
         L"off：禁用全部 VS Code 产品遥测；不控制扩展自行发送的数据。"});

    // Microsoft OneDrive
    describe("onedrive", "EnableAutomaticUploadBandwidthManagement",
        L"开启 OneDrive 的自动上传带宽管理（Adjust automatically）。客户端根据当前可用带宽动态调整上传速率，避免长期占满上行；官方推荐优先使用它，而不是写入固定或百分比上传限制。",
        L"只能与上传限制二选一：设为 1 时不能同时存在 AutomaticUploadBandwidthPercentage 或 UploadBandwidthLimit，本工具会检查已有值和本次新增值并拒绝产生冲突的配置。属于 HKLM 计算机策略，通常需要管理员权限；修改后重启 OneDrive.exe。",
        {L"0：不启用自动上传带宽管理；仅在此状态下才能选择百分比或固定上传限制。",
         L"1：启用自动上传带宽管理，由 OneDrive 动态调整上传速率；不可再同时配置百分比/固定上传限制。"});
    describe("onedrive", "AutomaticUploadBandwidthPercentage",
        L"把 OneDrive 上传速率限制为可用上行带宽的百分比，取 10-99 的整数（REG_DWORD，单位 %）。这是相对比例而非固定速度：例如 70 表示最多使用约 70% 的可用上传吞吐，实际速率会随网络条件变化。",
        L"与 EnableAutomaticUploadBandwidthManagement=1 以及 UploadBandwidthLimit 互斥；本工具拒绝冲突。百分比越低，上传越慢但给其他网络活动留出的上行越多；它只限制网络吞吐，不是 CPU 配额。属于 HKLM 计算机策略，通常需管理员权限；修改后重启 OneDrive.exe。示例：onedrive-percent 使用 70；--set onedrive.AutomaticUploadBandwidthPercentage=40 改为可用上行的 40%。",
        {});
    describe("onedrive", "UploadBandwidthLimit",
        L"以固定速率上限限制 OneDrive 上传，单位为 KB/s（千字节每秒，注意不是 Kbps），REG_DWORD，范围 50-100000。例如 2048 约等于 2 MiB/s 的上传上限。它只约束 OneDrive 同步客户端的上传吞吐，不是 CPU 配额或系统级 QoS。",
        L"本工具要求 50-100000；官方说明低于 50 的输入会按 50 KB/s 处理。只在严格限流场景使用，正常优先启用自动上传带宽管理；不得与自动管理=1 或百分比限制同时配置。数值过低会明显拖慢上传与同步，且不会降低 CPU 占用。属于 HKCU 用户策略。示例：1024 即 1024 KB/s，4096 即约 4 MiB/s。",
        {});
    describe("onedrive", "DownloadBandwidthLimit",
        L"以固定速率上限限制 OneDrive 下载，单位为 KB/s（千字节每秒），REG_DWORD，范围 50-100000。例如 4096 约为 4 MiB/s 的下载上限。只约束 OneDrive 同步客户端的下载吞吐，不是 CPU 限制。",
        L"官方不推荐长期启用，因为会拖慢文件下载与同步体验；仅适合计量网络或需要为其他业务保留带宽的严格场景。它只影响下载方向，上传由独立参数控制；值越低下载越慢。属于 HKCU 用户策略；修改后重启 OneDrive.exe。onedrive-fixed 预设为 1024，可用 --set onedrive.DownloadBandwidthLimit=4096 单独调整。",
        {});
    describe("onedrive", "PreventNetworkTrafficPreUserSignIn",
        L"设为 1 时，阻止 OneDrive 同步客户端在用户登录 Windows 之前产生同步网络流量。它减少登录前的后台同步与网络唤醒，用户登录并启动 OneDrive 后同步仍可正常进行。",
        L"只约束“用户登录前”这一阶段，不是永久断网或禁用 OneDrive，也不限制登录后的同步速率。属于 HKLM 计算机策略，通常需要管理员权限；修改后重启 OneDrive.exe，首次同步可用性可能推迟到登录之后。仅强制模式。",
        {L"0：不限制 OneDrive 在用户登录前的网络流量。",
         L"1：阻止 OneDrive 同步客户端在用户登录前产生网络流量；推荐。"});

    // Zoom Workplace
    describe("zoom", "BandwidthLimitUp",
        L"限制 Zoom Workplace 桌面客户端在会议中向外发送媒体时的最大带宽，单位 Kbps（千比特每秒），以 REG_SZ 字符串保存。它约束你发出的音频、视频与屏幕共享的码率上限，例如 1500 表示发送媒体最多约 1500 Kbps。",
        L"本工具接受 800-100000 的整数字符串并拒绝其他输入；官方说明低于 800 会被按 800 处理。发送上限越低，对方看到的画面清晰度、帧率或屏幕共享细节可能越差，但占用上行越少。它是 Zoom 会议媒体限速，不是每进程 CPU 上限，也不是 Windows 级 QoS；网页门户按 IP 下发的限制会覆盖本地值，除非 IgnoreBandwidthLimits=1。支持 Recommended。",
        {});
    describe("zoom", "BandwidthLimitDown",
        L"限制 Zoom Workplace 桌面客户端在会议中接收媒体时的最大带宽，单位 Kbps，以 REG_SZ 字符串保存。它约束你收到的音频、视频与屏幕共享的码率上限；值越低越省下行，但收到的画质/帧率可能越低。",
        L"本工具接受 800-100000 的整数字符串；官方说明低于 800 会按 800 处理。它是下行媒体限速，不是 CPU/内存配额；网页门户下发的带宽限制优先于本地策略，除非 IgnoreBandwidthLimits=1。设置为过低带宽会影响会议体验。支持 Recommended。",
        {});
    describe("zoom", "IgnoreBandwidthLimits",
        L"设为 1 时，Zoom 桌面客户端忽略通过 Zoom 网页门户按 IP 范围下发的带宽限制，让本地客户端/策略值（如 BandwidthLimitUp/Down）优先。用于本地受控配置需要覆盖网页端限制的例外场景。",
        L"它不是解除所有限速：本地仍然生效的限速继续约束带宽，也不会提高物理网络带宽。忽略网页端限制可能突破组织管理员在 Zoom 管理端设定的网络策略，受管设备应谨慎使用。支持 Recommended。",
        {L"0：遵循网页门户按 IP 范围下发的带宽限制；网页端限制可覆盖本地值。",
         L"1：忽略网页门户下发的限制，使本地策略优先；可能违背组织策略，且不会取消本地仍生效的限速。"});
    describe("zoom", "EnableIndependentDataPort",
        L"设为 1 时，Zoom 为不同类型的会议媒体使用独立端口，便于防火墙识别及路由器/QoS 按端口分类：音频 8803、屏幕共享 8802、视频 8801。它改变的是媒体使用的端口布局。",
        L"不直接限制或增加带宽，也不直接降低 CPU/内存；只有网络设备确实按这些端口配置了 QoS 或隔离时才会带来调度收益。启用前应确认防火墙、代理与网络设备允许相应媒体端口，否则可能影响音视频连接。支持 Recommended。",
        {L"0：不启用独立媒体数据端口，沿用默认媒体端口行为。",
         L"1：启用独立媒体端口（音频 8803、屏幕共享 8802、视频 8801），便于 QoS/网络隔离；需放行相关端口。"});

    return specs;
}

const std::vector<PolicyProfile>& buildProfiles() {
    static const std::vector<PolicyProfile> profiles = {
        {"edge-savings", "edge", L"Edge 省资源配置",
         L"开启休眠标签页并把后台空闲超时固定为官方默认 15 分钟（900 秒），同时在带电池设备拔出电源且电量低时启用能量节省。可用 --edge-sleep-timeout 30s/5m/15m/30m/1h/2h/3h/6h/12h 或 --set edge.SleepingTabsTimeout=... 调整等待时间。",
         {{"edge", "SleepingTabsEnabled", "1"},
          {"edge", "SleepingTabsTimeout", "900"},
          {"edge", "BatterySaverModeAvailability", "1"}}},
        {"chrome-low-background", "chrome", L"Chrome 低后台占用配置",
         L"关闭最后窗口后的后台模式，保留 GPU 硬件加速，开启窗口遮挡检测，并启用 Memory Saver 的 Balanced（平衡）档：空闲后台标签页会被丢弃以省内存，切回时重新加载。可用 --chrome-memory-saver moderate/balanced/maximum/off/user 或 --set chrome.MemorySaverModeSavings=... 调整挡位。",
         {{"chrome", "BackgroundModeEnabled", "0"},
          {"chrome", "HardwareAccelerationModeEnabled", "1"},
          {"chrome", "WindowOcclusionEnabled", "1"},
          {"chrome", "HighEfficiencyModeEnabled", "1"},
          {"chrome", "MemorySaverModeSavings", "1"}}},
        {"firefox-low-overhead", "firefox", L"Firefox 低后台开销配置",
         L"减少自动运行与后台上报/推测联网：禁止随 Windows 登录自动启动、停止遥测收集上传、阻止更新间隔期远程改进、关闭 HTTP/HTTPS 的 DNS 预取；保留硬件加速。它不是 CPU 配额，也不会关闭已运行的 Firefox；部分策略有最低版本要求，详见 policy list --app firefox。",
         {{"firefox", "HardwareAcceleration", "true"},
          {"firefox", "DisableLaunchOnLogin", "true"},
          {"firefox", "DisableTelemetry", "true"},
          {"firefox", "DisableRemoteImprovements", "true"},
          {"firefox", "NetworkPrediction", "false"}}},
        {"vscode-managed", "vscode", L"VS Code 受控更新与遥测",
         L"更新检查改为手动，产品遥测关闭。",
         {{"vscode", "UpdateMode", "manual"}, {"vscode", "TelemetryLevel", "off"}}},
        {"onedrive-auto", "onedrive", L"OneDrive 自动上传带宽管理",
         L"使用官方推荐的自动上传带宽管理，并阻止登录前网络流量（写入 HKLM，通常需要管理员权限）。",
         {{"onedrive", "EnableAutomaticUploadBandwidthManagement", "1"},
          {"onedrive", "PreventNetworkTrafficPreUserSignIn", "1"}}},
        {"onedrive-percent", "onedrive", L"OneDrive 上传百分比限制",
         L"上传限制为吞吐量的 70%，并阻止登录前网络流量（写入 HKLM，通常需要管理员权限）。",
         {{"onedrive", "AutomaticUploadBandwidthPercentage", "70"},
          {"onedrive", "PreventNetworkTrafficPreUserSignIn", "1"}}},
        {"onedrive-fixed", "onedrive", L"OneDrive 固定上下行限速",
         L"上传/下载各限制为 1024 KB/s，并阻止登录前网络流量（固定限速位于 HKCU，登录前流量位于 HKLM）。",
         {{"onedrive", "UploadBandwidthLimit", "1024"},
          {"onedrive", "DownloadBandwidthLimit", "1024"},
          {"onedrive", "PreventNetworkTrafficPreUserSignIn", "1"}}},
        {"zoom-bandwidth", "zoom", L"Zoom 带宽限制",
         L"发送与接收带宽均设为 1500 Kbps（可用 --set 调整；网页端限制可能覆盖本地值）。",
         {{"zoom", "BandwidthLimitUp", "1500"}, {"zoom", "BandwidthLimitDown", "1500"}}},
        {"zoom-qos", "zoom", L"Zoom 独立媒体端口",
         L"为音视频和屏幕共享启用独立媒体端口，便于 QoS 分类。",
         {{"zoom", "EnableIndependentDataPort", "1"}}},
    };
    return profiles;
}

const std::vector<ExcludedVendor>& buildExcluded() {
    static const std::vector<ExcludedVendor> excluded = {
        {L"Slack", L"研究报告未确认存在官方 Windows GPO 性能参数；不修改 app.asar 或私有 settings.json。"},
        {L"Adobe Creative Cloud", L"未确认统一的公开 CPU/内存上限 GPO；停止 Core/Update/Notification 服务可能破坏许可、同步与更新。"},
        {L"Microsoft Teams", L"经典版与新版策略差异大，缺少统一稳定的每进程 CPU/内存策略；不把 Appx 启动任务注册表细节当作厂商接口。"},
        {L"Microsoft 365 / Office", L"除用户级 PowerPoint 硬件加速设置外，未确认跨应用的现代统一 GPO 性能键。"},
        {L"Steam / Epic / Riot 与游戏", L"帧率、画质、下载限速等由游戏/启动器自行定义，没有统一 Windows GPO；社区启动参数不纳入。"},
        {L"Chrome flags / 隐藏开关", L"Chrome 官方明确提醒 flags 可能在无预警情况下移除，生产环境应使用 enterprise policies。"},
    };
    return excluded;
}

bool parseDurationSeconds(const std::wstring& raw, long long& seconds) {
    const std::wstring text = lowerWide(trim(raw));
    size_t digits = 0;
    while (digits < text.size() && text[digits] >= L'0' && text[digits] <= L'9') {
        ++digits;
    }
    if (digits == 0 || digits > 9) {
        return false;
    }
    const long long number = std::stoll(text.substr(0, digits));
    const std::wstring unit = trim(text.substr(digits));
    long long factor = 0;
    if (unit.empty() || unit == L"s" || unit == L"sec" || unit == L"secs" || unit == L"second" ||
        unit == L"seconds" || unit == L"秒") {
        factor = 1;
    } else if (unit == L"m" || unit == L"min" || unit == L"mins" || unit == L"minute" || unit == L"minutes" ||
               unit == L"分" || unit == L"分钟") {
        factor = 60;
    } else if (unit == L"h" || unit == L"hr" || unit == L"hrs" || unit == L"hour" || unit == L"hours" ||
               unit == L"小时" || unit == L"时") {
        factor = 3600;
    } else {
        return false;
    }
    seconds = number * factor;
    return true;
}

std::wstring formatAllowedValues(const PolicySpec& spec) {
    std::wstring text;
    auto append = [&](const std::wstring& item) {
        if (!text.empty()) text += L"；";
        text += item;
    };
    if (spec.type == PolicyValueType::FirefoxBoolean) {
        append(L"true 或 false（也接受 on/off、1/0）");
        return text;
    }
    if (spec.valueKind == PolicyValueKind::IntRange) {
        return L"整数 " + std::to_wstring(spec.minValue) + L"-" + std::to_wstring(spec.maxValue);
    }
    if (spec.valueKind == PolicyValueKind::Duration) {
        for (size_t i = 0; i < spec.enumValues.size(); ++i) {
            std::wstring item = fromUtf8(spec.enumValues[i]);
            if (i < spec.enumLabels.size()) {
                item += L"=" + spec.enumLabels[i];
            }
            append(item);
        }
        return text + L"（秒；也可写 30s、5m、15m、30m、1h、2h、3h、6h、12h，裸整数按秒）";
    }
    if (spec.enumValues.size() == 2 && spec.enumValues[0] == "0" && spec.enumValues[1] == "1" &&
        spec.boolAliases) {
        append(L"0 或 1（也接受 on/off、true/false）");
        return text;
    }
    for (size_t i = 0; i < spec.enumValues.size(); ++i) {
        std::wstring item = fromUtf8(spec.enumValues[i]);
        if (i < spec.enumLabels.size()) {
            item += L"=" + spec.enumLabels[i];
        }
        append(item);
    }
    return text;
}

}  // namespace

const std::vector<PolicyAppInfo>& policyApps() {
    return buildApps();
}

const std::vector<PolicySpec>& policySpecs() {
    return buildSpecs();
}

const std::vector<PolicyProfile>& policyProfiles() {
    return buildProfiles();
}

const std::vector<ExcludedVendor>& policyExcluded() {
    return buildExcluded();
}

const PolicyAppInfo* findPolicyApp(const std::string& id) {
    const std::string wanted = lowerAscii(id);
    for (const PolicyAppInfo& app : policyApps()) {
        if (app.id == wanted) {
            return &app;
        }
    }
    return nullptr;
}

const PolicySpec* findPolicySpec(const std::string& app, const std::string& name) {
    const std::string wantedApp = lowerAscii(app);
    const std::string wantedName = lowerAscii(name);
    for (const PolicySpec& spec : policySpecs()) {
        if (spec.app == wantedApp && lowerAscii(spec.name) == wantedName) {
            return &spec;
        }
    }
    return nullptr;
}

const PolicyProfile* findPolicyProfile(const std::string& id) {
    const std::string wanted = lowerAscii(id);
    for (const PolicyProfile& profile : policyProfiles()) {
        if (profile.id == wanted) {
            return &profile;
        }
    }
    return nullptr;
}

std::string defaultProfileForApp(const std::string& app) {
    const std::string wanted = lowerAscii(app);
    if (wanted == "edge") return "edge-savings";
    if (wanted == "chrome") return "chrome-low-background";
    if (wanted == "firefox") return "firefox-low-overhead";
    if (wanted == "vscode") return "vscode-managed";
    if (wanted == "onedrive") return "onedrive-auto";
    if (wanted == "zoom") return "zoom-bandwidth";
    return {};
}

std::wstring policyValueTypeName(PolicyValueType type) {
    switch (type) {
        case PolicyValueType::Dword: return L"REG_DWORD";
        case PolicyValueType::String: return L"REG_SZ";
        case PolicyValueType::FirefoxBoolean: return L"JSON boolean";
    }
    return L"unknown";
}

std::wstring policyHiveModeName(PolicyHiveMode mode) {
    switch (mode) {
        case PolicyHiveMode::ByScope: return L"user 或 machine 范围（由 --scope 决定）";
        case PolicyHiveMode::UserOnly: return L"HKCU（用户策略）";
        case PolicyHiveMode::MachineOnly: return L"HKLM（计算机策略）";
        case PolicyHiveMode::FileOnly: return L"policies.json 文件";
    }
    return L"unknown";
}

std::wstring policyAllowedValuesText(const PolicySpec& spec) {
    return formatAllowedValues(spec);
}

bool canonicalizePolicyValue(const PolicySpec& spec, const std::wstring& raw, PolicyValue& out,
                             std::wstring& error) {
    out = PolicyValue{};
    const std::wstring text = trim(raw);
    const std::wstring lowered = lowerWide(text);
    if (lowered == L"unset" || lowered == L"<unset>" || lowered == L"remove" || lowered == L"delete") {
        out.unset = true;
        out.canonical = "unset";
        return true;
    }

    const std::wstring allowed = formatAllowedValues(spec);
    auto invalid = [&]() {
        error = L"策略 " + fromUtf8(spec.app) + L"." + fromUtf8(spec.name) + L" 的取值无效: " + raw +
                L"；允许值: " + allowed;
        return false;
    };

    if (spec.type == PolicyValueType::FirefoxBoolean) {
        bool value = false;
        if (lowered == L"true" || lowered == L"1" || lowered == L"on" || lowered == L"yes" ||
            lowered == L"enable") {
            value = true;
        } else if (lowered == L"false" || lowered == L"0" || lowered == L"off" || lowered == L"no" ||
                   lowered == L"disable") {
            value = false;
        } else {
            return invalid();
        }
        out.boolean = value;
        out.canonical = value ? "true" : "false";
        out.text = value ? L"true" : L"false";
        return true;
    }

    if (spec.type == PolicyValueType::Dword) {
        std::wstring canonicalCandidate = lowered;
        if (spec.boolAliases) {
            if (lowered == L"true" || lowered == L"on" || lowered == L"yes" || lowered == L"enable") {
                canonicalCandidate = L"1";
            } else if (lowered == L"false" || lowered == L"off" || lowered == L"no" || lowered == L"disable") {
                canonicalCandidate = L"0";
            }
        }
        if (spec.valueKind == PolicyValueKind::Duration) {
            long long totalSeconds = 0;
            if (!parseDurationSeconds(text, totalSeconds)) {
                return invalid();
            }
            for (const std::string& allowedValue : spec.enumValues) {
                if (std::stoll(allowedValue) == totalSeconds) {
                    out.canonical = allowedValue;
                    out.dword = static_cast<uint32_t>(totalSeconds);
                    out.text = fromUtf8(allowedValue);
                    return true;
                }
            }
            return invalid();
        }
        if (spec.valueKind == PolicyValueKind::Enum) {
            long long numeric = 0;
            const bool numericInput = parseInteger(text, numeric);
            for (size_t i = 0; i < spec.enumValues.size(); ++i) {
                const std::string& allowedValue = spec.enumValues[i];
                bool match = lowerWide(fromUtf8(allowedValue)) == canonicalCandidate;
                if (!match && i < spec.enumAliases.size()) {
                    for (const std::string& alias : spec.enumAliases[i]) {
                        if (lowerWide(fromUtf8(alias)) == lowered) {
                            match = true;
                            break;
                        }
                    }
                }
                if (!match && numericInput) {
                    match = numeric == std::stoll(allowedValue);
                }
                if (match) {
                    out.canonical = allowedValue;
                    out.dword = static_cast<uint32_t>(std::stoul(allowedValue));
                    out.text = fromUtf8(allowedValue);
                    return true;
                }
            }
            return invalid();
        }
        long long number = 0;
        if (!parseInteger(text, number) || number < spec.minValue || number > spec.maxValue || number < 0 ||
            number > 0xFFFFFFFFLL) {
            return invalid();
        }
        out.dword = static_cast<uint32_t>(number);
        out.text = std::to_wstring(number);
        out.canonical = std::to_string(number);
        return true;
    }

    // String policies
    if (spec.valueKind == PolicyValueKind::Enum) {
        for (const std::string& allowedValue : spec.enumValues) {
            if (lowerWide(fromUtf8(allowedValue)) == lowered) {
                out.canonical = allowedValue;
                out.text = fromUtf8(allowedValue);
                return true;
            }
        }
        return invalid();
    }
    if (spec.valueKind == PolicyValueKind::IntRange) {
        long long number = 0;
        if (!parseInteger(text, number) || number < spec.minValue || number > spec.maxValue || number < 0) {
            return invalid();
        }
        out.text = std::to_wstring(number);
        out.canonical = std::to_string(number);
        return true;
    }
    out.text = text;
    out.canonical = toUtf8(text);
    return true;
}

std::wstring policyValueText(const PolicySpec& spec, const PolicyValue& value) {
    if (value.unset) {
        return L"(未配置/移除)";
    }
    switch (spec.type) {
        case PolicyValueType::Dword:
            return std::to_wstring(value.dword);
        case PolicyValueType::String:
            return value.text;
        case PolicyValueType::FirefoxBoolean:
            return value.boolean ? L"true" : L"false";
    }
    return L"";
}

std::wstring policyValueLabelFor(const PolicySpec& spec, const std::wstring& canonicalValue) {
    const std::wstring wanted = lowerWide(canonicalValue);
    for (size_t i = 0; i < spec.enumValues.size() && i < spec.enumLabels.size(); ++i) {
        if (lowerWide(fromUtf8(spec.enumValues[i])) == wanted) {
            return spec.enumLabels[i];
        }
    }
    return L"";
}

std::wstring policyValueDisplay(const PolicySpec& spec, const PolicyValue& value) {
    const std::wstring raw = policyValueText(spec, value);
    if (value.unset) {
        return raw;
    }
    const std::wstring label = policyValueLabelFor(spec, fromUtf8(value.canonical));
    return label.empty() ? raw : raw + L"（" + label + L"）";
}

std::vector<std::wstring> appInstallCandidates(const std::string& app) {
    std::vector<std::wstring> result;
    auto addEnv = [&](const wchar_t* env, const wchar_t* suffix) {
        const std::wstring base = getEnvironmentVariable(env);
        if (!base.empty()) {
            result.push_back(base + suffix);
        }
    };
    const std::string id = lowerAscii(app);
    if (id == "edge") {
        addEnv(L"ProgramFiles(x86)", L"\\Microsoft\\Edge\\Application\\msedge.exe");
        addEnv(L"ProgramFiles", L"\\Microsoft\\Edge\\Application\\msedge.exe");
        addEnv(L"LOCALAPPDATA", L"\\Microsoft\\Edge\\Application\\msedge.exe");
    } else if (id == "chrome") {
        addEnv(L"ProgramFiles", L"\\Google\\Chrome\\Application\\chrome.exe");
        addEnv(L"ProgramFiles(x86)", L"\\Google\\Chrome\\Application\\chrome.exe");
        addEnv(L"LOCALAPPDATA", L"\\Google\\Chrome\\Application\\chrome.exe");
    } else if (id == "firefox") {
        addEnv(L"ProgramFiles", L"\\Mozilla Firefox\\firefox.exe");
        addEnv(L"ProgramFiles(x86)", L"\\Mozilla Firefox\\firefox.exe");
        addEnv(L"LOCALAPPDATA", L"\\Mozilla Firefox\\firefox.exe");
    } else if (id == "vscode") {
        addEnv(L"LOCALAPPDATA", L"\\Programs\\Microsoft VS Code\\Code.exe");
        addEnv(L"ProgramFiles", L"\\Microsoft VS Code\\Code.exe");
    } else if (id == "onedrive") {
        addEnv(L"ProgramFiles", L"\\Microsoft OneDrive\\OneDrive.exe");
        addEnv(L"ProgramFiles(x86)", L"\\Microsoft OneDrive\\OneDrive.exe");
        addEnv(L"LOCALAPPDATA", L"\\Microsoft\\OneDrive\\OneDrive.exe");
    } else if (id == "zoom") {
        addEnv(L"ProgramFiles", L"\\Zoom\\bin\\Zoom.exe");
        addEnv(L"ProgramFiles(x86)", L"\\Zoom\\bin\\Zoom.exe");
        addEnv(L"LOCALAPPDATA", L"\\Zoom\\bin\\Zoom.exe");
    }
    return result;
}

AppPresence detectPolicyApp(const std::string& app) {
    if (lowerAscii(app) == "firefox") {
        const std::wstring dir = detectFirefoxDirectory();
        if (!dir.empty()) {
            const std::wstring exe = dir + L"\\firefox.exe";
            if (fileExists(exe)) {
                return {true, exe};
            }
            return {false, L""};
        }
    }
    for (const std::wstring& candidate : appInstallCandidates(app)) {
        if (fileExists(candidate)) {
            return {true, candidate};
        }
    }
    return {false, L""};
}

std::wstring detectFirefoxDirectory() {
    const auto tryRegistry = [](RegHive hive, const std::wstring& base) -> std::wstring {
        try {
            const RegValue current = readRegistryValue(hive, base, L"CurrentVersion");
            if (!current.exists || current.type != REG_SZ) {
                return {};
            }
            const std::wstring version = stringFromData(current.data);
            if (version.empty()) {
                return {};
            }
            const std::wstring mainKey = base + L"\\" + version + L"\\Main";
            const RegValue installDir = readRegistryValue(hive, mainKey, L"Install Directory");
            if (installDir.exists && installDir.type == REG_SZ) {
                const std::wstring dir = stringFromData(installDir.data);
                if (!dir.empty() && fileExists(dir + L"\\firefox.exe")) {
                    return dir;
                }
            }
            const RegValue pathToExe = readRegistryValue(hive, mainKey, L"PathToExe");
            if (pathToExe.exists && pathToExe.type == REG_SZ) {
                const std::wstring exe = stringFromData(pathToExe.data);
                if (!exe.empty() && fileExists(exe)) {
                    return parentDirectory(exe);
                }
            }
        } catch (const std::exception&) {
            // Registry discovery is best-effort; fall back to well-known paths.
        }
        return {};
    };

    for (const wchar_t* base : {L"SOFTWARE\\Mozilla\\Mozilla Firefox", L"SOFTWARE\\WOW6432Node\\Mozilla\\Mozilla Firefox"}) {
        for (RegHive hive : {RegHive::LocalMachine, RegHive::CurrentUser}) {
            const std::wstring dir = tryRegistry(hive, base);
            if (!dir.empty()) {
                return dir;
            }
        }
    }

    for (const std::wstring& candidate : appInstallCandidates("firefox")) {
        if (fileExists(candidate)) {
            return parentDirectory(candidate);
        }
    }
    return {};
}

}  // namespace wp
