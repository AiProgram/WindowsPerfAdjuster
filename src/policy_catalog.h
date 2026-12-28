#pragma once

#include "common.h"

#include <string>
#include <vector>

namespace wp {

enum class PolicyValueType { Dword, String, FirefoxBoolean };
enum class PolicyHiveMode { ByScope, UserOnly, MachineOnly, FileOnly };
enum class PolicyValueKind { Enum, IntRange, Duration };

struct PolicySpec {
    std::string app;
    std::string name;
    std::wstring title;
    PolicyValueType type = PolicyValueType::Dword;
    PolicyHiveMode hiveMode = PolicyHiveMode::ByScope;
    bool supportsRecommended = false;
    PolicyValueKind valueKind = PolicyValueKind::Enum;
    std::vector<std::string> enumValues;
    std::vector<std::wstring> enumLabels;
    int minValue = 0;
    int maxValue = 0;
    bool boolAliases = false;
    std::string registryPath;
    std::string recommendedRegistryPath;
    std::wstring version;
    std::wstring summary;
    std::wstring docsUrl;
    // 面向用户的详细说明：behavior 解释参数实际控制的功能，caveats 说明生效条件与代价，
    // enumDetails 与 enumValues 一一对应；enumAliases 允许为枚举值提供可读别名。
    std::wstring behavior;
    std::wstring caveats;
    std::vector<std::wstring> enumDetails;
    std::vector<std::vector<std::string>> enumAliases;
};

struct PolicyAppInfo {
    std::string id;
    std::wstring name;
    std::wstring mechanism;
    std::wstring description;
    std::wstring notes;
    std::wstring docsUrl;
};

struct PolicySetting {
    std::string app;
    std::string policy;
    std::string value;
};

struct PolicyProfile {
    std::string id;
    std::string app;
    std::wstring title;
    std::wstring description;
    std::vector<PolicySetting> settings;
};

struct ExcludedVendor {
    std::wstring name;
    std::wstring reason;
};

struct PolicyValue {
    bool unset = false;
    uint32_t dword = 0;
    bool boolean = false;
    std::wstring text;
    std::string canonical;
};

struct AppPresence {
    bool installed = false;
    std::wstring path;
};

const std::vector<PolicyAppInfo>& policyApps();
const std::vector<PolicySpec>& policySpecs();
const std::vector<PolicyProfile>& policyProfiles();
const std::vector<ExcludedVendor>& policyExcluded();

const PolicyAppInfo* findPolicyApp(const std::string& id);
const PolicySpec* findPolicySpec(const std::string& app, const std::string& name);
const PolicyProfile* findPolicyProfile(const std::string& id);

std::string defaultProfileForApp(const std::string& app);
std::wstring policyValueTypeName(PolicyValueType type);
std::wstring policyHiveModeName(PolicyHiveMode mode);
std::wstring policyAllowedValuesText(const PolicySpec& spec);
bool canonicalizePolicyValue(const PolicySpec& spec, const std::wstring& raw, PolicyValue& out,
                             std::wstring& error);
std::wstring policyValueText(const PolicySpec& spec, const PolicyValue& value);
std::wstring policyValueLabelFor(const PolicySpec& spec, const std::wstring& canonicalValue);
std::wstring policyValueDisplay(const PolicySpec& spec, const PolicyValue& value);

std::vector<std::wstring> appInstallCandidates(const std::string& app);
AppPresence detectPolicyApp(const std::string& app);
std::wstring detectFirefoxDirectory();

}  // namespace wp
