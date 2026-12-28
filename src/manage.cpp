#include "manage.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

#include "process_group.h"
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

struct TargetArgs {
    bool hasPid = false;
    DWORD pid = 0;
    bool hasApp = false;
    std::wstring appName;
    bool includeDescendants = false;
};

struct ApplyPlan {
    bool hasAffinity = false;
    bool hasPriority = false;
    bool hasCpuSets = false;
    bool clearCpuSets = false;
    bool hasThrottle = false;
    bool throttleValue = false;
    bool hasMemoryPriority = false;
    bool trim = false;
    DWORD newPriority = NORMAL_PRIORITY_CLASS;
    uint32_t newMemoryPriority = 5;
    std::vector<int> affinityIndices;
    std::vector<int> cpuSetLogicalIndices;
    uint64_t targetMask = 0;
    std::vector<CpuSetInfo> cpuSets;
    std::vector<uint32_t> targetCpuSetIds;

    bool hasAny() const {
        return hasAffinity || hasPriority || hasCpuSets || clearCpuSets || hasThrottle ||
               hasMemoryPriority || trim;
    }

    // Resolve every target-independent value once before touching any process.
    void finalize() {
        if (hasAffinity) {
            targetMask = buildMask(affinityIndices);
        }
        if (hasCpuSets || clearCpuSets) {
            cpuSets = systemCpuSets();
            if (hasCpuSets) {
                targetCpuSetIds = cpuSetIdsForLogical(cpuSets, cpuSetLogicalIndices, 0);
            }
        }
    }
};

// Empty expectedImageName means the caller selected an exact PID directly; a
// non-empty value identifies a process obtained from a snapshot.
struct ProcessIdentity {
    std::wstring expectedImageName;
    uint64_t expectedCreationTime = 0;
};

void printApplyHelp() {
    outLine(L"用法: winperf apply --pid <PID> [--include-descendants] [操作...]");
    outLine(L"      winperf apply --app <映像名> [--include-descendants] [操作...]");
    outLine(L"目标选择（--pid 与 --app 二选一）:");
    outLine(L"  --pid <PID>                只选择一个进程；加 --include-descendants 时连同其所有后代进程");
    outLine(L"  --app <映像名>             按可执行文件名精确匹配所有现存进程，例如 chrome、chrome.exe 或 msedge.exe");
    outLine(L"                             大小写不敏感，可省略 .exe；不接受路径、通配符或命令行匹配。");
    outLine(L"  --include-descendants      把匹配进程的所有后代进程也加入同一批目标（可跨不同映像名），");
    outLine(L"                             例如浏览器启动的独立名称助手进程；未加时只处理直接匹配项。");
    outLine(L"操作（至少一个；对每个目标执行相同操作，每项都会读回验证）:");
    outLine(L"  --affinity <列表>          设置硬亲和性掩码，例如 0 或 0-2 或 0,2-3（处理器组 0）");
    outLine(L"  --priority <级别>          idle | below-normal | normal | above-normal | high");
    outLine(L"  --cpu-sets <列表>          设置默认 CPU Sets（软亲和性），例如 0,2；清除用 --cpu-sets-clear");
    outLine(L"  --cpu-sets-clear           清除默认 CPU Set 分配");
    outLine(L"  --throttle <on|off>        启用/关闭 ProcessPowerThrottling 执行速度节流");
    outLine(L"  --memory-priority <级别>   very-low | low | medium | below-normal | normal（或 1-5）");
    outLine(L"  --trim-working-set         立即修剪工作集（短时手段；可能增加缺页，勿循环调用）");
    outLine(L"多进程示例:");
    outLine(L"  winperf inspect --app chrome");
    outLine(L"  winperf apply --app chrome --affinity 0-1 --priority below-normal");
    outLine(L"  winperf apply --app msedge --include-descendants --priority below-normal");
    outLine(L"  winperf apply --pid 1234 --include-descendants --affinity 0-1 --priority below-normal");
    outLine(L"说明: 多进程模式先为所有匹配进程拍摄一次快照，再逐进程应用同一组操作并读回验证；");
    outLine(L"      这是尽力而为的批量操作：某个进程失败不会阻止继续处理其他进程，但最终返回非零；");
    outLine(L"      已成功的进程不会自动回滚。它不驻留，也不会自动覆盖操作期间或之后新建的进程。");
    outLine(L"      亲和性掩码是硬限制，优先于 CPU Sets；拒绝设置 Realtime 优先级。");
    outLine(L"      需要对目标具有 PROCESS_SET_INFORMATION / PROCESS_SET_QUOTA 等权限；受保护进程会失败。");
}

void printInspectHelp() {
    outLine(L"用法: winperf inspect --pid <PID> [--include-descendants]");
    outLine(L"      winperf inspect --app <映像名> [--include-descendants]");
    outLine(L"显示目标进程的优先级、亲和性、默认 CPU Sets、内存优先级、电源节流状态、工作集与 CPU 时间。");
    outLine(L"--pid 查看单个进程；--app 按映像名列出所有匹配进程，加 --include-descendants 时连同所有后代。");
    outLine(L"示例: winperf inspect --app chrome");
    outLine(L"      winperf inspect --app msedge --include-descendants");
}

void validateTarget(const TargetArgs& target, const wchar_t* command) {
    if (target.hasPid && target.hasApp) {
        fail(std::wstring(command) + L" 的 --pid 与 --app 不能同时使用，请二选一");
    }
    if (!target.hasPid && !target.hasApp) {
        fail(std::wstring(command) + L" 需要 --pid <PID> 或 --app <映像名>");
    }
}

std::wstring selectionDescription(const TargetArgs& target) {
    std::wstring text;
    if (target.hasPid) {
        text = L"--pid " + std::to_wstring(target.pid);
        text += target.includeDescendants ? L"（含全部后代）" : L"";
    } else {
        text = L"--app " + target.appName;
        if (target.includeDescendants) {
            text += L"（含全部后代）";
        }
    }
    return text;
}

std::vector<ProcessTarget> resolveTargets(const TargetArgs& target) {
    ProcessSelector selector;
    selector.byPid = target.hasPid;
    selector.pid = target.pid;
    selector.imageName = target.appName;
    selector.includeDescendants = target.includeDescendants;

    const std::vector<ProcessInfo> snapshot = snapshotProcesses();
    std::vector<ProcessTarget> targets = selectProcesses(snapshot, selector);
    if (targets.empty()) {
        if (target.hasPid) {
            fail(L"未找到 PID " + std::to_wstring(target.pid) + L" 的运行中进程（可能已退出）");
        }
        fail(L"没有找到映像名为 \"" + target.appName + L"\" 的运行中进程");
    }
    return targets;
}

void inspectProcess(DWORD pid) {
    Handle process = openProcess(pid, kInspectAccess);
    std::wstring image;
    try {
        image = processImagePath(process.get());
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
}

void applyToProcess(DWORD pid, const ProcessIdentity& identity, const ApplyPlan& plan) {
    Handle process = openProcess(pid, kApplyAccess);

    // A PID from an earlier snapshot could already belong to another process.
    // Verify the captured creation time (and image name when readable) before
    // making any change, so PID reuse cannot redirect an operation.
    if (identity.expectedCreationTime != 0) {
        const uint64_t actualCreation = processCreationTime(process.get());
        if (actualCreation != identity.expectedCreationTime) {
            fail(L"目标进程已退出或 PID 已被复用，未执行任何修改");
        }
    }

    std::wstring image;
    bool imageReadable = false;
    try {
        image = processImagePath(process.get());
        imageReadable = true;
    } catch (const std::exception&) {
        image = identity.expectedImageName.empty() ? L"(无法读取映像路径)" : identity.expectedImageName;
    }
    if (!identity.expectedImageName.empty() && imageReadable) {
        const std::wstring actualName = toLower(fileNameOf(image));
        if (actualName != identity.expectedImageName) {
            fail(L"目标进程映像已变为 " + actualName + L"（期望 " + identity.expectedImageName +
                 L"），未执行任何修改");
        }
    } else if (!identity.expectedImageName.empty() && identity.expectedCreationTime == 0) {
        fail(L"无法核实目标进程的映像身份，未执行任何修改");
    }

    outLine(L"目标: " + image + L" (PID " + std::to_wstring(pid) + L")");
    outLine(L"当前优先级: " + priorityClassName(getPriorityClass(process.get())) + L"；当前亲和性: " +
            maskRanges(getAffinity(process.get()).processMask));
    if (plan.hasAffinity && (plan.hasCpuSets || plan.clearCpuSets)) {
        outLine(L"注意: 亲和性掩码是硬限制，会优先于冲突的 CPU Sets 分配。");
    }

    if (plan.hasMemoryPriority) {
        const uint32_t before = getMemoryPriority(process.get());
        setMemoryPriority(process.get(), plan.newMemoryPriority);
        const uint32_t after = getMemoryPriority(process.get());
        if (after != plan.newMemoryPriority) {
            fail(L"内存优先级读回不一致");
        }
        outLine(L"内存优先级: " + memoryPriorityName(before) + L" → " + memoryPriorityName(after) + L"（读回确认）");
    }

    if (plan.hasThrottle) {
        const PowerThrottleState before = getPowerThrottle(process.get());
        const PowerThrottleState after = setPowerThrottle(process.get(), plan.throttleValue);
        if (after.executionSpeed != plan.throttleValue) {
            fail(L"ProcessPowerThrottling 读回不一致");
        }
        outLine(L"执行速度节流: " + std::wstring(before.executionSpeed ? L"on" : L"off") + L" → " +
                std::wstring(after.executionSpeed ? L"on" : L"off") + L"（读回 ControlMask=" +
                hexValue(after.controlMask) + L", StateMask=" + hexValue(after.stateMask) + L"）");
    }

    if (plan.hasCpuSets || plan.clearCpuSets) {
        const std::vector<CpuSetInfo>& sets = plan.cpuSets;
        const std::vector<uint32_t>& targetIds = plan.targetCpuSetIds;
        setDefaultCpuSets(process.get(), targetIds);
        const std::vector<uint32_t> readback = getDefaultCpuSets(process.get());
        if (!sameSet(readback, targetIds)) {
            fail(L"SetProcessDefaultCpuSets 读回不一致");
        }
        outLine(std::wstring(plan.clearCpuSets ? L"清除默认 CPU Sets" : L"默认 CPU Sets") + L": " +
                joinSetDescription(targetIds, sets) + L" → 读回 " + joinSetDescription(readback, sets));
    }

    if (plan.hasPriority) {
        const DWORD before = getPriorityClass(process.get());
        setPriorityClass(process.get(), plan.newPriority);
        const DWORD after = getPriorityClass(process.get());
        if (after != plan.newPriority) {
            fail(L"SetPriorityClass 读回不一致");
        }
        outLine(L"优先级类: " + priorityClassName(before) + L" → " + priorityClassName(after) + L"（读回确认）");
    }

    if (plan.hasAffinity) {
        const uint64_t targetMask = plan.targetMask;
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

    if (plan.trim) {
        const MemoryStats before = getMemoryStats(process.get());
        trimWorkingSet(process.get());
        Sleep(100);
        const MemoryStats after = getMemoryStats(process.get());
        outLine(L"工作集: " + formatBytes(before.workingSetBytes) + L" → " + formatBytes(after.workingSetBytes) +
                L"（私有提交仍为 " + formatBytes(after.privateBytes) +
                L"；修剪是短时手段，可能增加缺页，勿循环调用）");
    }

    outLine(L"操作完成，所有修改均已通过 API 读回确认。");
}

}  // namespace

int runInspectCommand(const std::vector<std::wstring>& args) {
    if (args.empty() || args[0] == L"--help" || args[0] == L"-h") {
        printInspectHelp();
        return args.empty() ? 2 : 0;
    }
    TargetArgs target;
    for (size_t i = 0; i < args.size(); ++i) {
        std::wstring value;
        if (takeOption(args, i, L"--pid", value)) {
            target.pid = parsePid(value);
            target.hasPid = true;
        } else if (takeOption(args, i, L"--app", value)) {
            if (target.hasApp) {
                fail(L"--app 只能指定一次");
            }
            target.appName = normalizeImageName(value);
            target.hasApp = true;
        } else if (args[i] == L"--include-descendants") {
            target.includeDescendants = true;
        } else if (args[i] == L"--help" || args[i] == L"-h") {
            printInspectHelp();
            return 0;
        } else {
            fail(L"未知的 inspect 参数: " + args[i]);
        }
    }
    validateTarget(target, L"inspect");

    if (target.hasPid && !target.includeDescendants) {
        inspectProcess(target.pid);
        return 0;
    }

    const std::vector<ProcessTarget> targets = resolveTargets(target);
    outLine(L"已匹配 " + std::to_wstring(targets.size()) + L" 个目标进程（" + selectionDescription(target) + L"）");
    size_t succeeded = 0;
    size_t failed = 0;
    for (size_t i = 0; i < targets.size(); ++i) {
        if (i != 0) {
            outLine();
        }
        try {
            inspectProcess(targets[i].pid);
            ++succeeded;
        } catch (const std::exception& error) {
            ++failed;
            outLine(L"失败: PID " + std::to_wstring(targets[i].pid) + L" (" + targets[i].imageName + L"): " +
                    fromUtf8(error.what()));
        }
    }
    outLine();
    if (failed != 0) {
        outLine(L"汇总: 共 " + std::to_wstring(targets.size()) + L" 个进程，成功读取 " +
                std::to_wstring(succeeded) + L" 个，失败 " + std::to_wstring(failed) + L" 个。");
        return 1;
    }
    outLine(L"汇总: 共 " + std::to_wstring(targets.size()) + L" 个进程，全部读取成功。");
    return 0;
}

int runApplyCommand(const std::vector<std::wstring>& args) {
    if (args.empty() || args[0] == L"--help" || args[0] == L"-h") {
        printApplyHelp();
        return args.empty() ? 2 : 0;
    }

    TargetArgs target;
    ApplyPlan plan;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& token = args[i];
        std::wstring value;
        if (takeOption(args, i, L"--pid", value)) {
            target.pid = parsePid(value);
            target.hasPid = true;
        } else if (takeOption(args, i, L"--app", value)) {
            if (target.hasApp) {
                fail(L"--app 只能指定一次");
            }
            target.appName = normalizeImageName(value);
            target.hasApp = true;
        } else if (token == L"--include-descendants") {
            target.includeDescendants = true;
        } else if (takeOption(args, i, L"--affinity", value)) {
            const int maskBits = static_cast<int>(sizeof(DWORD_PTR) * 8);
            const int maxCpu = std::min<int>(static_cast<int>(activeCpuCountGroup(0)), maskBits);
            plan.affinityIndices = parseIndexList(value, maxCpu, L"--affinity");
            plan.hasAffinity = true;
        } else if (takeOption(args, i, L"--priority", value)) {
            if (!parsePriorityClass(value, plan.newPriority)) {
                fail(L"不支持或无效的优先级: " + value +
                     L"。可用: idle | below-normal | normal | above-normal | high（为安全起见拒绝 realtime）");
            }
            plan.hasPriority = true;
        } else if (takeOption(args, i, L"--cpu-sets", value)) {
            plan.cpuSetLogicalIndices =
                parseIndexList(value, static_cast<int>(activeCpuCountGroup(0)), L"--cpu-sets");
            plan.hasCpuSets = true;
        } else if (token == L"--cpu-sets-clear") {
            plan.clearCpuSets = true;
        } else if (takeOption(args, i, L"--throttle", value)) {
            if (!parseOnOff(value, plan.throttleValue)) {
                fail(L"--throttle 的取值必须为 on 或 off: " + value);
            }
            plan.hasThrottle = true;
        } else if (takeOption(args, i, L"--memory-priority", value)) {
            if (!parseMemoryPriority(value, plan.newMemoryPriority)) {
                fail(L"--memory-priority 的取值无效: " + value +
                     L"。可用: very-low | low | medium | below-normal | normal（或 1-5）");
            }
            plan.hasMemoryPriority = true;
        } else if (token == L"--trim-working-set" || token == L"--trim") {
            plan.trim = true;
        } else if (token == L"--help" || token == L"-h") {
            printApplyHelp();
            return 0;
        } else {
            fail(L"未知的 apply 参数: " + token);
        }
    }

    validateTarget(target, L"apply");
    if (plan.hasCpuSets && plan.clearCpuSets) {
        fail(L"--cpu-sets 与 --cpu-sets-clear 不能同时使用");
    }
    if (!plan.hasAny()) {
        printApplyHelp();
        return 2;
    }

    plan.finalize();
    if (target.hasPid && !target.includeDescendants) {
        applyToProcess(target.pid, ProcessIdentity{}, plan);
        return 0;
    }

    const std::vector<ProcessTarget> targets = resolveTargets(target);
    outLine(L"已匹配 " + std::to_wstring(targets.size()) + L" 个目标进程（" + selectionDescription(target) + L"）");
    outLine(L"批量设置采用尽力而为策略：逐进程应用相同操作并读回；单个失败不会阻止其他进程。");
    size_t succeeded = 0;
    size_t failed = 0;
    for (size_t i = 0; i < targets.size(); ++i) {
        if (i != 0) {
            outLine();
        }
        ProcessIdentity identity;
        identity.expectedImageName = targets[i].imageName;
        identity.expectedCreationTime = targets[i].creationTime;
        try {
            applyToProcess(targets[i].pid, identity, plan);
            ++succeeded;
        } catch (const std::exception& error) {
            ++failed;
            outLine(L"失败: PID " + std::to_wstring(targets[i].pid) + L" (" + targets[i].imageName + L"): " +
                    fromUtf8(error.what()));
        }
    }

    outLine();
    outLine(L"汇总: 共 " + std::to_wstring(targets.size()) + L" 个进程，成功 " +
            std::to_wstring(succeeded) + L" 个，失败 " + std::to_wstring(failed) + L" 个。");
    outLine(L"提示: 本次只处理枚举时的进程快照，不持续监控或自动设置之后新建的进程。");
    if (failed != 0) {
        outLine(L"部分进程未能设置；已成功的进程保留修改，不会自动回滚。请查看上面的逐进程结果。");
        return 1;
    }
    outLine(L"所有目标进程的修改均已通过 API 读回确认。");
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
    outLine(L"  多进程选择: CreateToolhelp32Snapshot + QueryFullProcessImageNameW（单次快照，不驻留）");
    outLine(L"限制: 当前演示仅在处理器组 0 内设置亲和性和 CPU Sets；多处理器组机器需扩展。");
    outLine(L"      ProcessPowerThrottling 与 CPU Sets 的效果依系统调度/电源状态而异；仅作为提示。");
    return 0;
}

}  // namespace wp
