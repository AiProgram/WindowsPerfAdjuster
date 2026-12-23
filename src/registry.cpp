#include "registry.h"

#include <cstring>
#include <map>
#include <sstream>

#include "json.h"

namespace wp {

namespace {

class RegKey {
public:
    RegKey() = default;
    ~RegKey() { reset(); }
    RegKey(const RegKey&) = delete;
    RegKey& operator=(const RegKey&) = delete;

    HKEY get() const { return key_; }
    HKEY* receive() {
        reset();
        return &key_;
    }
    void reset() {
        if (key_ != nullptr) {
            RegCloseKey(key_);
            key_ = nullptr;
        }
    }

private:
    HKEY key_ = nullptr;
};

HKEY rootKey(RegHive hive) {
    return hive == RegHive::CurrentUser ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
}

struct SimEntry {
    std::wstring hive;
    std::wstring path;
    std::wstring valueName;
    DWORD type = 0;
    std::vector<unsigned char> data;
};

struct SimRegistryState {
    bool enabled = false;
    std::wstring filePath;
    std::map<std::wstring, SimEntry> entries;
};

SimRegistryState& simState() {
    static SimRegistryState state;
    return state;
}

std::wstring simKey(RegHive hive, const std::wstring& path, const std::wstring& valueName) {
    return toLower(std::wstring(regHiveName(hive)) + L"|" + path + L"|" + valueName);
}

void saveSimRegistry() {
    SimRegistryState& state = simState();
    if (!state.enabled) return;
    JsonValue doc = JsonValue::makeObject();
    doc.set("kind", JsonValue::makeString("simulated-registry"));
    doc.set("version", JsonValue::makeNumber(1));
    JsonValue values = JsonValue::makeArray();
    for (const auto& pair : state.entries) {
        const SimEntry& entry = pair.second;
        JsonValue item = JsonValue::makeObject();
        item.set("hive", JsonValue::makeString(toUtf8(entry.hive)));
        item.set("path", JsonValue::makeString(toUtf8(entry.path)));
        item.set("valueName", JsonValue::makeString(toUtf8(entry.valueName)));
        item.set("type", JsonValue::makeNumber(static_cast<double>(entry.type)));
        item.set("dataBase64", JsonValue::makeString(base64Encode(entry.data)));
        values.push(std::move(item));
    }
    doc.set("values", std::move(values));
    ensureDirectory(parentDirectory(state.filePath));
    writeTextFileUtf8(state.filePath, doc.dump(2));
}

void loadSimRegistry() {
    SimRegistryState& state = simState();
    if (!fileExists(state.filePath)) {
        return;
    }
    const JsonValue doc = JsonValue::parse(readFileBytes(state.filePath), toUtf8(state.filePath));
    if (doc.type != JsonValue::Type::Object) {
        fail(L"模拟注册表文件顶层必须是 JSON 对象: " + state.filePath);
    }
    const JsonValue* kind = doc.find("kind");
    if (kind == nullptr || kind->type != JsonValue::Type::String || kind->string != "simulated-registry") {
        fail(L"不是 WindowsPerfAdjuster 模拟注册表文件: " + state.filePath);
    }
    const JsonValue* values = doc.find("values");
    if (values == nullptr || values->type != JsonValue::Type::Array) {
        fail(L"模拟注册表文件缺少 values 数组: " + state.filePath);
    }
    for (const JsonValue& item : values->array) {
        if (item.type != JsonValue::Type::Object) continue;
        const JsonValue* hive = item.find("hive");
        const JsonValue* path = item.find("path");
        const JsonValue* name = item.find("valueName");
        const JsonValue* type = item.find("type");
        const JsonValue* data = item.find("dataBase64");
        if (!hive || !path || !name || !type || !data || hive->type != JsonValue::Type::String ||
            path->type != JsonValue::Type::String || name->type != JsonValue::Type::String ||
            type->type != JsonValue::Type::Number || data->type != JsonValue::Type::String) {
            fail(L"模拟注册表文件包含无效条目: " + state.filePath);
        }
        RegHive parsedHive;
        if (hive->string == "HKCU") {
            parsedHive = RegHive::CurrentUser;
        } else if (hive->string == "HKLM") {
            parsedHive = RegHive::LocalMachine;
        } else {
            fail(L"模拟注册表文件包含未知根键: " + fromUtf8(hive->string));
        }
        SimEntry entry;
        entry.hive = fromUtf8(hive->string);
        entry.path = fromUtf8(path->string);
        entry.valueName = fromUtf8(name->string);
        entry.type = static_cast<DWORD>(type->number);
        entry.data = base64Decode(data->string);
        state.entries[simKey(parsedHive, entry.path, entry.valueName)] = std::move(entry);
    }
}

}  // namespace

void enableSimulatedRegistry(const std::wstring& storePath) {
    SimRegistryState& state = simState();
    state = SimRegistryState{};
    if (storePath.empty()) {
        return;
    }
    state.enabled = true;
    state.filePath = absolutePath(storePath);
    loadSimRegistry();
}

void disableSimulatedRegistry() {
    simState() = SimRegistryState{};
}

bool simulatedRegistryEnabled() {
    return simState().enabled;
}

const wchar_t* regHiveName(RegHive hive) {
    return hive == RegHive::CurrentUser ? L"HKCU" : L"HKLM";
}

const wchar_t* registryTypeName(DWORD type) {
    switch (type) {
        case REG_SZ: return L"REG_SZ";
        case REG_EXPAND_SZ: return L"REG_EXPAND_SZ";
        case REG_DWORD: return L"REG_DWORD";
        case REG_QWORD: return L"REG_QWORD";
        case REG_BINARY: return L"REG_BINARY";
        case REG_MULTI_SZ: return L"REG_MULTI_SZ";
        case REG_NONE: return L"REG_NONE";
        default: return L"REG_UNKNOWN";
    }
}

RegValue readRegistryValue(RegHive hive, const std::wstring& subKey, const std::wstring& valueName) {
    if (simState().enabled) {
        const auto it = simState().entries.find(simKey(hive, subKey, valueName));
        if (it == simState().entries.end()) {
            return {};
        }
        RegValue value;
        value.exists = true;
        value.type = it->second.type;
        value.data = it->second.data;
        return value;
    }
    RegKey key;
    const LSTATUS openStatus =
        RegOpenKeyExW(rootKey(hive), subKey.c_str(), 0, KEY_QUERY_VALUE, key.receive());
    if (openStatus == ERROR_FILE_NOT_FOUND || openStatus == ERROR_PATH_NOT_FOUND) {
        return {};
    }
    if (openStatus != ERROR_SUCCESS) {
        throwWin32((L"RegOpenKeyExW(" + std::wstring(regHiveName(hive)) + L"\\" + subKey + L")").c_str(),
                   static_cast<DWORD>(openStatus));
    }

    DWORD type = REG_NONE;
    DWORD size = 0;
    LSTATUS status = RegQueryValueExW(key.get(), valueName.c_str(), nullptr, &type, nullptr, &size);
    if (status == ERROR_FILE_NOT_FOUND) {
        return {};
    }
    if (status != ERROR_SUCCESS) {
        throwWin32((L"RegQueryValueExW(size) " + valueName).c_str(), static_cast<DWORD>(status));
    }

    RegValue value;
    value.exists = true;
    value.type = type;
    for (int attempt = 0; attempt < 4; ++attempt) {
        value.data.resize(size);
        DWORD actualSize = size;
        BYTE dummy = 0;
        status = RegQueryValueExW(key.get(), valueName.c_str(), nullptr, &type,
                                  value.data.empty() ? &dummy : value.data.data(), &actualSize);
        if (status == ERROR_SUCCESS) {
            value.type = type;
            value.data.resize(actualSize);
            return value;
        }
        if (status == ERROR_MORE_DATA) {
            size = actualSize;
            continue;
        }
        throwWin32((L"RegQueryValueExW(data) " + valueName).c_str(), static_cast<DWORD>(status));
    }
    throwWin32((L"RegQueryValueExW(data) " + valueName + L"：值大小在读取期间持续变化").c_str(), ERROR_MORE_DATA);
}

void writeRegistryValue(RegHive hive, const std::wstring& subKey, const std::wstring& valueName, DWORD type,
                        const std::vector<unsigned char>& data) {
    if (simState().enabled) {
        SimEntry entry;
        entry.hive = regHiveName(hive);
        entry.path = subKey;
        entry.valueName = valueName;
        entry.type = type;
        entry.data = data;
        simState().entries[simKey(hive, subKey, valueName)] = std::move(entry);
        saveSimRegistry();
        return;
    }
    RegKey key;
    const LSTATUS createStatus =
        RegCreateKeyExW(rootKey(hive), subKey.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr,
                        key.receive(), nullptr);
    if (createStatus != ERROR_SUCCESS) {
        throwWin32((L"RegCreateKeyExW(" + std::wstring(regHiveName(hive)) + L"\\" + subKey + L")").c_str(),
                   static_cast<DWORD>(createStatus));
    }
    const BYTE dummy = 0;
    const BYTE* bytes = data.empty() ? &dummy : data.data();
    const LSTATUS setStatus = RegSetValueExW(key.get(), valueName.c_str(), 0, type, bytes,
                                             static_cast<DWORD>(data.size()));
    if (setStatus != ERROR_SUCCESS) {
        throwWin32((L"RegSetValueExW(" + valueName + L")").c_str(), static_cast<DWORD>(setStatus));
    }
}

void deleteRegistryValue(RegHive hive, const std::wstring& subKey, const std::wstring& valueName) {
    if (simState().enabled) {
        if (simState().entries.erase(simKey(hive, subKey, valueName)) > 0) {
            saveSimRegistry();
        }
        return;
    }
    RegKey key;
    const LSTATUS openStatus =
        RegOpenKeyExW(rootKey(hive), subKey.c_str(), 0, KEY_SET_VALUE, key.receive());
    if (openStatus == ERROR_FILE_NOT_FOUND || openStatus == ERROR_PATH_NOT_FOUND) {
        return;
    }
    if (openStatus != ERROR_SUCCESS) {
        throwWin32((L"RegOpenKeyExW(delete " + subKey + L")").c_str(), static_cast<DWORD>(openStatus));
    }
    const LSTATUS deleteStatus = RegDeleteValueW(key.get(), valueName.c_str());
    if (deleteStatus != ERROR_SUCCESS && deleteStatus != ERROR_FILE_NOT_FOUND) {
        throwWin32((L"RegDeleteValueW(" + valueName + L")").c_str(), static_cast<DWORD>(deleteStatus));
    }
}

std::vector<unsigned char> makeDwordData(uint32_t value) {
    std::vector<unsigned char> data(sizeof(DWORD));
    std::memcpy(data.data(), &value, sizeof(DWORD));
    return data;
}

std::vector<unsigned char> makeStringData(const std::wstring& value) {
    std::vector<unsigned char> data((value.size() + 1) * sizeof(wchar_t));
    std::memcpy(data.data(), value.c_str(), (value.size() + 1) * sizeof(wchar_t));
    return data;
}

uint32_t dwordFromData(const std::vector<unsigned char>& data) {
    if (data.size() < sizeof(DWORD)) {
        return 0;
    }
    DWORD value = 0;
    std::memcpy(&value, data.data(), sizeof(DWORD));
    return value;
}

std::wstring stringFromData(const std::vector<unsigned char>& data) {
    if (data.size() < sizeof(wchar_t)) {
        return {};
    }
    const size_t count = data.size() / sizeof(wchar_t);
    std::wstring value;
    value.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        wchar_t c = 0;
        std::memcpy(&c, data.data() + i * sizeof(wchar_t), sizeof(wchar_t));
        if (c == L'\0') {
            break;
        }
        value.push_back(c);
    }
    return value;
}

std::wstring registryValueDisplay(const RegValue& value) {
    if (!value.exists) {
        return L"(未配置)";
    }
    switch (value.type) {
        case REG_DWORD: {
            std::wostringstream stream;
            stream << dwordFromData(value.data) << L" (0x" << std::uppercase << std::hex << dwordFromData(value.data) << L")";
            return stream.str();
        }
        case REG_QWORD: {
            if (value.data.size() < sizeof(uint64_t)) {
                return L"(数据长度无效)";
            }
            uint64_t number = 0;
            std::memcpy(&number, value.data.data(), sizeof(number));
            return std::to_wstring(number);
        }
        case REG_SZ:
        case REG_EXPAND_SZ:
            return L"\"" + stringFromData(value.data) + L"\"";
        case REG_BINARY: {
            std::wostringstream stream;
            stream << L"hex:";
            const size_t limit = value.data.size() < 32 ? value.data.size() : 32;
            for (size_t i = 0; i < limit; ++i) {
                wchar_t buffer[4];
                swprintf_s(buffer, L"%02X", value.data[i]);
                stream << buffer;
            }
            if (value.data.size() > limit) {
                stream << L"...";
            }
            return stream.str();
        }
        default: {
            std::wostringstream stream;
            stream << L"(" << registryTypeName(value.type) << L", " << value.data.size() << L" bytes)";
            return stream.str();
        }
    }
}

}  // namespace wp
