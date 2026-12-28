#include "winapi.h"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace wp {

namespace {

uint64_t dwordPtrToU64(DWORD_PTR value) {
    return static_cast<uint64_t>(value);
}

uint64_t fileTimeToU64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::wstring normalizedKey(const std::wstring& text) {
    std::wstring key = toLower(trim(text));
    key.erase(std::remove_if(key.begin(), key.end(), [](wchar_t c) {
                  return c == L'-' || c == L'_' || c == L' ' || c == L'\t';
              }),
              key.end());
    return key;
}

}  // namespace

uint32_t processorGroupCount() {
    const WORD count = GetActiveProcessorGroupCount();
    if (count == 0) {
        throwLastError(L"GetActiveProcessorGroupCount");
    }
    return count;
}

uint32_t activeCpuCountAll() {
    const DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (count == 0) {
        throwLastError(L"GetActiveProcessorCount");
    }
    return count;
}

uint32_t activeCpuCountGroup(int group) {
    if (group < 0 || group >= static_cast<int>(processorGroupCount())) {
        fail(L"无效的处理器组: " + std::to_wstring(group));
    }
    const DWORD count = GetActiveProcessorCount(static_cast<WORD>(group));
    if (count == 0) {
        throwLastError(L"GetActiveProcessorCount");
    }
    return count;
}

std::wstring nativeArchitecture() {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    switch (info.wProcessorArchitecture) {
        case PROCESSOR_ARCHITECTURE_ARM64: return L"ARM64";
        case PROCESSOR_ARCHITECTURE_AMD64: return L"x64";
        case PROCESSOR_ARCHITECTURE_INTEL: return L"x86";
        case PROCESSOR_ARCHITECTURE_ARM: return L"ARM";
        case PROCESSOR_ARCHITECTURE_IA64: return L"IA64";
        default: return L"Unknown";
    }
}

bool isArm64Host() {
    return nativeArchitecture() == L"ARM64";
}

Handle openProcess(DWORD pid, DWORD access) {
    HANDLE handle = OpenProcess(access, FALSE, pid);
    if (handle == nullptr) {
        throwWin32((L"OpenProcess(PID " + std::to_wstring(pid) + L")").c_str(), GetLastError());
    }
    return Handle(handle);
}

std::wstring processImagePath(DWORD pid) {
    DWORD access = PROCESS_QUERY_LIMITED_INFORMATION;
    Handle process = openProcess(pid, access);
    return processImagePath(process.get());
}

std::wstring processImagePath(HANDLE process) {
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        DWORD size = static_cast<DWORD>(buffer.size());
        if (QueryFullProcessImageNameW(process, 0, buffer.data(), &size)) {
            return std::wstring(buffer.data(), size);
        }
        const DWORD error = GetLastError();
        if (error != ERROR_INSUFFICIENT_BUFFER) {
            throwWin32(L"QueryFullProcessImageNameW", error);
        }
        buffer.resize(buffer.size() * 2);
    }
}

uint64_t processCreationTime(HANDLE process) {
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(process, &creation, &exit, &kernel, &user)) {
        throwLastError(L"GetProcessTimes");
    }
    return fileTimeToU64(creation);
}

AffinityInfo getAffinity(HANDLE process) {
    DWORD_PTR processMask = 0;
    DWORD_PTR systemMask = 0;
    if (!GetProcessAffinityMask(process, &processMask, &systemMask)) {
        throwLastError(L"GetProcessAffinityMask");
    }
    return {dwordPtrToU64(processMask), dwordPtrToU64(systemMask)};
}

void setAffinity(HANDLE process, uint64_t mask) {
    if (mask == 0) {
        fail(L"亲和性掩码不能为 0（至少需要 1 个逻辑 CPU）");
    }
    if (sizeof(DWORD_PTR) < sizeof(uint64_t) && (mask & 0xFFFFFFFF00000000ULL) != 0) {
        fail(L"32 位构建的亲和性掩码只能覆盖处理器组 0 的前 32 个逻辑 CPU；请使用 x64/ARM64 构建");
    }
    if (!SetProcessAffinityMask(process, static_cast<DWORD_PTR>(mask))) {
        throwLastError(L"SetProcessAffinityMask");
    }
}

std::vector<int> indicesFromMask(uint64_t mask) {
    std::vector<int> indices;
    for (int bit = 0; bit < 64; ++bit) {
        if (mask & (uint64_t{1} << bit)) {
            indices.push_back(bit);
        }
    }
    return indices;
}

std::vector<int> firstIndices(uint64_t mask, size_t count) {
    std::vector<int> indices = indicesFromMask(mask);
    if (indices.size() > count) {
        indices.resize(count);
    }
    return indices;
}

uint64_t buildMask(const std::vector<int>& indices) {
    uint64_t mask = 0;
    for (int index : indices) {
        if (index < 0 || index >= 64) {
            fail(L"CPU 编号超出 Windows 处理器组掩码范围 [0, 63]: " + std::to_wstring(index));
        }
        mask |= uint64_t{1} << index;
    }
    return mask;
}

std::wstring maskRanges(uint64_t mask) {
    const std::vector<int> indices = indicesFromMask(mask);
    if (indices.empty()) {
        return L"(无)";
    }
    std::wostringstream stream;
    size_t i = 0;
    while (i < indices.size()) {
        size_t j = i;
        while (j + 1 < indices.size() && indices[j + 1] == indices[j] + 1) {
            ++j;
        }
        if (i != 0) {
            stream << L",";
        }
        stream << indices[i];
        if (j > i) {
            stream << L"-" << indices[j];
        }
        i = j + 1;
    }
    return stream.str();
}

std::wstring joinInts(const std::vector<int>& values) {
    std::wostringstream stream;
    for (size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            stream << L",";
        }
        stream << values[i];
    }
    return stream.str();
}

int bitCount(uint64_t value) {
    int count = 0;
    while (value != 0) {
        value &= value - 1;
        ++count;
    }
    return count;
}

std::wstring priorityClassName(DWORD priorityClass) {
    switch (priorityClass) {
        case IDLE_PRIORITY_CLASS: return L"Idle";
        case BELOW_NORMAL_PRIORITY_CLASS: return L"Below Normal";
        case NORMAL_PRIORITY_CLASS: return L"Normal";
        case ABOVE_NORMAL_PRIORITY_CLASS: return L"Above Normal";
        case HIGH_PRIORITY_CLASS: return L"High";
        case REALTIME_PRIORITY_CLASS: return L"Realtime";
        default: {
            wchar_t buffer[32];
            swprintf_s(buffer, L"Unknown (0x%lX)", static_cast<unsigned long>(priorityClass));
            return buffer;
        }
    }
}

bool parsePriorityClass(const std::wstring& text, DWORD& priorityClass) {
    const std::wstring key = normalizedKey(text);
    if (key == L"idle") {
        priorityClass = IDLE_PRIORITY_CLASS;
    } else if (key == L"belownormal" || key == L"below") {
        priorityClass = BELOW_NORMAL_PRIORITY_CLASS;
    } else if (key == L"normal") {
        priorityClass = NORMAL_PRIORITY_CLASS;
    } else if (key == L"abovenormal" || key == L"above") {
        priorityClass = ABOVE_NORMAL_PRIORITY_CLASS;
    } else if (key == L"high") {
        priorityClass = HIGH_PRIORITY_CLASS;
    } else {
        return false;
    }
    return true;
}

DWORD getPriorityClass(HANDLE process) {
    const DWORD value = GetPriorityClass(process);
    if (value == 0) {
        throwLastError(L"GetPriorityClass");
    }
    return value;
}

void setPriorityClass(HANDLE process, DWORD priorityClass) {
    if (!SetPriorityClass(process, priorityClass)) {
        throwLastError(L"SetPriorityClass");
    }
}

std::vector<CpuSetInfo> systemCpuSets() {
    ULONG required = 0;
    if (!GetSystemCpuSetInformation(nullptr, 0, &required, nullptr, 0)) {
        const DWORD error = GetLastError();
        if (error != ERROR_INSUFFICIENT_BUFFER) {
            throwWin32(L"GetSystemCpuSetInformation(size)", error);
        }
    }
    if (required == 0) {
        return {};
    }

    std::vector<unsigned char> buffer(static_cast<size_t>(required) + 32);
    ULONG returned = 0;
    if (!GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()),
                                    static_cast<ULONG>(buffer.size()), &returned, nullptr, 0)) {
        throwLastError(L"GetSystemCpuSetInformation");
    }

    std::vector<CpuSetInfo> result;
    size_t offset = 0;
    while (offset + sizeof(DWORD) <= returned) {
        const auto* entry =
            reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buffer.data() + offset);
        if (entry->Size == 0) {
            break;
        }
        if (entry->Type == CpuSetInformation) {
            CpuSetInfo info;
            info.id = entry->CpuSet.Id;
            info.group = entry->CpuSet.Group;
            info.logicalIndex = entry->CpuSet.LogicalProcessorIndex;
            info.coreIndex = entry->CpuSet.CoreIndex;
            info.efficiencyClass = entry->CpuSet.EfficiencyClass;
            result.push_back(info);
        }
        offset += entry->Size;
    }
    return result;
}

std::vector<uint32_t> cpuSetIdsForLogical(const std::vector<CpuSetInfo>& sets,
                                          const std::vector<int>& logicalIndices,
                                          uint16_t group) {
    std::vector<uint32_t> ids;
    for (int logical : logicalIndices) {
        bool found = false;
        for (const CpuSetInfo& info : sets) {
            if (info.group == group && info.logicalIndex == logical) {
                ids.push_back(info.id);
                found = true;
                break;
            }
        }
        if (!found) {
            fail(L"找不到逻辑 CPU " + std::to_wstring(logical) + L" 对应的 CPU Set ID（处理器组 " +
                 std::to_wstring(group) + L"）");
        }
    }
    return ids;
}

std::vector<uint32_t> getDefaultCpuSets(HANDLE process) {
    ULONG required = 0;
    const BOOL first = GetProcessDefaultCpuSets(process, nullptr, 0, &required);
    if (!first) {
        const DWORD error = GetLastError();
        if (error == ERROR_INSUFFICIENT_BUFFER) {
            // Expected: get the required capacity from RequiredIdCount.
        } else if (required == 0 && (error == ERROR_SUCCESS || error == ERROR_NOT_FOUND)) {
            return {};
        } else {
            throwWin32(L"GetProcessDefaultCpuSets(size)", error);
        }
    }
    if (required == 0) {
        return {};
    }

    for (int attempt = 0; attempt < 4; ++attempt) {
        std::vector<ULONG> ids(required);
        ULONG actual = 0;
        if (GetProcessDefaultCpuSets(process, ids.data(), required, &actual)) {
            return std::vector<uint32_t>(ids.begin(), ids.begin() + static_cast<ptrdiff_t>(actual));
        }
        const DWORD error = GetLastError();
        if (error == ERROR_INSUFFICIENT_BUFFER && actual > required) {
            required = actual;
            continue;
        }
        throwWin32(L"GetProcessDefaultCpuSets", error);
    }
    throwWin32(L"GetProcessDefaultCpuSets：缓冲区大小在查询期间持续变化", ERROR_INSUFFICIENT_BUFFER);
}

void setDefaultCpuSets(HANDLE process, const std::vector<uint32_t>& ids) {
    const ULONG* data = ids.empty() ? nullptr : reinterpret_cast<const ULONG*>(ids.data());
    if (!SetProcessDefaultCpuSets(process, data, static_cast<ULONG>(ids.size()))) {
        throwLastError(L"SetProcessDefaultCpuSets");
    }
}

PowerThrottleState getPowerThrottle(HANDLE process) {
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    if (!GetProcessInformation(process, ProcessPowerThrottling, &state, sizeof(state))) {
        throwLastError(L"GetProcessInformation(ProcessPowerThrottling)");
    }
    PowerThrottleState result;
    result.version = state.Version;
    result.controlMask = state.ControlMask;
    result.stateMask = state.StateMask;
    result.executionSpeed =
        (state.ControlMask & PROCESS_POWER_THROTTLING_EXECUTION_SPEED) != 0 &&
        (state.StateMask & PROCESS_POWER_THROTTLING_EXECUTION_SPEED) != 0;
    return result;
}

PowerThrottleState setPowerThrottle(HANDLE process, bool enableExecutionSpeed) {
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask = enableExecutionSpeed ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
    if (!SetProcessInformation(process, ProcessPowerThrottling, &state, sizeof(state))) {
        throwLastError(L"SetProcessInformation(ProcessPowerThrottling)");
    }
    return getPowerThrottle(process);
}

uint32_t getMemoryPriority(HANDLE process) {
    MEMORY_PRIORITY_INFORMATION info{};
    if (!GetProcessInformation(process, ProcessMemoryPriority, &info, sizeof(info))) {
        throwLastError(L"GetProcessInformation(ProcessMemoryPriority)");
    }
    return info.MemoryPriority;
}

void setMemoryPriority(HANDLE process, uint32_t priority) {
    if (priority < 1 || priority > 5) {
        fail(L"内存优先级必须在 1（Very Low）到 5（Normal）之间");
    }
    MEMORY_PRIORITY_INFORMATION info{};
    info.MemoryPriority = priority;
    if (!SetProcessInformation(process, ProcessMemoryPriority, &info, sizeof(info))) {
        throwLastError(L"SetProcessInformation(ProcessMemoryPriority)");
    }
}

std::wstring memoryPriorityName(uint32_t priority) {
    switch (priority) {
        case 1: return L"Very Low (1)";
        case 2: return L"Low (2)";
        case 3: return L"Medium (3)";
        case 4: return L"Below Normal (4)";
        case 5: return L"Normal (5)";
        default: return L"Unknown (" + std::to_wstring(priority) + L")";
    }
}

bool parseMemoryPriority(const std::wstring& text, uint32_t& priority) {
    const std::wstring key = normalizedKey(text);
    if (key == L"verylow" || key == L"1") {
        priority = 1;
    } else if (key == L"low" || key == L"2") {
        priority = 2;
    } else if (key == L"medium" || key == L"3") {
        priority = 3;
    } else if (key == L"belownormal" || key == L"below" || key == L"4") {
        priority = 4;
    } else if (key == L"normal" || key == L"5") {
        priority = 5;
    } else {
        return false;
    }
    return true;
}

MemoryStats getMemoryStats(HANDLE process) {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                              sizeof(counters))) {
        throwLastError(L"GetProcessMemoryInfo");
    }
    MemoryStats stats;
    stats.workingSetBytes = static_cast<uint64_t>(counters.WorkingSetSize);
    stats.privateBytes = static_cast<uint64_t>(counters.PrivateUsage);
    stats.pageFaultCount = static_cast<uint64_t>(counters.PageFaultCount);
    return stats;
}

void trimWorkingSet(HANDLE process) {
    if (!SetProcessWorkingSetSize(process, static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1))) {
        throwLastError(L"SetProcessWorkingSetSize(-1, -1)");
    }
}

double processCpuSeconds(HANDLE process) {
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(process, &creation, &exit, &kernel, &user)) {
        throwLastError(L"GetProcessTimes");
    }
    return static_cast<double>(fileTimeToU64(kernel) + fileTimeToU64(user)) / 10000000.0;
}

Handle createJob() {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
        throwLastError(L"CreateJobObjectW");
    }
    return Handle(job);
}

void setJobKillOnClose(HANDLE job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        throwLastError(L"SetInformationJobObject(JobObjectExtendedLimitInformation)");
    }
}

void assignToJob(HANDLE job, HANDLE process) {
    if (!AssignProcessToJobObject(job, process)) {
        throwLastError(L"AssignProcessToJobObject");
    }
}

void setJobCpuHardCap(HANDLE job, int percent) {
    if (percent < 1 || percent > 100) {
        fail(L"Job CPU 硬上限百分比必须在 1 到 100 之间");
    }
    JOBOBJECT_CPU_RATE_CONTROL_INFORMATION info{};
    info.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
    info.CpuRate = static_cast<DWORD>(percent * 100);
    if (!SetInformationJobObject(job, JobObjectCpuRateControlInformation, &info, sizeof(info))) {
        throwLastError(L"SetInformationJobObject(JobObjectCpuRateControlInformation)");
    }
}

JobCpuInfo queryJobCpu(HANDLE job) {
    JOBOBJECT_CPU_RATE_CONTROL_INFORMATION info{};
    if (!QueryInformationJobObject(job, JobObjectCpuRateControlInformation, &info, sizeof(info), nullptr)) {
        throwLastError(L"QueryInformationJobObject(JobObjectCpuRateControlInformation)");
    }
    JobCpuInfo result;
    result.enabled = (info.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_ENABLE) != 0;
    result.hardCap = (info.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP) != 0;
    result.percent = result.enabled ? static_cast<int>(info.CpuRate / 100) : 0;
    return result;
}

}  // namespace wp
