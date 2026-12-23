#include "manage.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

#include "winapi.h"

namespace wp {

namespace {

constexpr DWORD kInspectAccess = PROCESS_QUERY_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION |
                                 PROCESS_VM_READ;
constexpr DWORD kApplyAccess = PROCESS_SET_INFORMATION | PROCESS_SET_QUOTA |
                               PROCESS_SET_LIMITED_INFORMATION | PROCESS_QUERY_INFORMATION |
                               PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ;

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

std::wstring hexValue(uint64_t value) {
    std::wostringstream stream;
    stream << L"0x" << std::uppercase << std::hex << value;
    return stream.str();
}

DWORD parsePid(const std::wstring& text) {
    if (text.empty() || text.find_first_not_of(L"0123456789") != std::wstring::npos) {
        fail(L"PID 不是有效的十进制正整数: " + text);
    }
    unsigned long long value = 0;
    try {
        value = std::stoull(text);
    } catch (const std::exception&) {
        fail(L"PID 超出范围: " + text);
    }
    if (value == 0 || value > 0xFFFFFFFFULL) {
        fail(L"PID 超出范围: " + text);
    }
    return static_cast<DWORD>(value);
}

std::wstring joinSetDescription(const std::vector<uint32_t>& ids, const std::vector<CpuSetInfo>& sets) {
    if (ids.empty()) {
        return L"（无默认分配，可使用全部 CPU Sets）";
    }
    std::wostringstream stream;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i != 0) {
            stream << L", ";
        }
        stream << L"ID " << ids[i];
        for (const CpuSetInfo& info : sets) {
            if (info.id == ids[i]) {
                stream << L"(CPU " << static_cast<unsigned int>(info.logicalIndex) << L")";
                break;
            }
        }
    }
    return stream.str();
}

bool sameSet(std::vector<uint32_t> a, std::vector<uint32_t> b) {
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

bool parseOnOff(const std::wstring& text, bool& value) {
    const std::wstring key = toLower(trim(text));
    if (key == L"on" || key == L"enable" || key == L"true" || key == L"1") {
        value = true;
        return true;
    }
    if (key == L"off" || key == L"disable" || key == L"false" || key == L"0") {
        value = false;
        return true;
    }
    return false;
}

void printApplyHelp() {
    outLine(L"用法: winperf apply --pid <PID> [操作...]");
    outLine(L"操作（至少一个；可组合，每项都会读回验证）:");
    outLine(L"  --affinity <列表>          设置硬亲和性掩码，例如 0 或 0-2 或 0,2-3（处理器组 0）");
    outLine(L"  --priority <级别>          idle | below-normal | normal | above-normal | high");
    outLine(L"  --cpu-sets <列表>          设置默认 CPU Sets（软亲和性），例如 0,2；清除用 --cpu-sets-clear");
    outLine(L"  --cpu-sets-clear           清除默认 CPU Set 分配");
    outLine(L"  --throttle <on|off>        启用/关闭 ProcessPowerThrottling 执行速度节流");
    outLine(L"  --memory-priority <级别>   very-low | low | medium | below-normal | normal（或 1-5）");
    outLine(L"  --trim-working-set         立即修剪工作集（短时手段；可能增加缺页，勿循环调用）");
    outLine(L"说明: 亲和性掩码是硬限制，优先于 CPU Sets；拒绝设置 Realtime 优先级。");
    outLine(L"      需要对目标具有 PROCESS_SET_INFORMATION / PROCESS_SET_QUOTA 等权限；受保护进程会失败。");
}

void printInspectHelp() {
    outLine(L"用法: winperf inspect --pid <PID>");
    outLine(L"显示目标进程的优先级、亲和性、默认 CPU Sets、内存优先级、电源节流状态、工作集与 CPU 时间。");
}

}  // namespace

int runInspectCommand(const std::vector<std::wstring>& args) {
    if (args.empty() || args[0] == L"--help" || args[0] == L"-h") {
        printInspectHelp();
        return args.empty() ? 2 : 0;
    }
    bool hasPid = false;
    DWORD pid = 0;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--pid", value)) {
            pid = parsePid(value);
            hasPid = true;
        } else if (args[i] == L"--help" || args[i] == L"-h") {
            printInspectHelp();
            return 0;
        } else {
            fail(L"未知的 inspect 参数: " + args[i]);
        }
    }
    if (!hasPid) {
        fail(L"inspect 需要 --pid <PID>");
    }

    Handle process = openProcess(pid, kInspectAccess);
    std::wstring image;
    try {
        image = processImagePath(pid);
    } catch (const std::exception&) {
        image = L"(无法读取映像路径)";
    }
    outLine(L"进程: " + image + L" (PID " + std::to_wstring(pid) + L")");
    outLine(L"优先级类: " + priorityClassName(getPriorityClass(process.get())));
    const AffinityInfo affinity = getAffinity(process.get());
    outLine(L"亲和性: 进程掩码 " + hexValue(affinity.processMask) + L"（" + maskRanges(affinity.processMask) +
            L"）；系统掩码 " + hexValue(affinity.systemMask) + L"（" + maskRanges(affinity.systemMask) + L"）");

    std::vector<CpuSetInfo> sets;
    try {
        sets = systemCpuSets();
        const std::vector<uint32_t> ids = getDefaultCpuSets(process.get());
        outLine(L"默认 CPU Sets: " + joinSetDescription(ids, sets));
    } catch (const std::exception& error) {
        outLine(L"默认 CPU Sets: 读取失败（" + fromUtf8(error.what()) + L"）");
    }

    try {
        const uint32_t priority = getMemoryPriority(process.get());
        outLine(L"内存优先级: " + memoryPriorityName(priority));
    } catch (const std::exception& error) {
        outLine(L"内存优先级: 读取失败（" + fromUtf8(error.what()) + L"）");
    }

    try {
        const PowerThrottleState throttle = getPowerThrottle(process.get());
        outLine(L"执行速度节流: " + std::wstring(throttle.executionSpeed ? L"on" : L"off") +
                L"（Version=" + std::to_wstring(throttle.version) + L", ControlMask=" + hexValue(throttle.controlMask) +
                L", StateMask=" + hexValue(throttle.stateMask) + L"）");
    } catch (const std::exception& error) {
        outLine(L"执行速度节流: 读取失败（" + fromUtf8(error.what()) + L"）");
    }

    try {
        const MemoryStats memory = getMemoryStats(process.get());
        outLine(L"内存: 工作集 " + formatBytes(memory.workingSetBytes) + L"；私有提交 " +
                formatBytes(memory.privateBytes) + L"；累计缺页 " + std::to_wstring(memory.pageFaultCount));
    } catch (const std::exception& error) {
        outLine(L"内存: 读取失败（" + fromUtf8(error.what()) + L"）");
    }

    try {
        outLine(L"累计 CPU 时间: " + formatDouble(processCpuSeconds(process.get()), 3) + L" s");
    } catch (const std::exception& error) {
        outLine(L"累计 CPU 时间: 读取失败（" + fromUtf8(error.what()) + L"）");
    }
    return 0;
}

int runApplyCommand(const std::vector<std::wstring>& args) {
    if (args.empty() || args[0] == L"--help" || args[0] == L"-h") {
        printApplyHelp();
        return args.empty() ? 2 : 0;
    }

    bool hasPid = false;
    bool hasAffinity = false;
    bool hasPriority = false;
    bool hasCpuSets = false;
    bool clearCpuSets = false;
    bool hasThrottle = false;
    bool throttleValue = false;
    bool hasMemoryPriority = false;
    bool trim = false;
    DWORD pid = 0;
    DWORD newPriority = NORMAL_PRIORITY_CLASS;
    uint32_t newMemoryPriority = 5;
    std::vector<int> affinityIndices;
    std::vector<int> cpuSetLogicalIndices;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& token = args[i];
        std::wstring value;
        if (takeOption(args, i, L"--pid", value)) {
            pid = parsePid(value);
            hasPid = true;
        } else if (takeOption(args, i, L"--affinity", value)) {
            const int maskBits = static_cast<int>(sizeof(DWORD_PTR) * 8);
            const int maxCpu = std::min<int>(static_cast<int>(activeCpuCountGroup(0)), maskBits);
            affinityIndices = parseIndexList(value, maxCpu, L"--affinity");
            hasAffinity = true;
        } else if (takeOption(args, i, L"--priority", value)) {
            if (!parsePriorityClass(value, newPriority)) {
                fail(L"不支持或无效的优先级: " + value +
                     L"。可用: idle | below-normal | normal | above-normal | high（为安全起见拒绝 realtime）");
            }
            hasPriority = true;
        } else if (takeOption(args, i, L"--cpu-sets", value)) {
            cpuSetLogicalIndices =
                parseIndexList(value, static_cast<int>(activeCpuCountGroup(0)), L"--cpu-sets");
            hasCpuSets = true;
        } else if (token == L"--cpu-sets-clear") {
            clearCpuSets = true;
        } else if (takeOption(args, i, L"--throttle", value)) {
            if (!parseOnOff(value, throttleValue)) {
                fail(L"--throttle 的取值必须为 on 或 off: " + value);
            }
            hasThrottle = true;
        } else if (takeOption(args, i, L"--memory-priority", value)) {
            if (!parseMemoryPriority(value, newMemoryPriority)) {
                fail(L"--memory-priority 的取值无效: " + value +
                     L"。可用: very-low | low | medium | below-normal | normal（或 1-5）");
            }
            hasMemoryPriority = true;
        } else if (token == L"--trim-working-set" || token == L"--trim") {
            trim = true;
        } else if (token == L"--help" || token == L"-h") {
            printApplyHelp();
            return 0;
        } else {
            fail(L"未知的 apply 参数: " + token);
        }
    }

    if (!hasPid) {
        fail(L"apply 需要 --pid <PID>");
    }
    if (hasCpuSets && clearCpuSets) {
        fail(L"--cpu-sets 与 --cpu-sets-clear 不能同时使用");
    }
    if (!hasAffinity && !hasPriority && !hasCpuSets && !clearCpuSets && !hasThrottle &&
        !hasMemoryPriority && !trim) {
        printApplyHelp();
        return 2;
    }

    Handle process = openProcess(pid, kApplyAccess);
    std::wstring image;
    try {
        image = processImagePath(pid);
    } catch (const std::exception&) {
        image = L"(无法读取映像路径)";
    }
    outLine(L"目标: " + image + L" (PID " + std::to_wstring(pid) + L")");
    outLine(L"当前优先级: " + priorityClassName(getPriorityClass(process.get())) + L"；当前亲和性: " +
            maskRanges(getAffinity(process.get()).processMask));
    if (hasAffinity && (hasCpuSets || clearCpuSets)) {
        outLine(L"注意: 亲和性掩码是硬限制，会优先于冲突的 CPU Sets 分配。");
    }

    if (hasMemoryPriority) {
        const uint32_t before = getMemoryPriority(process.get());
        setMemoryPriority(process.get(), newMemoryPriority);
        const uint32_t after = getMemoryPriority(process.get());
        if (after != newMemoryPriority) {
            fail(L"内存优先级读回不一致");
        }
        outLine(L"内存优先级: " + memoryPriorityName(before) + L" → " + memoryPriorityName(after) + L"（读回确认）");
    }

    if (hasThrottle) {
        const PowerThrottleState before = getPowerThrottle(process.get());
        const PowerThrottleState after = setPowerThrottle(process.get(), throttleValue);
        if (after.executionSpeed != throttleValue) {
            fail(L"ProcessPowerThrottling 读回不一致");
        }
        outLine(L"执行速度节流: " + std::wstring(before.executionSpeed ? L"on" : L"off") + L" → " +
                std::wstring(after.executionSpeed ? L"on" : L"off") + L"（读回 ControlMask=" +
                hexValue(after.controlMask) + L", StateMask=" + hexValue(after.stateMask) + L"）");
    }

    if (hasCpuSets || clearCpuSets) {
        const std::vector<CpuSetInfo> sets = systemCpuSets();
        const std::vector<uint32_t> targetIds =
            clearCpuSets ? std::vector<uint32_t>{}
                         : cpuSetIdsForLogical(sets, cpuSetLogicalIndices, 0);
        setDefaultCpuSets(process.get(), targetIds);
        const std::vector<uint32_t> readback = getDefaultCpuSets(process.get());
        if (!sameSet(readback, targetIds)) {
            fail(L"SetProcessDefaultCpuSets 读回不一致");
        }
        outLine(std::wstring(clearCpuSets ? L"清除默认 CPU Sets" : L"默认 CPU Sets") + L": " +
                joinSetDescription(targetIds, sets) + L" → 读回 " + joinSetDescription(readback, sets));
    }

    if (hasPriority) {
        const DWORD before = getPriorityClass(process.get());
        setPriorityClass(process.get(), newPriority);
        const DWORD after = getPriorityClass(process.get());
        if (after != newPriority) {
            fail(L"SetPriorityClass 读回不一致");
        }
        outLine(L"优先级类: " + priorityClassName(before) + L" → " + priorityClassName(after) + L"（读回确认）");
    }

    if (hasAffinity) {
        const uint64_t targetMask = buildMask(affinityIndices);
        const uint64_t before = getAffinity(process.get()).processMask;
        setAffinity(process.get(), targetMask);
        const uint64_t after = getAffinity(process.get()).processMask;
        if (after != targetMask) {
            fail(L"SetProcessAffinityMask 读回不一致：期望 " + maskRanges(targetMask) + L"，实际 " +
                 maskRanges(after));
        }
        outLine(L"亲和性掩码: " + hexValue(before) + L"（" + maskRanges(before) + L"）→ " + hexValue(after) +
                L"（" + maskRanges(after) + L"）（读回确认）");
    }

    if (trim) {
        const MemoryStats before = getMemoryStats(process.get());
        trimWorkingSet(process.get());
        Sleep(100);
        const MemoryStats after = getMemoryStats(process.get());
        outLine(L"工作集: " + formatBytes(before.workingSetBytes) + L" → " + formatBytes(after.workingSetBytes) +
                L"（私有提交仍为 " + formatBytes(after.privateBytes) +
                L"；修剪是短时手段，可能增加缺页，勿循环调用）");
    }

    outLine(L"操作完成，所有修改均已通过 API 读回确认。");
    return 0;
}

int runInfoCommand(const std::vector<std::wstring>& args) {
    if (!args.empty() && (args[0] == L"--help" || args[0] == L"-h")) {
        outLine(L"用法: winperf info");
        outLine(L"显示本工具运行环境的 CPU 拓扑、可用掩码、CPU Sets 与演示能力。");
        return 0;
    }
    if (!args.empty()) {
        fail(L"info 不接受参数: " + args[0]);
    }

    const AffinityInfo own = getAffinity(GetCurrentProcess());
    outLine(L"WindowsPerfAdjuster " + std::wstring(kVersionText) + L" 环境信息");
    outLine(L"系统架构: " + nativeArchitecture());
    outLine(L"逻辑处理器: " + std::to_wstring(activeCpuCountAll()) + L"（处理器组: " +
            std::to_wstring(processorGroupCount()) + L"）");
    outLine(L"当前进程可用掩码: " + hexValue(own.processMask) + L"（" + maskRanges(own.processMask) + L"，共 " +
            std::to_wstring(bitCount(own.processMask)) + L" 个逻辑 CPU）");
    try {
        const std::vector<CpuSetInfo> sets = systemCpuSets();
        outLine(L"系统 CPU Sets: " + std::to_wstring(sets.size()) + L" 个");
        for (const CpuSetInfo& info : sets) {
            if (processorGroupCount() == 1 || info.group == 0) {
                outLine(L"  ID " + std::to_wstring(info.id) + L" -> 处理器组 " + std::to_wstring(info.group) +
                        L", CPU " + std::to_wstring(info.logicalIndex) + L", 核心 " + std::to_wstring(info.coreIndex) +
                        L", 能效类 " + std::to_wstring(info.efficiencyClass));
            }
        }
    } catch (const std::exception& error) {
        outLine(L"系统 CPU Sets: 读取失败（" + fromUtf8(error.what()) + L"）");
    }
    outLine(L"");
    outLine(L"可用演示机制:");
    outLine(L"  硬亲和性: SetProcessAffinityMask");
    outLine(L"  软亲和性: SetProcessDefaultCpuSets / SetProcessDefaultCpuSetMasks");
    outLine(L"  优先级:   SetPriorityClass");
    outLine(L"  Job 限额: CreateJobObject / SetInformationJobObject");
    outLine(L"  内存提示: ProcessMemoryPriority / SetProcessWorkingSetSize");
    outLine(L"  电源提示: ProcessPowerThrottling（仅公开执行速度位）");
    outLine(L"限制: 当前演示仅在处理器组 0 内设置亲和性和 CPU Sets；多处理器组机器需扩展。");
    outLine(L"      ProcessPowerThrottling 与 CPU Sets 的效果依系统调度/电源状态而异；仅作为提示。");
    return 0;
}

}  // namespace wp
