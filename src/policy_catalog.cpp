#include "policy_catalog.h"

#include <algorithm>
#include <cctype>
#include <cwctype>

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
         L"EfficiencyMode 策略已在 Edge 160 起标记为弃用并由 BatterySaverModeAvailability 取代，因此本工具只提供当前有效的 SleepingTabsEnabled 与 BatterySaverModeAvailability。BatterySaverModeAvailability 仅在带电池且未接电源的设备上激活。",
         L"https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled"},
        {"chrome", L"Google Chrome", L"Windows 注册表策略（GPO/ADMX）",
         L"Chrome 官方企业策略控制后台模式、图形加速和窗口遮挡时的绘制调度。",
         L"不要把 chrome://flags 当作企业策略；本工具只写入 Chrome 官方策略路径。关闭硬件加速可能把负载转移到 CPU，除非排障或兼容性需要，不建议作为通用性能优化。",
         L"https://chromeenterprise.google/policies/"},
        {"firefox", L"Mozilla Firefox", L"安装目录 distribution\\policies.json",
         L"Firefox 官方企业策略文件，由 Firefox 自己解释；Windows 下位于 firefox.exe 同级的 distribution\\policies.json。",
         L"写入前会合并已有 policies.json 并保留未知键；修改后需重启 Firefox。可在 about:policies 页面确认。关闭硬件加速是取舍项，并非对所有机器都能提升性能。",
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
    static const std::vector<PolicySpec> specs = {
        // Microsoft Edge
        {"edge", "SleepingTabsEnabled", L"休眠标签页", PolicyValueType::Dword,
         PolicyHiveMode::ByScope, true, PolicyValueKind::Enum, boolValues(), boolLabels(), 0, 0, true,
         "SOFTWARE\\Policies\\Microsoft\\Edge", "SOFTWARE\\Policies\\Microsoft\\Edge\\Recommended",
         L"Edge Windows ≥ 88",
         L"允许 Edge 自动休眠后台标签页以降低后台 CPU/内存占用；推荐值 1（开启）。",
         L"https://learn.microsoft.com/en-us/deployedge/microsoft-edge-policies/sleepingtabsenabled"},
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
        // Mozilla Firefox
        {"firefox", "HardwareAcceleration", L"硬件加速", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"禁用", L"启用"}, 0, 0,
         true, "", "", L"Firefox 60+",
         L"控制 Firefox 硬件加速。设为 false 会禁用 GPU 加速且用户无法重新开启；可能增加 CPU 使用，按需调整。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/hardwareacceleration/"},
        {"firefox", "DisableLaunchOnLogin", L"禁止登录启动", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"不限制", L"禁用登录启动"}, 0, 0,
         true, "", "", L"Firefox 企业策略",
         L"禁止 Firefox 在用户登录时自动启动；推荐值 true。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/"},
        {"firefox", "DisableTelemetry", L"禁用遥测", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"不限制", L"禁用遥测"}, 0, 0,
         true, "", "", L"Firefox 企业策略",
         L"禁止 Firefox 遥测上传；推荐值 true。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/"},
        {"firefox", "DisableRemoteImprovements", L"禁用远程改进", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"不限制", L"禁用远程改进"}, 0, 0,
         true, "", "", L"Firefox 企业策略",
         L"阻止 Firefox 在版本更新之间远程启用性能、稳定性或功能变化；推荐值 true。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/"},
        {"firefox", "NetworkPrediction", L"网络预测/DNS 预取", PolicyValueType::FirefoxBoolean,
         PolicyHiveMode::FileOnly, false, PolicyValueKind::Enum, {"false", "true"}, {L"禁用网络预测", L"启用网络预测"},
         0, 0, true, "", "", L"Firefox 企业策略",
         L"控制 DNS 预取/网络预测；推荐值 false 以减少后台网络活动（可能略微增加首次访问延迟）。",
         L"https://firefox-admin-docs.mozilla.org/reference/policies/"},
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
    return specs;
}

const std::vector<PolicyProfile>& buildProfiles() {
    static const std::vector<PolicyProfile> profiles = {
        {"edge-savings", "edge", L"Edge 省资源配置",
         L"开启休眠标签页，并在拔出电源且电量低时启用能量节省。",
         {{"edge", "SleepingTabsEnabled", "1"}, {"edge", "BatterySaverModeAvailability", "1"}}},
        {"chrome-low-background", "chrome", L"Chrome 低后台占用配置",
         L"关闭后台模式，保留硬件加速并开启窗口遮挡检测。",
         {{"chrome", "BackgroundModeEnabled", "0"},
          {"chrome", "HardwareAccelerationModeEnabled", "1"},
          {"chrome", "WindowOcclusionEnabled", "1"}}},
        {"firefox-low-overhead", "firefox", L"Firefox 低后台开销配置",
         L"禁用登录启动、遥测、远程改进与网络预测；保留硬件加速（可按需用 --set 覆盖）。",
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
        if (spec.valueKind == PolicyValueKind::Enum) {
            for (const std::string& allowedValue : spec.enumValues) {
                if (lowerWide(fromUtf8(allowedValue)) == canonicalCandidate) {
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
