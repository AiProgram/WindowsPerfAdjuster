#pragma once

#include "common.h"

#include <cstdint>
#include <string>
#include <vector>

namespace wp {

enum class RegHive { CurrentUser, LocalMachine };

const wchar_t* regHiveName(RegHive hive);
const wchar_t* registryTypeName(DWORD type);

// File-backed simulated registry used for safe demos/tests. It must be enabled
// before any read/write/delete call; empty path disables it.
void enableSimulatedRegistry(const std::wstring& storePath);
void disableSimulatedRegistry();
bool simulatedRegistryEnabled();

struct RegValue {
    bool exists = false;
    DWORD type = 0;
    std::vector<unsigned char> data;
};

RegValue readRegistryValue(RegHive hive, const std::wstring& subKey, const std::wstring& valueName);
void writeRegistryValue(RegHive hive, const std::wstring& subKey, const std::wstring& valueName, DWORD type,
                        const std::vector<unsigned char>& data);
void deleteRegistryValue(RegHive hive, const std::wstring& subKey, const std::wstring& valueName);

std::vector<unsigned char> makeDwordData(uint32_t value);
std::vector<unsigned char> makeStringData(const std::wstring& value);
uint32_t dwordFromData(const std::vector<unsigned char>& data);
std::wstring stringFromData(const std::vector<unsigned char>& data);
std::wstring registryValueDisplay(const RegValue& value);

}  // namespace wp
