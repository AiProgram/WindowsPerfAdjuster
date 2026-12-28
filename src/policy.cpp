#include "policy.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

#include "json.h"
#include "policy_catalog.h"
#include "registry.h"

namespace wp {

namespace {

struct RegLocation {
    RegHive hive = RegHive::CurrentUser;
    std::wstring path;
    std::wstring mode;  // mandatory / recommended
};

struct ResolvedTarget {
    bool isFile = false;
    RegHive hive = RegHive::CurrentUser;
    std::wstring registryPath;
    std::wstring valueName;
    std::wstring mode;
    std::wstring filePath;
};

struct SelectedPolicy {
    const PolicySpec* spec = nullptr;
    PolicyValue value;
};

struct ApplyAction {
    SelectedPolicy selected;
    ResolvedTarget target;
    bool existedBefore = false;
    std::wstring beforeDisplay;
    bool verified = false;
};

struct FirefoxFileState {
    bool exists = false;
    JsonValue root = JsonValue::makeObject();
};

struct ManifestEntry {
    enum class Kind { Registry, File } kind = Kind::Registry;
    RegHive hive = RegHive::CurrentUser;
    std::wstring path;
    std::wstring valueName;
    bool existed = false;
    DWORD registryType = 0;
    std::vector<unsigned char> registryData;
    std::wstring backupFilePath;
};

std::string lowerAscii(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

bool takeOption(const std::vector<std::wstring>& args, size_t& index, const std::wstring& name,
                std::wstring& value) {
    const std::wstring& token = args[index];
    if (token == name) {
        if (index + 1 >= args.size()) {
            fail(L"参数 " + name + L" 缺少取值");
        }
        value = args[++index];
        return true;
    }
    if (token.rfind(name + L"=", 0) == 0) {
        value = token.substr(name.size() + 1);
        return true;
    }
    return false;
}

std::string parseAppFilter(const std::wstring& raw, bool allowAll) {
    const std::string value = lowerAscii(toUtf8(trim(raw)));
    if (value == "all") {
        if (!allowAll) {
            fail(L"此命令需要具体的应用 ID，不能用 all；可用: edge、chrome、firefox、vscode、onedrive、zoom");
        }
        return {};
    }
    if (findPolicyApp(value) == nullptr) {
        fail(L"未知的应用 ID: " + raw + L"；可用: edge、chrome、firefox、vscode、onedrive、zoom");
    }
    return value;
}

std::wstring normalizeSandboxRegistry(const std::wstring& raw) {
    std::wstring text = trim(raw);
    std::replace(text.begin(), text.end(), L'/', L'\\');
    while (!text.empty() && text.front() == L'\\') {
        text.erase(text.begin());
    }
    while (!text.empty() && text.back() == L'\\') {
        text.pop_back();
    }
    const std::wstring lower = toLower(text);
    const std::wstring prefix = L"software\\windowsperfadjuster\\";
    if (lower.rfind(prefix, 0) != 0 || text.size() <= prefix.size()) {
        fail(L"--sandbox-registry 必须以 Software\\WindowsPerfAdjuster\\ 开头并包含具体子键（仅用于测试沙箱，不会写入真实策略路径）");
    }
    return text;
}

std::wstring joinRegistryPath(const std::wstring& base, const std::wstring& child) {
    if (base.empty()) return child;
    if (child.empty()) return base;
    return base + L"\\" + child;
}

std::wstring registryTargetText(RegHive hive, const std::wstring& path, const std::wstring& valueName) {
    return std::wstring(regHiveName(hive)) + L"\\" + path + L"\\" + valueName;
}

std::wstring annotatedRegistryValue(const PolicySpec& spec, const RegValue& value) {
    const std::wstring shown = registryValueDisplay(value);
    if (!value.exists) {
        return shown;
    }
    std::wstring canonical;
    if (spec.type == PolicyValueType::Dword && value.type == REG_DWORD) {
        canonical = std::to_wstring(dwordFromData(value.data));
    } else if (spec.type == PolicyValueType::String && (value.type == REG_SZ || value.type == REG_EXPAND_SZ)) {
        canonical = stringFromData(value.data);
    } else {
        return shown;
    }
    const std::wstring label = policyValueLabelFor(spec, canonical);
    return label.empty() ? shown : shown + L" [" + label + L"]";
}

std::wstring hiveModeJsonName(PolicyHiveMode mode) {
    switch (mode) {
        case PolicyHiveMode::ByScope: return L"by-scope";
        case PolicyHiveMode::UserOnly: return L"user";
        case PolicyHiveMode::MachineOnly: return L"machine";
        case PolicyHiveMode::FileOnly: return L"file";
    }
    return L"unknown";
}

JsonValue makeJsonStringArray(const std::vector<std::string>& values) {
    JsonValue array = JsonValue::makeArray();
    for (const std::string& value : values) {
        array.push(JsonValue::makeString(value));
    }
    return array;
}

JsonValue policySpecToJson(const PolicySpec& spec) {
    JsonValue obj = JsonValue::makeObject();
    obj.set("app", JsonValue::makeString(spec.app));
    obj.set("name", JsonValue::makeString(spec.name));
    obj.set("title", JsonValue::makeString(toUtf8(spec.title)));
    obj.set("valueType", JsonValue::makeString(toUtf8(policyValueTypeName(spec.type))));
    obj.set("values", JsonValue::makeString(toUtf8(policyAllowedValuesText(spec))));
    obj.set("version", JsonValue::makeString(toUtf8(spec.version)));
    obj.set("summary", JsonValue::makeString(toUtf8(spec.summary)));
    obj.set("behavior", JsonValue::makeString(toUtf8(spec.behavior)));
    obj.set("caveats", JsonValue::makeString(toUtf8(spec.caveats)));
    obj.set("hiveMode", JsonValue::makeString(toUtf8(hiveModeJsonName(spec.hiveMode))));
    obj.set("supportsRecommended", JsonValue::makeBool(spec.supportsRecommended));
    obj.set("enumValues", makeJsonStringArray(spec.enumValues));
    JsonValue valueDetails = JsonValue::makeArray();
    for (size_t i = 0; i < spec.enumValues.size(); ++i) {
        JsonValue detail = JsonValue::makeObject();
        detail.set("value", JsonValue::makeString(spec.enumValues[i]));
        detail.set("label", JsonValue::makeString(i < spec.enumLabels.size() ? toUtf8(spec.enumLabels[i]) : ""));
        detail.set("detail", JsonValue::makeString(i < spec.enumDetails.size() ? toUtf8(spec.enumDetails[i]) : ""));
        JsonValue aliases = JsonValue::makeArray();
        if (i < spec.enumAliases.size()) {
            for (const std::string& alias : spec.enumAliases[i]) {
                aliases.push(JsonValue::makeString(alias));
            }
        }
        detail.set("aliases", std::move(aliases));
        valueDetails.push(std::move(detail));
    }
    obj.set("valueDetails", std::move(valueDetails));
    obj.set("registryPath", JsonValue::makeString(spec.registryPath));
    obj.set("recommendedRegistryPath", JsonValue::makeString(spec.recommendedRegistryPath));
    obj.set("docsUrl", JsonValue::makeString(toUtf8(spec.docsUrl)));
    return obj;
}

JsonValue policyAppToJson(const PolicyAppInfo& app) {
    JsonValue obj = JsonValue::makeObject();
    obj.set("id", JsonValue::makeString(app.id));
    obj.set("name", JsonValue::makeString(toUtf8(app.name)));
    obj.set("mechanism", JsonValue::makeString(toUtf8(app.mechanism)));
    obj.set("description", JsonValue::makeString(toUtf8(app.description)));
    obj.set("notes", JsonValue::makeString(toUtf8(app.notes)));
    obj.set("docsUrl", JsonValue::makeString(toUtf8(app.docsUrl)));
    JsonValue policies = JsonValue::makeArray();
    for (const PolicySpec& spec : policySpecs()) {
        if (spec.app == app.id) {
            policies.push(policySpecToJson(spec));
        }
    }
    obj.set("policies", std::move(policies));
    return obj;
}

JsonValue policyProfileToJson(const PolicyProfile& profile) {
    JsonValue obj = JsonValue::makeObject();
    obj.set("id", JsonValue::makeString(profile.id));
    obj.set("app", JsonValue::makeString(profile.app));
    obj.set("title", JsonValue::makeString(toUtf8(profile.title)));
    obj.set("description", JsonValue::makeString(toUtf8(profile.description)));
    JsonValue settings = JsonValue::makeArray();
    for (const PolicySetting& setting : profile.settings) {
        JsonValue entry = JsonValue::makeObject();
        entry.set("app", JsonValue::makeString(setting.app));
        entry.set("policy", JsonValue::makeString(setting.policy));
        entry.set("value", JsonValue::makeString(setting.value));
        settings.push(std::move(entry));
    }
    obj.set("settings", std::move(settings));
    return obj;
}

void writeJsonIfRequested(const std::wstring& path, const JsonValue& value) {
    if (!path.empty()) {
        writeTextFileUtf8(path, value.dump(2));
    }
}

void printPolicyListHelp() {
    outLine(L"用法: winperf policy list [--app <edge|chrome|firefox|vscode|onedrive|zoom|all>] [--json <路径>]");
    outLine(L"列出本工具支持的官方厂商策略（类别 A）、策略键和预设配置档，不修改系统。");
}

void printPolicyProfilesHelp() {
    outLine(L"用法: winperf policy profiles [--app <应用>] [--json <路径>]");
    outLine(L"列出可直接用于 policy apply 的预设配置档及其策略值。");
}

void printPolicyShowHelp() {
    outLine(L"用法: winperf policy show [--app <应用|all>] [--sandbox-registry <子键>] [--firefox-dir <目录>] [--json <路径>]");
    outLine(L"只读查看各应用当前已配置的官方策略；不修改任何内容。");
    outLine(L"  --simulate-registry <文件> 读取模拟注册表文件（用于演示/测试；不读取真实注册表）");
    outLine(L"  --sandbox-registry <子键>  测试沙箱：改为查看 HKCU\\<子键> 下的策略（必须以 Software\\WindowsPerfAdjuster\\ 开头）");
    outLine(L"  --firefox-dir <目录>       Firefox 安装目录（其中应包含 firefox.exe）；不指定时自动探测");
}

int runPolicyList(const std::vector<std::wstring>& args) {
    std::string appFilter;
    std::wstring jsonPath;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--app", value)) {
            appFilter = parseAppFilter(value, true);
        } else if (takeOption(args, i, L"--json", value)) {
            jsonPath = value;
        } else if (args[i] == L"--help" || args[i] == L"-h" || args[i] == L"help") {
            printPolicyListHelp();
            return 0;
        } else {
            fail(L"未知的 policy list 参数: " + args[i]);
        }
    }

    outLine(L"支持的类别 A 厂商策略（由应用自己解释执行）");
    JsonValue root = JsonValue::makeObject();
    root.set("command", JsonValue::makeString("policy list"));
    root.set("version", JsonValue::makeString(toUtf8(kVersionText)));
    JsonValue appsJson = JsonValue::makeArray();
    for (const PolicyAppInfo& app : policyApps()) {
        if (!appFilter.empty() && app.id != appFilter) {
            continue;
        }
        outLine();
        outLine(L"[" + fromUtf8(app.id) + L"] " + app.name + L" — " + app.mechanism);
        outLine(L"  说明: " + app.description);
        outLine(L"  注意: " + app.notes);
        for (const PolicySpec& spec : policySpecs()) {
            if (spec.app != app.id) continue;
            outLine(L"  - " + fromUtf8(spec.name) + L" [" + policyValueTypeName(spec.type) + L"] — " + spec.title +
                    L"（" + spec.version + L"）");
            outLine(L"      功能详解: " + (spec.behavior.empty() ? spec.summary : spec.behavior));
            for (const std::wstring& detail : spec.enumDetails) {
                outLine(L"        · " + detail);
            }
            outLine(L"      取值: " + policyAllowedValuesText(spec));
            outLine(L"      目标: " + policyHiveModeName(spec.hiveMode) +
                    (spec.supportsRecommended ? L"；支持 --mode recommended" : L"；仅强制模式（不支持 --mode recommended）"));
            if (!spec.caveats.empty()) {
                outLine(L"      生效边界与代价: " + spec.caveats);
            }
            if (!spec.docsUrl.empty()) {
                outLine(L"      官方文档: " + spec.docsUrl);
            }
        }
        appsJson.push(policyAppToJson(app));
    }
    root.set("apps", std::move(appsJson));

    outLine();
    outLine(L"预设配置档（policy apply --profile <id>）:");
    JsonValue profilesJson = JsonValue::makeArray();
    for (const PolicyProfile& profile : policyProfiles()) {
        if (!appFilter.empty() && profile.app != appFilter) continue;
        std::wstring settingsText;
        for (const PolicySetting& setting : profile.settings) {
            if (!settingsText.empty()) settingsText += L", ";
            settingsText += fromUtf8(setting.app) + L"." + fromUtf8(setting.policy) + L"=" + fromUtf8(setting.value);
        }
        outLine(L"  " + fromUtf8(profile.id) + L" [" + fromUtf8(profile.app) + L"] — " + profile.title + L": " + profile.description);
        outLine(L"      " + settingsText);
        profilesJson.push(policyProfileToJson(profile));
    }
    root.set("profiles", std::move(profilesJson));

    outLine();
    outLine(L"未纳入本工具的应用/做法（报告中未确认或明确排除）:");
    JsonValue excludedJson = JsonValue::makeArray();
    for (const ExcludedVendor& item : policyExcluded()) {
        outLine(L"  - " + item.name + L": " + item.reason);
        JsonValue entry = JsonValue::makeObject();
        entry.set("name", JsonValue::makeString(toUtf8(item.name)));
        entry.set("reason", JsonValue::makeString(toUtf8(item.reason)));
        excludedJson.push(std::move(entry));
    }
    root.set("excluded", std::move(excludedJson));
    writeJsonIfRequested(jsonPath, root);
    if (!jsonPath.empty()) {
        outLine(L"JSON: " + jsonPath);
    }
    return 0;
}

int runPolicyProfiles(const std::vector<std::wstring>& args) {
    std::string appFilter;
    std::wstring jsonPath;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--app", value)) {
            appFilter = parseAppFilter(value, true);
        } else if (takeOption(args, i, L"--json", value)) {
            jsonPath = value;
        } else if (args[i] == L"--help" || args[i] == L"-h" || args[i] == L"help") {
            printPolicyProfilesHelp();
            return 0;
        } else {
            fail(L"未知的 policy profiles 参数: " + args[i]);
        }
    }
    JsonValue root = JsonValue::makeObject();
    root.set("command", JsonValue::makeString("policy profiles"));
    root.set("version", JsonValue::makeString(toUtf8(kVersionText)));
    JsonValue profiles = JsonValue::makeArray();
    for (const PolicyProfile& profile : policyProfiles()) {
        if (!appFilter.empty() && profile.app != appFilter) continue;
        outLine(L"[" + fromUtf8(profile.id) + L"] (" + fromUtf8(profile.app) + L") " + profile.title);
        outLine(L"  " + profile.description);
        for (const PolicySetting& setting : profile.settings) {
            outLine(L"  " + fromUtf8(setting.app) + L"." + fromUtf8(setting.policy) + L" = " + fromUtf8(setting.value));
        }
        profiles.push(policyProfileToJson(profile));
    }
    root.set("profiles", std::move(profiles));
    writeJsonIfRequested(jsonPath, root);
    if (!jsonPath.empty()) {
        outLine(L"JSON: " + jsonPath);
    }
    return 0;
}

std::vector<RegLocation> locationsForSpec(const PolicySpec& spec, const std::wstring& sandboxRoot) {
    std::vector<RegLocation> locations;
    if (spec.hiveMode == PolicyHiveMode::FileOnly) {
        return locations;
    }
    if (!sandboxRoot.empty()) {
        locations.push_back({RegHive::CurrentUser, joinRegistryPath(sandboxRoot, fromUtf8(spec.registryPath)), L"mandatory"});
        if (spec.hiveMode == PolicyHiveMode::ByScope && !spec.recommendedRegistryPath.empty()) {
            locations.push_back({RegHive::CurrentUser, joinRegistryPath(sandboxRoot, fromUtf8(spec.recommendedRegistryPath)), L"recommended"});
        }
        return locations;
    }
    const std::wstring base = fromUtf8(spec.registryPath);
    const std::wstring recommended = fromUtf8(spec.recommendedRegistryPath);
    if (spec.hiveMode == PolicyHiveMode::ByScope) {
        locations.push_back({RegHive::LocalMachine, base, L"mandatory"});
        locations.push_back({RegHive::CurrentUser, base, L"mandatory"});
        if (!recommended.empty()) {
            locations.push_back({RegHive::LocalMachine, recommended, L"recommended"});
            locations.push_back({RegHive::CurrentUser, recommended, L"recommended"});
        }
    } else if (spec.hiveMode == PolicyHiveMode::UserOnly) {
        locations.push_back({RegHive::CurrentUser, base, L"mandatory"});
    } else if (spec.hiveMode == PolicyHiveMode::MachineOnly) {
        locations.push_back({RegHive::LocalMachine, base, L"mandatory"});
    }
    return locations;
}

FirefoxFileState readFirefoxFileState(const std::wstring& filePath) {
    FirefoxFileState state;
    state.exists = fileExists(filePath);
    if (!state.exists) {
        state.root = JsonValue::makeObject();
        return state;
    }
    const std::string bytes = readFileBytes(filePath);
    state.root = JsonValue::parse(bytes, toUtf8(filePath));
    if (state.root.type != JsonValue::Type::Object) {
        fail(L"policies.json 顶层必须是 JSON 对象: " + filePath);
    }
    return state;
}

const JsonValue* firefoxPolicyField(const JsonValue& root, const std::string& name) {
    const JsonValue* policies = root.find("policies");
    if (policies == nullptr || policies->type != JsonValue::Type::Object) {
        return nullptr;
    }
    return policies->find(name);
}

std::wstring jsonValueDisplay(const JsonValue* value) {
    if (value == nullptr) {
        return L"(未配置)";
    }
    if (value->type == JsonValue::Type::Bool) {
        return value->boolean ? L"true" : L"false";
    }
    if (value->type == JsonValue::Type::String) {
        return L"\"" + fromUtf8(value->string) + L"\"";
    }
    if (value->type == JsonValue::Type::Number) {
        return formatDouble(value->number, 4);
    }
    if (value->type == JsonValue::Type::Null) {
        return L"null";
    }
    return L"(非标量值)";
}

std::wstring firefoxFilePathForDirectory(const std::wstring& dir) {
    return joinRegistryPath(dir, L"distribution\\policies.json");
}

int runPolicyShow(const std::vector<std::wstring>& args) {
    std::string appFilter;
    std::wstring jsonPath;
    std::wstring firefoxDirOption;
    std::wstring sandboxRoot;
    std::wstring simulateRegistryPath;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--app", value)) {
            appFilter = parseAppFilter(value, true);
        } else if (takeOption(args, i, L"--json", value)) {
            jsonPath = value;
        } else if (takeOption(args, i, L"--firefox-dir", value)) {
            firefoxDirOption = value;
        } else if (takeOption(args, i, L"--sandbox-registry", value)) {
            sandboxRoot = normalizeSandboxRegistry(value);
        } else if (takeOption(args, i, L"--simulate-registry", value)) {
            simulateRegistryPath = value;
        } else if (args[i] == L"--help" || args[i] == L"-h" || args[i] == L"help") {
            printPolicyShowHelp();
            return 0;
        } else {
            fail(L"未知的 policy show 参数: " + args[i]);
        }
    }

    if (!firefoxDirOption.empty()) {
        firefoxDirOption = absolutePath(firefoxDirOption);
    }
    if (!simulateRegistryPath.empty() && !sandboxRoot.empty()) {
        fail(L"--simulate-registry 与 --sandbox-registry 不能同时使用");
    }
    if (!simulateRegistryPath.empty()) {
        simulateRegistryPath = absolutePath(simulateRegistryPath);
        enableSimulatedRegistry(simulateRegistryPath);
    }
    outLine(L"厂商策略当前状态（只读查看）");
    if (!simulateRegistryPath.empty()) {
        outLine(L"注册表模拟存储: " + simulateRegistryPath + L"（不读取真实注册表）");
    }
    if (!sandboxRoot.empty()) {
        outLine(L"注册表沙箱前缀: HKCU\\" + sandboxRoot + L"（不读取/不显示真实策略路径）");
    }

    JsonValue root = JsonValue::makeObject();
    root.set("command", JsonValue::makeString("policy show"));
    root.set("version", JsonValue::makeString(toUtf8(kVersionText)));
    root.set("sandboxRegistry", sandboxRoot.empty() ? JsonValue::makeNull() : JsonValue::makeString(toUtf8(sandboxRoot)));
    root.set("registryBackend", JsonValue::makeString(simulateRegistryPath.empty() ? "real" : "simulated"));
    JsonValue appsJson = JsonValue::makeArray();

    for (const PolicyAppInfo& app : policyApps()) {
        if (!appFilter.empty() && app.id != appFilter) continue;
        outLine();
        outLine(L"[" + fromUtf8(app.id) + L"] " + app.name + L" — " + app.mechanism);

        AppPresence presence;
        if (app.id == "firefox" && !firefoxDirOption.empty()) {
            const std::wstring exe = joinRegistryPath(firefoxDirOption, L"firefox.exe");
            presence = {fileExists(exe), fileExists(exe) ? exe : L""};
        } else {
            presence = detectPolicyApp(app.id);
        }
        outLine(L"  安装检测: " + (presence.installed
                                      ? (L"已安装: " + presence.path)
                                      : (app.id == "firefox" ? L"未检测到 firefox.exe（仍可用 --firefox-dir 指定目录）"
                                                             : L"未检测到（仍可预先写入注册表策略）")));

        std::wstring firefoxDir;
        if (app.id == "firefox") {
            firefoxDir = firefoxDirOption.empty() ? detectFirefoxDirectory() : firefoxDirOption;
            outLine(L"  Firefox 目录: " + (firefoxDir.empty() ? L"未找到（可用 --firefox-dir 指定）" : firefoxDir));
        }

        FirefoxFileState firefoxState;
        std::wstring firefoxError;
        if (app.id == "firefox" && !firefoxDir.empty()) {
            const std::wstring policyFile = firefoxFilePathForDirectory(firefoxDir);
            try {
                firefoxState = readFirefoxFileState(policyFile);
            } catch (const std::exception& error) {
                firefoxError = fromUtf8(error.what());
            }
        }

        JsonValue appJson = JsonValue::makeObject();
        appJson.set("id", JsonValue::makeString(app.id));
        appJson.set("name", JsonValue::makeString(toUtf8(app.name)));
        appJson.set("mechanism", JsonValue::makeString(toUtf8(app.mechanism)));
        appJson.set("installed", JsonValue::makeBool(presence.installed));
        appJson.set("installPath", presence.installed ? JsonValue::makeString(toUtf8(presence.path)) : JsonValue::makeNull());
        JsonValue policiesJson = JsonValue::makeArray();

        for (const PolicySpec& spec : policySpecs()) {
            if (spec.app != app.id) continue;
            outLine(L"  - " + fromUtf8(spec.name) + L" [" + policyValueTypeName(spec.type) + L"] — " + spec.title);
            outLine(L"      允许值: " + policyAllowedValuesText(spec));
            JsonValue policyJson = JsonValue::makeObject();
            policyJson.set("name", JsonValue::makeString(spec.name));
            policyJson.set("valueType", JsonValue::makeString(toUtf8(policyValueTypeName(spec.type))));
            policyJson.set("configured", JsonValue::makeBool(false));

            if (spec.hiveMode == PolicyHiveMode::FileOnly) {
                if (firefoxDir.empty()) {
                    outLine(L"      当前: 未找到 Firefox 安装目录/策略文件");
                } else if (!firefoxError.empty()) {
                    outLine(L"      当前: 读取 policies.json 失败: " + firefoxError);
                    policyJson.set("error", JsonValue::makeString(toUtf8(firefoxError)));
                } else if (!firefoxState.exists) {
                    outLine(L"      当前: 未找到 " + firefoxFilePathForDirectory(firefoxDir));
                } else {
                    const JsonValue* value = firefoxPolicyField(firefoxState.root, spec.name);
                    const bool configured = value != nullptr;
                    outLine(L"      当前: policies." + fromUtf8(spec.name) + L" = " + jsonValueDisplay(value) +
                            L"（" + firefoxFilePathForDirectory(firefoxDir) + L"）");
                    policyJson.set("configured", JsonValue::makeBool(configured));
                    if (configured) {
                        if (value->type == JsonValue::Type::Bool) {
                            policyJson.set("value", JsonValue::makeString(value->boolean ? "true" : "false"));
                        } else {
                            policyJson.set("value", JsonValue::makeString(value->dump(0)));
                        }
                    }
                }
                if (!firefoxDir.empty()) {
                    policyJson.set("file", JsonValue::makeString(toUtf8(firefoxFilePathForDirectory(firefoxDir))));
                }
            } else {
                const std::vector<RegLocation> locations = locationsForSpec(spec, sandboxRoot);
                JsonValue locationsJson = JsonValue::makeArray();
                bool configured = false;
                for (const RegLocation& location : locations) {
                    const RegValue value = readRegistryValue(location.hive, location.path, fromUtf8(spec.name));
                    if (!value.exists) continue;
                    configured = true;
                    const std::wstring target = registryTargetText(location.hive, location.path, fromUtf8(spec.name));
                    outLine(L"      当前: " + target + L" = " + annotatedRegistryValue(spec, value) + L"（" +
                            registryTypeName(value.type) + L"，" +
                            (location.mode == L"recommended" ? L"Recommended/用户可覆盖" : L"Mandatory/强制") + L"）");
                    JsonValue loc = JsonValue::makeObject();
                    loc.set("hive", JsonValue::makeString(toUtf8(regHiveName(location.hive))));
                    loc.set("path", JsonValue::makeString(toUtf8(location.path)));
                    loc.set("mode", JsonValue::makeString(toUtf8(location.mode)));
                    loc.set("valueName", JsonValue::makeString(spec.name));
                    loc.set("registryType", JsonValue::makeNumber(static_cast<double>(value.type)));
                    loc.set("registryTypeName", JsonValue::makeString(toUtf8(registryTypeName(value.type))));
                    std::wstring valueText;
                    if (value.type == REG_DWORD) {
                        valueText = std::to_wstring(dwordFromData(value.data));
                    } else if (value.type == REG_SZ || value.type == REG_EXPAND_SZ) {
                        valueText = stringFromData(value.data);
                    } else {
                        valueText = registryValueDisplay(value);
                    }
                    loc.set("value", JsonValue::makeString(toUtf8(valueText)));
                    locationsJson.push(std::move(loc));
                }
                if (!configured) {
                    outLine(L"      当前: 未配置");
                }
                policyJson.set("configured", JsonValue::makeBool(configured));
                policyJson.set("locations", std::move(locationsJson));
            }
            policiesJson.push(std::move(policyJson));
        }

        appJson.set("policies", std::move(policiesJson));
        appsJson.push(std::move(appJson));
    }

    root.set("apps", std::move(appsJson));
    writeJsonIfRequested(jsonPath, root);
    if (!jsonPath.empty()) {
        outLine(L"JSON: " + jsonPath);
    }
    return 0;
}

std::wstring resolveFirefoxDirForApply(const std::wstring& option) {
    if (!option.empty()) {
        const std::wstring dir = absolutePath(option);
        std::error_code ec;
        if (!std::filesystem::is_directory(std::filesystem::path(dir), ec) || ec) {
            fail(L"--firefox-dir 指向的目录不存在: " + dir);
        }
        return dir;
    }
    const std::wstring dir = detectFirefoxDirectory();
    if (dir.empty()) {
        fail(L"未找到 Firefox 安装目录；请先安装 Firefox，或用 --firefox-dir 指定包含 firefox.exe 的目录");
    }
    return dir;
}

std::wstring expectedRegistryTypeName(const PolicySpec& spec) {
    return spec.type == PolicyValueType::Dword ? L"REG_DWORD" : L"REG_SZ";
}

ResolvedTarget resolveTarget(const PolicySpec& spec, bool scopeSpecified, const std::string& scope,
                             const std::string& mode, const std::wstring& sandboxRoot,
                             const std::wstring& firefoxDir) {
    ResolvedTarget target;
    target.mode = fromUtf8(mode);
    if (spec.hiveMode == PolicyHiveMode::FileOnly) {
        target.isFile = true;
        target.filePath = firefoxFilePathForDirectory(firefoxDir);
        return target;
    }

    if (spec.hiveMode == PolicyHiveMode::UserOnly && scopeSpecified && scope != "user") {
        fail(L"策略 " + fromUtf8(spec.app) + L"." + fromUtf8(spec.name) +
             L" 按 OneDrive 官方文档位于 HKCU\\SOFTWARE\\Policies\\Microsoft\\OneDrive，不支持 --scope machine");
    }
    if (spec.hiveMode == PolicyHiveMode::MachineOnly && scopeSpecified && scope != "machine") {
        fail(L"策略 " + fromUtf8(spec.app) + L"." + fromUtf8(spec.name) +
             L" 按 OneDrive 官方文档位于 HKLM\\SOFTWARE\\Policies\\Microsoft\\OneDrive，不支持 --scope user；"
             L"自动上传带宽管理与登录前流量策略需要管理员权限");
    }

    if (!sandboxRoot.empty()) {
        target.hive = RegHive::CurrentUser;
        std::wstring base = fromUtf8(mode == "recommended" ? spec.recommendedRegistryPath : spec.registryPath);
        target.registryPath = joinRegistryPath(sandboxRoot, base);
        target.valueName = fromUtf8(spec.name);
        return target;
    }

    switch (spec.hiveMode) {
        case PolicyHiveMode::ByScope:
            target.hive = scope == "machine" ? RegHive::LocalMachine : RegHive::CurrentUser;
            target.registryPath = fromUtf8(mode == "recommended" ? spec.recommendedRegistryPath : spec.registryPath);
            break;
        case PolicyHiveMode::UserOnly:
            target.hive = RegHive::CurrentUser;
            target.registryPath = fromUtf8(spec.registryPath);
            break;
        case PolicyHiveMode::MachineOnly:
            target.hive = RegHive::LocalMachine;
            target.registryPath = fromUtf8(spec.registryPath);
            break;
        case PolicyHiveMode::FileOnly:
            break;
    }
    target.valueName = fromUtf8(spec.name);
    return target;
}

std::string needStringField(const JsonValue& object, const std::string& key, const std::wstring& context) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->type != JsonValue::Type::String) {
        fail(context + L" 缺少字符串字段 " + fromUtf8(key));
    }
    return value->string;
}

bool needBoolField(const JsonValue& object, const std::string& key, const std::wstring& context) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->type != JsonValue::Type::Bool) {
        fail(context + L" 缺少布尔字段 " + fromUtf8(key));
    }
    return value->boolean;
}

double needNumberField(const JsonValue& object, const std::string& key, const std::wstring& context) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->type != JsonValue::Type::Number) {
        fail(context + L" 缺少数值字段 " + fromUtf8(key));
    }
    return value->number;
}

RegHive parseHiveName(const std::string& name) {
    if (name == "HKCU") return RegHive::CurrentUser;
    if (name == "HKLM") return RegHive::LocalMachine;
    fail(L"备份清单中包含未知的注册表根: " + fromUtf8(name));
}

std::vector<ManifestEntry> parseBackupEntries(const JsonValue& manifest, const std::wstring& backupDir) {
    if (manifest.type != JsonValue::Type::Object) {
        fail(L"备份清单顶层必须是 JSON 对象");
    }
    const std::string kind = needStringField(manifest, "kind", L"备份清单");
    if (kind != "policy-backup") {
        fail(L"不是 WindowsPerfAdjuster 策略备份清单（kind=" + fromUtf8(kind) + L"）");
    }
    const JsonValue* entries = manifest.find("entries");
    if (entries == nullptr || entries->type != JsonValue::Type::Array) {
        fail(L"备份清单缺少 entries 数组");
    }

    std::vector<ManifestEntry> result;
    for (size_t i = 0; i < entries->array.size(); ++i) {
        const JsonValue& entry = entries->array[i];
        const std::wstring context = L"备份条目 #" + std::to_wstring(i + 1);
        if (entry.type != JsonValue::Type::Object) {
            fail(context + L" 必须是 JSON 对象");
        }
        const std::string entryKind = needStringField(entry, "kind", context);
        ManifestEntry parsed;
        if (entryKind == "registry") {
            parsed.kind = ManifestEntry::Kind::Registry;
            parsed.hive = parseHiveName(needStringField(entry, "hive", context));
            parsed.path = fromUtf8(needStringField(entry, "path", context));
            parsed.valueName = fromUtf8(needStringField(entry, "valueName", context));
            parsed.existed = needBoolField(entry, "existed", context);
            if (parsed.path.empty() || parsed.valueName.empty()) {
                fail(context + L" 的注册表路径或值名为空");
            }
            if (parsed.existed) {
                parsed.registryType = static_cast<DWORD>(needNumberField(entry, "type", context));
                parsed.registryData = base64Decode(needStringField(entry, "dataBase64", context));
            }
        } else if (entryKind == "file") {
            parsed.kind = ManifestEntry::Kind::File;
            parsed.path = fromUtf8(needStringField(entry, "path", context));
            parsed.existed = needBoolField(entry, "existed", context);
            if (parsed.path.empty()) {
                fail(context + L" 的文件路径为空");
            }
            if (parsed.existed) {
                std::wstring relative = fromUtf8(needStringField(entry, "backupFile", context));
                std::replace(relative.begin(), relative.end(), L'/', L'\\');
                parsed.backupFilePath = joinRegistryPath(backupDir, relative);
                if (!fileExists(parsed.backupFilePath)) {
                    fail(context + L" 的备份文件不存在: " + parsed.backupFilePath);
                }
            }
        } else {
            fail(context + L" 的类型无效: " + fromUtf8(entryKind));
        }
        result.push_back(std::move(parsed));
    }
    return result;
}

JsonValue restoreBackupEntries(const std::vector<ManifestEntry>& entries, bool apply) {
    JsonValue report = JsonValue::makeArray();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        const ManifestEntry& entry = *it;
        JsonValue item = JsonValue::makeObject();
        item.set("existed", JsonValue::makeBool(entry.existed));
        if (entry.kind == ManifestEntry::Kind::Registry) {
            const std::wstring target = registryTargetText(entry.hive, entry.path, entry.valueName);
            if (apply) {
                if (entry.existed) {
                    writeRegistryValue(entry.hive, entry.path, entry.valueName, entry.registryType, entry.registryData);
                } else {
                    deleteRegistryValue(entry.hive, entry.path, entry.valueName);
                }
            }
            item.set("kind", JsonValue::makeString("registry"));
            item.set("hive", JsonValue::makeString(toUtf8(regHiveName(entry.hive))));
            item.set("path", JsonValue::makeString(toUtf8(entry.path)));
            item.set("valueName", JsonValue::makeString(toUtf8(entry.valueName)));
            item.set("target", JsonValue::makeString(toUtf8(target)));
            item.set("action", JsonValue::makeString(entry.existed ? (apply ? "restored" : "would-restore")
                                                                    : (apply ? "deleted" : "would-delete")));
        } else {
            if (apply) {
                if (entry.existed) {
                    const std::string bytes = readFileBytes(entry.backupFilePath);
                    ensureDirectory(parentDirectory(entry.path));
                    writeTextFileUtf8(entry.path, bytes);
                } else {
                    removeFileIfExists(entry.path);
                }
            }
            item.set("kind", JsonValue::makeString("file"));
            item.set("path", JsonValue::makeString(toUtf8(entry.path)));
            item.set("backupFile", JsonValue::makeString(toUtf8(entry.backupFilePath)));
            item.set("action", JsonValue::makeString(entry.existed ? (apply ? "restored" : "would-restore")
                                                                    : (apply ? "deleted" : "would-delete")));
        }
        report.push(std::move(item));
    }
    return report;
}

bool registryMatchesValue(const RegValue& actual, const PolicySpec& spec, const PolicyValue& expected) {
    if (expected.unset) {
        return !actual.exists;
    }
    if (!actual.exists) {
        return false;
    }
    if (spec.type == PolicyValueType::Dword) {
        return actual.type == REG_DWORD && actual.data.size() >= sizeof(DWORD) &&
               dwordFromData(actual.data) == expected.dword;
    }
    if (spec.type == PolicyValueType::String) {
        return actual.type == REG_SZ && stringFromData(actual.data) == expected.text;
    }
    return false;
}

void eraseJsonField(JsonValue& object, const std::string& key) {
    if (object.type != JsonValue::Type::Object) return;
    object.object.erase(std::remove_if(object.object.begin(), object.object.end(),
                                       [&](const std::pair<std::string, JsonValue>& entry) { return entry.first == key; }),
                        object.object.end());
}

JsonValue& ensurePoliciesObject(JsonValue& root) {
    if (root.type != JsonValue::Type::Object) {
        fail(L"policies.json 顶层必须是 JSON 对象");
    }
    JsonValue* policies = root.find("policies");
    if (policies == nullptr) {
        root.set("policies", JsonValue::makeObject());
        policies = root.find("policies");
    }
    if (policies->type != JsonValue::Type::Object) {
        fail(L"policies.json 中的 policies 字段必须是 JSON 对象");
    }
    return *policies;
}

std::wstring createBackupDirectory(const std::wstring& requested) {
    std::wstring dir;
    std::error_code ec;
    if (!requested.empty()) {
        dir = absolutePath(requested);
        if (std::filesystem::exists(std::filesystem::path(dir), ec)) {
            if (ec || !std::filesystem::is_directory(std::filesystem::path(dir), ec)) {
                fail(L"--backup-dir 不是目录: " + dir);
            }
            if (!std::filesystem::is_empty(std::filesystem::path(dir), ec)) {
                fail(L"--backup-dir 必须为空目录或尚不存在，避免覆盖已有备份: " + dir);
            }
        }
        ensureDirectory(dir);
        return dir;
    }

    std::wstring base = getEnvironmentVariable(L"LOCALAPPDATA");
    if (base.empty()) {
        base = absolutePath(L".");
    }
    base = joinRegistryPath(base, L"WindowsPerfAdjuster\\policy-backups");
    ensureDirectory(base);
    dir = joinRegistryPath(base, localTimestamp());
    for (int suffix = 1; fileExists(dir); ++suffix) {
        dir = joinRegistryPath(base, localTimestamp() + L"-" + std::to_wstring(suffix));
    }
    ensureDirectory(dir);
    return dir;
}

}  // namespace

namespace {

void printPolicyApplyHelp() {
    outLine(L"用法: winperf policy apply [--profile <id>]... [--set <app.Policy=value>]... [便捷参数...] [选项]");
    outLine(L"应用厂商策略；默认只显示计划（DRY-RUN），必须显式加 --apply 才会写入。");
    outLine(L"参数详解: winperf policy list --app <edge|chrome|firefox|vscode|onedrive|zoom> 会逐项解释功能、取值与代价。");
    outLine(L"选择策略:");
    outLine(L"  --profile <id>            预设配置档，可重复；见 winperf policy profiles");
    outLine(L"  --app <应用>              不带 --profile/--set 时使用该应用的默认配置档（edge/chrome/firefox/vscode/onedrive/zoom）");
    outLine(L"  --set <app.Policy=value>  逐项设置任意策略，可重复；后出现的值覆盖配置档。value 可用 unset 表示移除");
    outLine(L"  --edge-sleep-timeout <时间>  仅 Edge：设 SleepingTabsTimeout，后台标签页空闲多久后自动休眠。");
    outLine(L"                           允许 30s、5m、15m、30m、1h、2h、3h、6h、12h 或对应官方秒数 30/300/900/1800/3600/7200/10800/21600/43200；");
    outLine(L"                           也接受 min/小时 等单位。单独使用时只写超时（不自动开启休眠）；配 --app edge 会叠加默认配置档。");
    outLine(L"  --chrome-memory-saver <档位> 仅 Chrome：moderate=中度节省(0)、balanced=平衡(1)、maximum=最大节省(2)，");
    outLine(L"                           三档都会同时启用 Memory Saver（HighEfficiencyModeEnabled=1）并写 MemorySaverModeSavings；");
    outLine(L"                           on=只启用且保留已有/未配置挡位，off=关闭并清除挡位，user=移除两项、恢复 Chrome 用户控制。");
    outLine(L"                           便捷参数先于 --set 生效；同一命令后面的 --set 可再覆盖具体策略。");
    outLine(L"范围与模式:");
    outLine(L"  --scope <user|machine>    注册表范围，默认 user(HKCU)；machine 写入 HKLM，通常需要管理员权限。");
    outLine(L"                            OneDrive 部分策略固定 HKCU/HKLM，显式 scope 冲突会报错；Firefox 文件策略忽略该选项。");
    outLine(L"  --mode <mandatory|recommended>  强制策略或推荐策略（仅对支持 Recommended 的策略有效，例如 Edge/Chrome Background/Zoom）。");
    outLine(L"写入与备份:");
    outLine(L"  --apply                   真正写入注册表/策略文件并读回验证；失败时自动尝试回滚。");
    outLine(L"  --dry-run                 显式指定只预览（默认行为）。");
    outLine(L"  --backup-dir <目录>       备份目录；必须为空或不存在。默认 %LOCALAPPDATA%\\WindowsPerfAdjuster\\policy-backups\\<时间戳>");
    outLine(L"  --firefox-dir <目录>      Firefox 安装目录（含 firefox.exe）；写入 <目录>\\distribution\\policies.json");
    outLine(L"  --sandbox-registry <子键> 仅测试/演示：把注册表策略写入 HKCU\\<子键> 而不是真实策略路径；必须以 Software\\WindowsPerfAdjuster\\ 开头");
    outLine(L"  --simulate-registry <文件> 仅测试/演示：把注册表策略写入 JSON 模拟存储，不读写真实注册表，可模拟 HKLM 而无需管理员；");
    outLine(L"                            与 --sandbox-registry 互斥；用于无风险演示和自动化验证");
    outLine(L"  --json <路径>             写出计划/结果的 JSON 报告");
    outLine(L"示例:");
    outLine(L"  winperf policy apply --app edge --scope user");
    outLine(L"  winperf policy apply --app edge --edge-sleep-timeout 5m --scope user --apply");
    outLine(L"  winperf policy apply --profile edge-savings --edge-sleep-timeout 30m --scope user --mode recommended --apply");
    outLine(L"  winperf policy apply --profile edge-savings --scope user --apply");
    outLine(L"  winperf policy apply --app chrome --chrome-memory-saver maximum --scope user --apply");
    outLine(L"  winperf policy apply --profile chrome-low-background --chrome-memory-saver moderate --scope user --apply");
    outLine(L"  winperf policy apply --profile chrome-low-background --set chrome.HardwareAccelerationModeEnabled=0 --scope user --apply");
    outLine(L"  winperf policy apply --profile vscode-managed --set vscode.UpdateMode=start --scope user --apply");
    outLine(L"  winperf policy apply --profile firefox-low-overhead --firefox-dir \"C:\\Program Files\\Mozilla Firefox\" --apply");
    outLine(L"  winperf policy apply --profile onedrive-fixed --set onedrive.UploadBandwidthLimit=2048 --apply");
    outLine(L"  winperf policy apply --profile zoom-bandwidth --set zoom.BandwidthLimitUp=2000 --set zoom.BandwidthLimitDown=2000 --apply");
    outLine(L"  winperf policy apply --profile edge-savings --sandbox-registry Software\\WindowsPerfAdjuster\\Demo --apply");
    outLine(L"  winperf policy list --app firefox   # 查看每个 Firefox 参数到底控制什么、true/false 分别意味着什么");
}

int runPolicyApply(const std::vector<std::wstring>& args) {
    std::string app;
    bool appSpecified = false;
    std::vector<std::wstring> profileIds;
    std::vector<std::wstring> setSpecs;
    std::wstring edgeSleepOption;
    bool edgeSleepSpecified = false;
    std::wstring chromeMemoryOption;
    bool chromeMemorySpecified = false;
    std::string scope = "user";
    bool scopeSpecified = false;
    std::string mode = "mandatory";
    bool modeSpecified = false;
    bool apply = false;
    bool dryRunFlag = false;
    std::wstring backupDirOption;
    std::wstring firefoxDirOption;
    std::wstring sandboxRaw;
    std::wstring simulateRaw;
    std::wstring jsonPath;

    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (args[i] == L"--apply") {
            apply = true;
        } else if (args[i] == L"--dry-run") {
            dryRunFlag = true;
        } else if (takeOption(args, i, L"--profile", value)) {
            profileIds.push_back(value);
        } else if (takeOption(args, i, L"--set", value)) {
            setSpecs.push_back(value);
        } else if (takeOption(args, i, L"--edge-sleep-timeout", value)) {
            edgeSleepOption = value;
            edgeSleepSpecified = true;
        } else if (takeOption(args, i, L"--chrome-memory-saver", value)) {
            chromeMemoryOption = value;
            chromeMemorySpecified = true;
        } else if (takeOption(args, i, L"--app", value)) {
            app = parseAppFilter(value, false);
            appSpecified = true;
        } else if (takeOption(args, i, L"--scope", value)) {
            const std::string lowered = lowerAscii(toUtf8(trim(value)));
            if (lowered != "user" && lowered != "machine") {
                fail(L"--scope 必须是 user 或 machine: " + value);
            }
            scope = lowered;
            scopeSpecified = true;
        } else if (takeOption(args, i, L"--mode", value)) {
            const std::string lowered = lowerAscii(toUtf8(trim(value)));
            if (lowered != "mandatory" && lowered != "recommended") {
                fail(L"--mode 必须是 mandatory 或 recommended: " + value);
            }
            mode = lowered;
            modeSpecified = true;
        } else if (takeOption(args, i, L"--backup-dir", value)) {
            backupDirOption = value;
        } else if (takeOption(args, i, L"--firefox-dir", value)) {
            firefoxDirOption = value;
        } else if (takeOption(args, i, L"--sandbox-registry", value)) {
            sandboxRaw = value;
        } else if (takeOption(args, i, L"--simulate-registry", value)) {
            simulateRaw = value;
        } else if (takeOption(args, i, L"--json", value)) {
            jsonPath = value;
        } else if (args[i] == L"--help" || args[i] == L"-h" || args[i] == L"help") {
            printPolicyApplyHelp();
            return 0;
        } else {
            fail(L"未知的 policy apply 参数: " + args[i]);
        }
    }

    if (apply && dryRunFlag) {
        fail(L"--apply 与 --dry-run 不能同时使用");
    }
    const bool hasDedicatedOption = edgeSleepSpecified || chromeMemorySpecified;
    if (profileIds.empty() && setSpecs.empty()) {
        if (!appSpecified && !hasDedicatedOption) {
            fail(L"policy apply 需要 --profile、--set 或 --app（使用该应用默认配置档）");
        }
        if (appSpecified) {
            const std::string defaultProfile = defaultProfileForApp(app);
            if (defaultProfile.empty()) {
                fail(L"应用没有默认配置档: " + fromUtf8(app));
            }
            profileIds.push_back(fromUtf8(defaultProfile));
        }
    }

    std::vector<SelectedPolicy> selected;
    std::map<std::string, size_t> selectedIndex;
    auto addSelected = [&](const PolicySpec& spec, const std::wstring& rawValue, const std::wstring& source) {
        PolicyValue value;
        std::wstring error;
        if (!canonicalizePolicyValue(spec, rawValue, value, error)) {
            fail(error);
        }
        const std::string key = lowerAscii(spec.app) + "." + lowerAscii(spec.name);
        const auto existing = selectedIndex.find(key);
        if (existing != selectedIndex.end()) {
            selected[existing->second].value = value;
            return;
        }
        selectedIndex[key] = selected.size();
        selected.push_back({&spec, value});
        (void)source;
    };

    for (const std::wstring& profileId : profileIds) {
        const PolicyProfile* profile = findPolicyProfile(toUtf8(profileId));
        if (profile == nullptr) {
            fail(L"未知的配置档: " + profileId + L"；请运行 winperf policy profiles 查看可用配置档");
        }
        if (appSpecified && profile->app != app) {
            fail(L"配置档 " + fromUtf8(profile->id) + L" 属于应用 " + fromUtf8(profile->app) +
                 L"，与 --app " + fromUtf8(app) + L" 不一致");
        }
        for (const PolicySetting& setting : profile->settings) {
            const PolicySpec* spec = findPolicySpec(setting.app, setting.policy);
            if (spec == nullptr) {
                fail(L"配置档 " + fromUtf8(profile->id) + L" 引用了未知策略 " + fromUtf8(setting.app) +
                     L"." + fromUtf8(setting.policy));
            }
            addSelected(*spec, fromUtf8(setting.value), L"profile:" + fromUtf8(profile->id));
        }
    }

    if (edgeSleepSpecified) {
        if (appSpecified && app != "edge") {
            fail(L"--edge-sleep-timeout 仅适用于 Edge，与 --app " + fromUtf8(app) + L" 不匹配");
        }
        const PolicySpec* spec = findPolicySpec("edge", "SleepingTabsTimeout");
        if (spec == nullptr) {
            fail(L"内部错误：策略目录缺少 edge.SleepingTabsTimeout");
        }
        addSelected(*spec, edgeSleepOption, L"--edge-sleep-timeout");
    }

    if (chromeMemorySpecified) {
        if (appSpecified && app != "chrome") {
            fail(L"--chrome-memory-saver 仅适用于 Chrome，与 --app " + fromUtf8(app) + L" 不匹配");
        }
        const PolicySpec* enabledSpec = findPolicySpec("chrome", "HighEfficiencyModeEnabled");
        const PolicySpec* savingsSpec = findPolicySpec("chrome", "MemorySaverModeSavings");
        if (enabledSpec == nullptr || savingsSpec == nullptr) {
            fail(L"内部错误：策略目录缺少 Chrome Memory Saver 策略");
        }
        const std::string choice = lowerAscii(toUtf8(trim(chromeMemoryOption)));
        if (choice == "moderate" || choice == "balanced" || choice == "maximum") {
            const wchar_t* savings = choice == "moderate" ? L"0" : (choice == "balanced" ? L"1" : L"2");
            addSelected(*enabledSpec, L"1", L"--chrome-memory-saver");
            addSelected(*savingsSpec, savings, L"--chrome-memory-saver");
        } else if (choice == "on" || choice == "enable" || choice == "enabled") {
            addSelected(*enabledSpec, L"1", L"--chrome-memory-saver");
        } else if (choice == "off" || choice == "disable" || choice == "disabled") {
            addSelected(*enabledSpec, L"0", L"--chrome-memory-saver");
            addSelected(*savingsSpec, L"unset", L"--chrome-memory-saver");
        } else if (choice == "user" || choice == "default" || choice == "auto" || choice == "unset") {
            addSelected(*enabledSpec, L"unset", L"--chrome-memory-saver");
            addSelected(*savingsSpec, L"unset", L"--chrome-memory-saver");
        } else {
            fail(L"--chrome-memory-saver 的档位无效: " + chromeMemoryOption +
                 L"；可用: moderate、balanced、maximum（启用并设置挡位），on（仅启用），off（关闭并清除挡位），user（移除两项、恢复用户控制）");
        }
    }

    for (const std::wstring& setSpec : setSpecs) {
        const std::wstring text = trim(setSpec);
        const size_t equals = text.find(L'=');
        if (equals == std::wstring::npos) {
            fail(L"--set 需要 app.Policy=value 格式: " + setSpec);
        }
        const std::wstring left = trim(text.substr(0, equals));
        const std::wstring right = trim(text.substr(equals + 1));
        const size_t dot = left.find(L'.');
        if (dot == std::wstring::npos || dot == 0 || dot + 1 >= left.size()) {
            fail(L"--set 需要 app.Policy=value 格式（例如 edge.SleepingTabsEnabled=1）: " + setSpec);
        }
        const std::string setApp = lowerAscii(toUtf8(trim(left.substr(0, dot))));
        const std::string policyName = toUtf8(trim(left.substr(dot + 1)));
        if (appSpecified && setApp != app) {
            fail(L"--set " + left + L" 与应用过滤 --app " + fromUtf8(app) + L" 不一致");
        }
        const PolicySpec* spec = findPolicySpec(setApp, policyName);
        if (spec == nullptr) {
            fail(L"未知的策略 " + left + L"；请运行 winperf policy list --app " + fromUtf8(setApp) + L" 查看可用策略");
        }
        addSelected(*spec, right, L"--set");
    }

    if (selected.empty()) {
        fail(L"没有可应用的策略");
    }

    auto selectedValue = [&](const std::string& wantedApp, const std::string& wantedPolicy) -> const PolicyValue* {
        for (const SelectedPolicy& selection : selected) {
            if (lowerAscii(selection.spec->app) == wantedApp && lowerAscii(selection.spec->name) == lowerAscii(wantedPolicy)) {
                return &selection.value;
            }
        }
        return nullptr;
    };

    const PolicyValue* onedriveAuto = selectedValue("onedrive", "EnableAutomaticUploadBandwidthManagement");
    const PolicyValue* onedrivePercent = selectedValue("onedrive", "AutomaticUploadBandwidthPercentage");
    const PolicyValue* onedriveUpload = selectedValue("onedrive", "UploadBandwidthLimit");
    const bool autoEnabled = onedriveAuto != nullptr && !onedriveAuto->unset && onedriveAuto->dword == 1;
    const bool percentEnabled = onedrivePercent != nullptr && !onedrivePercent->unset;
    const bool fixedUploadEnabled = onedriveUpload != nullptr && !onedriveUpload->unset;
    if (autoEnabled && (percentEnabled || fixedUploadEnabled)) {
        fail(L"OneDrive 策略冲突: EnableAutomaticUploadBandwidthManagement=1 会覆盖百分比/固定上传限制；"
             L"官方文档要求不要同时启用。请二选一，或把自动管理设为 0/ unset。");
    }
    if (percentEnabled && fixedUploadEnabled) {
        fail(L"OneDrive 策略冲突: AutomaticUploadBandwidthPercentage 与 UploadBandwidthLimit 不能同时启用；请二选一。");
    }

    if (mode == "recommended") {
        for (const SelectedPolicy& selection : selected) {
            if (selection.spec->hiveMode != PolicyHiveMode::FileOnly && !selection.spec->supportsRecommended) {
                fail(L"策略 " + fromUtf8(selection.spec->app) + L"." + fromUtf8(selection.spec->name) +
                     L" 不支持 Recommended(推荐)模式；该模式的策略只能使用 --mode mandatory，或移除该策略。");
            }
        }
    }

    if (!simulateRaw.empty() && !sandboxRaw.empty()) {
        fail(L"--simulate-registry 与 --sandbox-registry 不能同时使用");
    }
    const std::wstring simulateRegistryPath = simulateRaw.empty() ? std::wstring{} : absolutePath(simulateRaw);
    if (!simulateRegistryPath.empty()) {
        enableSimulatedRegistry(simulateRegistryPath);
    }
    const std::wstring sandboxRoot = sandboxRaw.empty() ? std::wstring{} : normalizeSandboxRegistry(sandboxRaw);
    const std::string registryBackend = !simulateRegistryPath.empty() ? "simulated" : (!sandboxRoot.empty() ? "sandbox" : "real");
    bool hasFileAction = false;
    for (const SelectedPolicy& selection : selected) {
        if (selection.spec->hiveMode == PolicyHiveMode::FileOnly) hasFileAction = true;
    }
    std::wstring firefoxDir;
    if (hasFileAction) {
        firefoxDir = resolveFirefoxDirForApply(firefoxDirOption);
    }

    std::vector<std::wstring> warnings;
    auto addWarning = [&](const std::wstring& warning) {
        if (std::find(warnings.begin(), warnings.end(), warning) == warnings.end()) {
            warnings.push_back(warning);
        }
    };
    if (hasFileAction) {
        if (scopeSpecified) addWarning(L"Firefox 使用 policies.json 文件策略，--scope 对其不适用（忽略）");
        if (mode == "recommended") addWarning(L"Firefox 使用 policies.json 文件策略，--mode 对其不适用（忽略）");
        if (!fileExists(joinRegistryPath(firefoxDir, L"firefox.exe"))) {
            addWarning(L"Firefox 目录中未找到 firefox.exe，仍会写入 distribution\\policies.json: " + firefoxDir);
        }
    }

    std::vector<ApplyAction> actions;
    for (const SelectedPolicy& selection : selected) {
        ApplyAction action;
        action.selected = selection;
        action.target = resolveTarget(*selection.spec, scopeSpecified, scope, mode, sandboxRoot, firefoxDir);
        actions.push_back(std::move(action));
    }

    bool hasHklm = false;
    for (const ApplyAction& action : actions) {
        if (!action.target.isFile && action.target.hive == RegHive::LocalMachine) hasHklm = true;
    }
    if (hasHklm && sandboxRoot.empty() && simulateRegistryPath.empty()) {
        addWarning(L"计划包含 HKLM 策略（机器范围或 OneDrive 计算机策略），通常需要管理员权限；普通权限会失败并回滚");
    }

    bool hasOneDriveAction = false;
    for (const ApplyAction& action : actions) {
        if (action.selected.spec->app == "onedrive") hasOneDriveAction = true;
    }
    if (hasOneDriveAction) {
        const auto finalOneDriveDword = [&](const std::string& policyName, bool& present, uint32_t& value) {
            for (const ApplyAction& action : actions) {
                if (action.selected.spec->app == "onedrive" &&
                    lowerAscii(action.selected.spec->name) == lowerAscii(policyName)) {
                    present = !action.selected.value.unset;
                    value = present ? action.selected.value.dword : 0;
                    return;
                }
            }
            const PolicySpec* spec = findPolicySpec("onedrive", policyName);
            if (spec == nullptr) {
                present = false;
                value = 0;
                return;
            }
            const ResolvedTarget target = resolveTarget(*spec, false, "user", "mandatory", sandboxRoot, firefoxDir);
            const RegValue current = readRegistryValue(target.hive, target.registryPath, target.valueName);
            present = current.exists && current.type == REG_DWORD;
            value = present ? dwordFromData(current.data) : 0;
        };
        bool autoPresent = false;
        bool percentPresent = false;
        bool uploadPresent = false;
        uint32_t autoValue = 0;
        uint32_t percentValue = 0;
        uint32_t uploadValue = 0;
        finalOneDriveDword("EnableAutomaticUploadBandwidthManagement", autoPresent, autoValue);
        finalOneDriveDword("AutomaticUploadBandwidthPercentage", percentPresent, percentValue);
        finalOneDriveDword("UploadBandwidthLimit", uploadPresent, uploadValue);
        (void)percentValue;
        (void)uploadValue;
        if (autoPresent && autoValue == 1 && (percentPresent || uploadPresent)) {
            fail(L"OneDrive 策略冲突: 应用后 EnableAutomaticUploadBandwidthManagement=1 会与已存在的百分比/固定上传限制同时生效；"
                 L"请在本次命令中同时移除旧限制（例如 --set onedrive.UploadBandwidthLimit=unset、"
                 L"--set onedrive.AutomaticUploadBandwidthPercentage=unset），或把自动管理设为 0/unset。");
        }
        if (percentPresent && uploadPresent) {
            fail(L"OneDrive 策略冲突: 应用后 AutomaticUploadBandwidthPercentage 与 UploadBandwidthLimit 会同时存在；"
                 L"请在同一命令中把其中一个设为 unset。");
        }
    }

    std::map<std::wstring, FirefoxFileState> beforeFileStates;
    for (ApplyAction& action : actions) {
        const PolicySpec& spec = *action.selected.spec;
        if (action.target.isFile) {
            auto it = beforeFileStates.find(action.target.filePath);
            if (it == beforeFileStates.end()) {
                it = beforeFileStates.emplace(action.target.filePath, readFirefoxFileState(action.target.filePath)).first;
            }
            const JsonValue* field = firefoxPolicyField(it->second.root, spec.name);
            action.existedBefore = field != nullptr;
            action.beforeDisplay = jsonValueDisplay(field);
        } else {
            const RegValue current = readRegistryValue(action.target.hive, action.target.registryPath, action.target.valueName);
            action.existedBefore = current.exists;
            action.beforeDisplay = registryValueDisplay(current);
        }
    }

    outLine(L"厂商策略应用计划" + std::wstring(apply ? L"（写入并读回验证）" : L"（DRY-RUN，不写入）"));
    if (!sandboxRoot.empty()) {
        outLine(L"注册表沙箱: HKCU\\" + sandboxRoot + L"（不会触碰真实策略路径）");
    }
    if (!simulateRegistryPath.empty()) {
        outLine(L"注册表模拟存储: " + simulateRegistryPath + L"（不读写真实注册表，可模拟 HKLM）");
    }
    outLine(L"模式: " + std::wstring(mode == "recommended" ? L"recommended（推荐，用户可覆盖）" : L"mandatory（强制）") +
            L"；范围: " + std::wstring(scopeSpecified ? (scope == "machine" ? L"machine（HKLM）" : L"user（HKCU）")
                                                         : L"未显式指定（注册表默认 user，OneDrive 按官方文档的 HKCU/HKLM）"));
    for (size_t i = 0; i < actions.size(); ++i) {
        const ApplyAction& action = actions[i];
        const PolicySpec& spec = *action.selected.spec;
        outLine(L"  [" + std::to_wstring(i + 1) + L"] " + fromUtf8(spec.app) + L"." + fromUtf8(spec.name) + L" = " +
                policyValueDisplay(spec, action.selected.value));
        if (action.target.isFile) {
            outLine(L"      目标: " + action.target.filePath + L" → policies." + fromUtf8(spec.name) + L"（JSON boolean）");
        } else {
            outLine(L"      目标: " + registryTargetText(action.target.hive, action.target.registryPath, action.target.valueName) +
                    L"（" + expectedRegistryTypeName(spec) +
                    (action.target.mode == L"recommended" ? L"，Recommended" : L"") + L"）");
        }
        outLine(L"      当前: " + action.beforeDisplay);
    }
    for (const std::wstring& warning : warnings) {
        outLine(L"注意: " + warning);
    }

    auto buildActionsJson = [&](bool applied) {
        JsonValue array = JsonValue::makeArray();
        for (size_t i = 0; i < actions.size(); ++i) {
            const ApplyAction& action = actions[i];
            const PolicySpec& spec = *action.selected.spec;
            JsonValue item = JsonValue::makeObject();
            item.set("index", JsonValue::makeNumber(static_cast<double>(i + 1)));
            item.set("app", JsonValue::makeString(spec.app));
            item.set("policy", JsonValue::makeString(spec.name));
            item.set("action", JsonValue::makeString(action.selected.value.unset ? "unset" : "set"));
            item.set("value", JsonValue::makeString(toUtf8(policyValueText(spec, action.selected.value))));
            item.set("before", JsonValue::makeString(toUtf8(action.beforeDisplay)));
            item.set("existedBefore", JsonValue::makeBool(action.existedBefore));
            item.set("targetKind", JsonValue::makeString(action.target.isFile ? "file" : "registry"));
            if (action.target.isFile) {
                item.set("filePath", JsonValue::makeString(toUtf8(action.target.filePath)));
                item.set("fileField", JsonValue::makeString("policies." + spec.name));
            } else {
                item.set("hive", JsonValue::makeString(toUtf8(regHiveName(action.target.hive))));
                item.set("path", JsonValue::makeString(toUtf8(action.target.registryPath)));
                item.set("valueName", JsonValue::makeString(toUtf8(action.target.valueName)));
                item.set("registryType", JsonValue::makeString(toUtf8(expectedRegistryTypeName(spec))));
                item.set("mode", JsonValue::makeString(toUtf8(action.target.mode)));
            }
            item.set("verified", JsonValue::makeBool(applied && action.verified));
            array.push(std::move(item));
        }
        return array;
    };

    JsonValue doc = JsonValue::makeObject();
    doc.set("command", JsonValue::makeString("policy apply"));
    doc.set("version", JsonValue::makeString(toUtf8(kVersionText)));
    doc.set("dryRun", JsonValue::makeBool(!apply));
    doc.set("applied", JsonValue::makeBool(false));
    doc.set("scope", scopeSpecified ? JsonValue::makeString(scope) : JsonValue::makeNull());
    doc.set("mode", JsonValue::makeString(mode));
    doc.set("sandboxRegistry", sandboxRoot.empty() ? JsonValue::makeNull() : JsonValue::makeString(toUtf8(sandboxRoot)));
    doc.set("registryBackend", JsonValue::makeString(registryBackend));
    doc.set("simulateRegistry", simulateRegistryPath.empty() ? JsonValue::makeNull() : JsonValue::makeString(toUtf8(simulateRegistryPath)));
    doc.set("firefoxDir", firefoxDir.empty() ? JsonValue::makeNull() : JsonValue::makeString(toUtf8(firefoxDir)));
    doc.set("warnings", [&]() {
        JsonValue warningsJson = JsonValue::makeArray();
        for (const std::wstring& warning : warnings) warningsJson.push(JsonValue::makeString(toUtf8(warning)));
        return warningsJson;
    }());

    if (!apply) {
        doc.set("applied", JsonValue::makeBool(false));
        doc.set("backupDir", JsonValue::makeNull());
        doc.set("manifest", JsonValue::makeNull());
        doc.set("actions", buildActionsJson(false));
        outLine();
        outLine(L"DRY-RUN: 未写入任何注册表或文件。请加 --apply 才会执行并创建备份。");
        writeJsonIfRequested(jsonPath, doc);
        return 0;
    }

    const std::wstring backupDir = createBackupDirectory(backupDirOption);
    const std::wstring manifestPath = joinRegistryPath(backupDir, L"manifest.json");

    JsonValue entriesJson = JsonValue::makeArray();
    std::set<std::wstring> seenRegistry;
    std::set<std::wstring> seenFiles;
    int backupFileIndex = 0;
    for (const ApplyAction& action : actions) {
        if (action.target.isFile) {
            if (!seenFiles.insert(action.target.filePath).second) continue;
            JsonValue entry = JsonValue::makeObject();
            entry.set("kind", JsonValue::makeString("file"));
            entry.set("path", JsonValue::makeString(toUtf8(action.target.filePath)));
            const bool existed = fileExists(action.target.filePath);
            entry.set("existed", JsonValue::makeBool(existed));
            if (existed) {
                ensureDirectory(joinRegistryPath(backupDir, L"files"));
                ++backupFileIndex;
                wchar_t prefix[32];
                swprintf_s(prefix, L"%04d-", backupFileIndex);
                const std::wstring relative = L"files\\" + std::wstring(prefix) + fileNameOf(action.target.filePath);
                const std::string bytes = readFileBytes(action.target.filePath);
                writeTextFileUtf8(joinRegistryPath(backupDir, relative), bytes);
                entry.set("backupFile", JsonValue::makeString(toUtf8(relative)));
            }
            entriesJson.push(std::move(entry));
        } else {
            const std::wstring key = std::wstring(regHiveName(action.target.hive)) + L"|" + action.target.registryPath +
                                     L"|" + action.target.valueName;
            if (!seenRegistry.insert(key).second) continue;
            const RegValue original =
                readRegistryValue(action.target.hive, action.target.registryPath, action.target.valueName);
            JsonValue entry = JsonValue::makeObject();
            entry.set("kind", JsonValue::makeString("registry"));
            entry.set("hive", JsonValue::makeString(toUtf8(regHiveName(action.target.hive))));
            entry.set("path", JsonValue::makeString(toUtf8(action.target.registryPath)));
            entry.set("valueName", JsonValue::makeString(toUtf8(action.target.valueName)));
            entry.set("existed", JsonValue::makeBool(original.exists));
            if (original.exists) {
                entry.set("type", JsonValue::makeNumber(static_cast<double>(original.type)));
                entry.set("dataBase64", JsonValue::makeString(base64Encode(original.data)));
            }
            entriesJson.push(std::move(entry));
        }
    }

    JsonValue manifest = JsonValue::makeObject();
    manifest.set("tool", JsonValue::makeString("WindowsPerfAdjuster"));
    manifest.set("version", JsonValue::makeString(toUtf8(kVersionText)));
    manifest.set("kind", JsonValue::makeString("policy-backup"));
    manifest.set("createdUtc", JsonValue::makeString(nowIso8601Utc()));
    manifest.set("registryBackend", JsonValue::makeString(registryBackend));
    manifest.set("simulateRegistry", simulateRegistryPath.empty() ? JsonValue::makeNull() : JsonValue::makeString(toUtf8(simulateRegistryPath)));
    manifest.set("entries", std::move(entriesJson));
    JsonValue operations = JsonValue::makeArray();
    for (const ApplyAction& action : actions) {
        JsonValue op = JsonValue::makeObject();
        op.set("app", JsonValue::makeString(action.selected.spec->app));
        op.set("policy", JsonValue::makeString(action.selected.spec->name));
        op.set("value", JsonValue::makeString(toUtf8(policyValueText(*action.selected.spec, action.selected.value))));
        op.set("action", JsonValue::makeString(action.selected.value.unset ? "unset" : "set"));
        operations.push(std::move(op));
    }
    manifest.set("operations", std::move(operations));
    writeTextFileUtf8(manifestPath, manifest.dump(2));

    try {
        for (ApplyAction& action : actions) {
            if (action.target.isFile) continue;
            const PolicyValue& value = action.selected.value;
            if (value.unset) {
                deleteRegistryValue(action.target.hive, action.target.registryPath, action.target.valueName);
            } else if (action.selected.spec->type == PolicyValueType::Dword) {
                writeRegistryValue(action.target.hive, action.target.registryPath, action.target.valueName, REG_DWORD,
                                   makeDwordData(value.dword));
            } else {
                writeRegistryValue(action.target.hive, action.target.registryPath, action.target.valueName, REG_SZ,
                                   makeStringData(value.text));
            }
        }
        for (ApplyAction& action : actions) {
            if (action.target.isFile) continue;
            const RegValue actual =
                readRegistryValue(action.target.hive, action.target.registryPath, action.target.valueName);
            if (!registryMatchesValue(actual, *action.selected.spec, action.selected.value)) {
                fail(L"注册表读回验证失败: " + fromUtf8(action.selected.spec->app) + L"." +
                     fromUtf8(action.selected.spec->name) + L" -> " +
                     registryTargetText(action.target.hive, action.target.registryPath, action.target.valueName));
            }
            action.verified = true;
        }

        std::map<std::wstring, std::vector<size_t>> fileGroups;
        for (size_t i = 0; i < actions.size(); ++i) {
            if (actions[i].target.isFile) {
                fileGroups[actions[i].target.filePath].push_back(i);
            }
        }
        for (auto& group : fileGroups) {
            const std::wstring& filePath = group.first;
            FirefoxFileState state = readFirefoxFileState(filePath);
            JsonValue root = state.root;
            JsonValue& policies = ensurePoliciesObject(root);
            for (size_t index : group.second) {
                const PolicySpec& spec = *actions[index].selected.spec;
                if (actions[index].selected.value.unset) {
                    eraseJsonField(policies, spec.name);
                } else {
                    policies.set(spec.name, JsonValue::makeBool(actions[index].selected.value.boolean));
                }
            }
            ensureDirectory(parentDirectory(filePath));
            writeTextFileUtf8(filePath, root.dump(2));
            const FirefoxFileState after = readFirefoxFileState(filePath);
            for (size_t index : group.second) {
                ApplyAction& action = actions[index];
                const PolicySpec& spec = *action.selected.spec;
                const JsonValue* field = firefoxPolicyField(after.root, spec.name);
                const bool matches = action.selected.value.unset
                                         ? field == nullptr
                                         : (field != nullptr && field->type == JsonValue::Type::Bool &&
                                            field->boolean == action.selected.value.boolean);
                if (!matches) {
                    fail(L"Firefox policies.json 读回验证失败: " + fromUtf8(spec.name));
                }
                action.verified = true;
            }
        }
    } catch (const std::exception&) {
        try {
            const auto entries = parseBackupEntries(manifest, backupDir);
            (void)restoreBackupEntries(entries, true);
        } catch (const std::exception& rollbackError) {
            outLine(L"警告: 自动回滚失败，请手动检查备份清单 " + manifestPath + L": " + fromUtf8(rollbackError.what()));
        }
        throw;
    }

    outLine();
    for (size_t i = 0; i < actions.size(); ++i) {
        outLine(L"  [" + std::to_wstring(i + 1) + L"] 已应用并读回验证: " + fromUtf8(actions[i].selected.spec->app) +
                L"." + fromUtf8(actions[i].selected.spec->name) + L" = " +
                policyValueDisplay(*actions[i].selected.spec, actions[i].selected.value));
    }
    outLine(L"备份清单: " + manifestPath);
    outLine(L"回滚命令: winperf policy rollback --backup \"" + backupDir + L"\" --apply");

    doc.set("applied", JsonValue::makeBool(true));
    doc.set("backupDir", JsonValue::makeString(toUtf8(backupDir)));
    doc.set("manifest", JsonValue::makeString(toUtf8(manifestPath)));
    doc.set("actions", buildActionsJson(true));
    writeJsonIfRequested(jsonPath, doc);
    return 0;
}

void printPolicyRollbackHelp() {
    outLine(L"用法: winperf policy rollback --backup <备份目录|manifest.json> [--apply | --dry-run] [--json <路径>]");
    outLine(L"根据 policy apply 生成的备份清单恢复注册表值和 Firefox policies.json；默认只预览，加 --apply 才执行。");
    outLine(L"  --backup <路径>     备份目录，或直接指向 manifest.json");
    outLine(L"  --apply             执行恢复；否则为 DRY-RUN");
    outLine(L"  --json <路径>       写出恢复结果 JSON");
}

int runPolicyRollback(const std::vector<std::wstring>& args) {
    std::wstring backupArgument;
    bool apply = false;
    bool dryRunFlag = false;
    std::wstring jsonPath;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--backup", value)) {
            backupArgument = value;
        } else if (args[i] == L"--apply") {
            apply = true;
        } else if (args[i] == L"--dry-run") {
            dryRunFlag = true;
        } else if (takeOption(args, i, L"--json", value)) {
            jsonPath = value;
        } else if (args[i] == L"--help" || args[i] == L"-h" || args[i] == L"help") {
            printPolicyRollbackHelp();
            return 0;
        } else {
            fail(L"未知的 policy rollback 参数: " + args[i]);
        }
    }
    if (backupArgument.empty()) {
        fail(L"policy rollback 需要 --backup <备份目录|manifest.json>");
    }
    if (apply && dryRunFlag) {
        fail(L"--apply 与 --dry-run 不能同时使用");
    }

    std::wstring manifestPath = absolutePath(backupArgument);
    std::error_code ec;
    if (std::filesystem::is_directory(std::filesystem::path(manifestPath), ec)) {
        manifestPath = joinRegistryPath(manifestPath, L"manifest.json");
    }
    if (!fileExists(manifestPath)) {
        fail(L"找不到备份清单: " + manifestPath);
    }
    const std::wstring backupDir = parentDirectory(manifestPath);
    JsonValue manifest = JsonValue::parse(readFileBytes(manifestPath), toUtf8(manifestPath));
    std::string registryBackend = "real";
    if (const JsonValue* backend = manifest.find("registryBackend");
        backend != nullptr && backend->type == JsonValue::Type::String) {
        registryBackend = backend->string;
    }
    if (registryBackend == "simulated") {
        const JsonValue* simulationFile = manifest.find("simulateRegistry");
        if (simulationFile == nullptr || simulationFile->type != JsonValue::Type::String) {
            fail(L"备份清单标记为模拟注册表，但缺少 simulateRegistry 文件路径");
        }
        enableSimulatedRegistry(fromUtf8(simulationFile->string));
    }
    const std::vector<ManifestEntry> entries = parseBackupEntries(manifest, backupDir);

    outLine(L"策略回滚" + std::wstring(apply ? L"（执行恢复）" : L"（DRY-RUN，不执行）"));
    outLine(L"备份清单: " + manifestPath + L"；条目数: " + std::to_wstring(entries.size()));
    if (!apply) {
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            if (it->kind == ManifestEntry::Kind::Registry) {
                outLine(std::wstring(L"  将") + (it->existed ? L"恢复 " : L"删除 ") +
                        registryTargetText(it->hive, it->path, it->valueName));
            } else {
                outLine(std::wstring(L"  将") + (it->existed ? L"恢复文件 " : L"删除文件 ") + it->path);
            }
        }
        outLine(L"DRY-RUN: 未修改任何内容。加 --apply 执行恢复。");
    }

    JsonValue reportEntries = restoreBackupEntries(entries, apply);
    if (apply) {
        for (const JsonValue& item : reportEntries.array) {
            const JsonValue* kind = item.find("kind");
            const JsonValue* action = item.find("action");
            const JsonValue* target = item.find("target");
            const JsonValue* path = item.find("path");
            const std::wstring verb = action != nullptr && action->string == "restored" ? L"已恢复 " : L"已删除 ";
            const std::wstring what = target != nullptr ? fromUtf8(target->string) : fromUtf8(path->string);
            outLine(L"  " + verb + (kind != nullptr && kind->string == "registry" ? L"注册表 " : L"") + what);
        }
        outLine(L"回滚完成。");
    }

    JsonValue doc = JsonValue::makeObject();
    doc.set("command", JsonValue::makeString("policy rollback"));
    doc.set("version", JsonValue::makeString(toUtf8(kVersionText)));
    doc.set("dryRun", JsonValue::makeBool(!apply));
    doc.set("applied", JsonValue::makeBool(apply));
    doc.set("backupDir", JsonValue::makeString(toUtf8(backupDir)));
    doc.set("manifest", JsonValue::makeString(toUtf8(manifestPath)));
    doc.set("registryBackend", JsonValue::makeString(registryBackend));
    doc.set("entries", std::move(reportEntries));
    writeJsonIfRequested(jsonPath, doc);
    return 0;
}

void printPolicyDemoHelp() {
    outLine(L"用法: winperf policy demo [--app <应用|all>] [--workdir <目录>]");
    outLine(L"安全演示类别 A 厂商策略：使用内置模拟注册表与临时 Firefox 目录，依次应用各应用默认配置档、读回状态并回滚。");
    outLine(L"不会读写真实 HKCU/HKLM 策略，也不会修改真实 Firefox 安装目录；无需管理员权限。");
    outLine(L"  --app <应用|all>     edge、chrome、firefox、vscode、onedrive、zoom 或 all（默认 all）");
    outLine(L"  --workdir <目录>     演示产物根目录，默认相对当前目录的 winperf-policy-demo；每次运行创建独立时间戳子目录");
}

int runPolicyDemo(const std::vector<std::wstring>& args) {
    std::string appFilter;
    std::wstring workdirOption = L"winperf-policy-demo";
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--app", value)) {
            appFilter = parseAppFilter(value, true);
        } else if (takeOption(args, i, L"--workdir", value)) {
            workdirOption = value;
        } else if (args[i] == L"--help" || args[i] == L"-h" || args[i] == L"help") {
            printPolicyDemoHelp();
            return 0;
        } else {
            fail(L"未知的 policy demo 参数: " + args[i]);
        }
    }

    std::vector<std::string> apps;
    if (appFilter.empty()) {
        for (const PolicyAppInfo& app : policyApps()) apps.push_back(app.id);
    } else {
        apps.push_back(appFilter);
    }

    const std::wstring baseDir = absolutePath(workdirOption.empty() ? L"winperf-policy-demo" : workdirOption);
    ensureDirectory(baseDir);
    std::wstring runDir = joinRegistryPath(baseDir, L"run-" + localTimestamp());
    for (int suffix = 1; fileExists(runDir); ++suffix) {
        runDir = joinRegistryPath(baseDir, L"run-" + localTimestamp() + L"-" + std::to_wstring(suffix));
    }
    ensureDirectory(runDir);
    const std::wstring simFile = joinRegistryPath(runDir, L"simulated-registry.json");

    bool includesFirefox = std::find(apps.begin(), apps.end(), "firefox") != apps.end();
    const std::wstring firefoxDir = joinRegistryPath(runDir, L"FirefoxDemo");
    if (includesFirefox) {
        const std::wstring distDir = joinRegistryPath(firefoxDir, L"distribution");
        ensureDirectory(distDir);
        JsonValue root = JsonValue::makeObject();
        JsonValue policies = JsonValue::makeObject();
        JsonValue homepage = JsonValue::makeObject();
        homepage.set("URL", JsonValue::makeString("https://example.invalid"));
        policies.set("Homepage", std::move(homepage));
        root.set("policies", std::move(policies));
        root.set("demo", JsonValue::makeString("preserve me"));
        writeTextFileUtf8(joinRegistryPath(distDir, L"policies.json"), root.dump(2));
    }

    outLine(L"================ 类别 A 厂商策略安全演示 ================");
    outLine(L"演示目录: " + runDir);
    outLine(L"注册表后端: 模拟文件 " + simFile);
    outLine(L"安全说明: 不读写真实 HKCU/HKLM 策略路径，不修改真实 Firefox 安装目录，也不需要管理员权限。");
    outLine(L"将依次应用默认配置档、只读查看读回结果、再按相反顺序回滚。");

    for (const std::string& appId : apps) {
        outLine();
        outLine(L"---------------- 应用 [" + fromUtf8(appId) + L"] 默认配置档 ----------------");
        std::vector<std::wstring> applyArgs = {L"--app", fromUtf8(appId), L"--simulate-registry", simFile,
                                               L"--apply", L"--backup-dir", joinRegistryPath(runDir, L"backup-" + fromUtf8(appId))};
        if (appId == "firefox") {
            applyArgs.push_back(L"--firefox-dir");
            applyArgs.push_back(firefoxDir);
        }
        const int applyCode = runPolicyApply(applyArgs);
        if (applyCode != 0) {
            fail(L"策略演示在应用 " + fromUtf8(appId) + L" 时失败");
        }
    }

    outLine();
    outLine(L"---------------- 只读查看模拟注册表/策略文件读回结果 ----------------");
    std::vector<std::wstring> showArgs = {L"--simulate-registry", simFile};
    if (!appFilter.empty()) {
        showArgs.push_back(L"--app");
        showArgs.push_back(fromUtf8(appFilter));
    }
    if (includesFirefox) {
        showArgs.push_back(L"--firefox-dir");
        showArgs.push_back(firefoxDir);
    }
    const int showCode = runPolicyShow(showArgs);
    if (showCode != 0) {
        fail(L"策略演示的 show 步骤失败");
    }

    outLine();
    outLine(L"---------------- 按相反顺序回滚 ----------------");
    for (auto it = apps.rbegin(); it != apps.rend(); ++it) {
        const int rollbackCode = runPolicyRollback({L"--backup", joinRegistryPath(runDir, L"backup-" + fromUtf8(*it)), L"--apply"});
        if (rollbackCode != 0) {
            fail(L"策略演示在回滚 " + fromUtf8(*it) + L" 时失败；请手动检查 " + runDir);
        }
    }

    outLine();
    outLine(L"================ 策略安全演示完成 ================");
    outLine(L"所有模拟注册表值与临时 Firefox policies.json 已回滚；演示目录保留供检查: " + runDir);
    outLine(L"真实系统策略未被修改。若要应用到真实系统，请使用 winperf policy apply ... --apply 并先审阅 DRY-RUN 计划。");
    return 0;
}

void printPolicyHelp() {
    outLine(L"厂商策略（类别 A）命令");
    outLine(L"这些策略由 Edge、Chrome、Firefox、VS Code、OneDrive、Zoom 自己解释执行，写入官方文档规定的"
            L"注册表路径或 policies.json；不是 Process Lasso 式的外部进程压制。");
    outLine();
    outLine(L"用法: winperf policy <list|profiles|show|apply|rollback|demo> [选项]");
    outLine(L"  list      列出支持的策略并详解功能、允许值、每个取值的含义、生效边界与代价（可用 --app 筛选）");
    outLine(L"  profiles  列出预设配置档及策略值");
    outLine(L"  show      只读查看已安装应用/当前策略值（支持 --json 与沙箱）");
    outLine(L"  apply     预览或应用策略；默认 DRY-RUN，加 --apply 才写入，支持备份、读回验证与自动回滚");
    outLine(L"  rollback  根据备份清单恢复注册表值与 policies.json");
    outLine(L"  demo      安全演示：用模拟注册表和临时 Firefox 目录跑通应用→读回→回滚，不触碰真实策略");
    outLine();
    outLine(L"安全约定:");
    outLine(L"  * policy apply 默认不写入；必须显式 --apply。");
    outLine(L"  * 每次写入先生成 manifest.json 备份；回滚命令始终可用。");
    outLine(L"  * --sandbox-registry 仅用于测试/演示：写入 HKCU\\Software\\WindowsPerfAdjuster\\...，不触碰真实策略路径。");
    outLine(L"  * Firefox 策略文件位于 <firefox.exe 目录>\\distribution\\policies.json；其他应用不写私有配置文件。");
    outLine(L"  * 应用可能需重启/刷新策略才生效；请在 edge://policy、chrome://policy、about:policies 中确认最终生效值。");
    outLine();
    outLine(L"示例:");
    outLine(L"  winperf policy list --app edge");
    outLine(L"  winperf policy list --app firefox");
    outLine(L"  winperf policy show");
    outLine(L"  winperf policy apply --app edge");
    outLine(L"  winperf policy apply --app edge --edge-sleep-timeout 5m --scope user --apply");
    outLine(L"  winperf policy apply --app chrome --chrome-memory-saver maximum --scope user --apply");
    outLine(L"  winperf policy apply --profile edge-savings --scope user --apply");
    outLine(L"  winperf policy rollback --backup <备份目录> --apply");
    outLine();
    outLine(L"各子命令帮助: winperf policy <子命令> --help");
}

}  // namespace

int runPolicyCommand(const std::vector<std::wstring>& args) {
    if (args.empty() || args[0] == L"--help" || args[0] == L"-h" || args[0] == L"help") {
        printPolicyHelp();
        return args.empty() ? 2 : 0;
    }
    const std::string sub = lowerAscii(toUtf8(args[0]));
    const std::vector<std::wstring> rest(args.begin() + 1, args.end());
    if (sub == "list") return runPolicyList(rest);
    if (sub == "profiles") return runPolicyProfiles(rest);
    if (sub == "show") return runPolicyShow(rest);
    if (sub == "apply") return runPolicyApply(rest);
    if (sub == "rollback") return runPolicyRollback(rest);
    if (sub == "demo") return runPolicyDemo(rest);
    fail(L"未知的 policy 子命令: " + args[0] + L"；可用: list、profiles、show、apply、rollback、demo");
}

}  // namespace wp
