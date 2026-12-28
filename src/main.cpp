#include "common.h"

#include <exception>
#include <string>
#include <vector>

#include "demos.h"
#include "manage.h"
#include "policy.h"
#include "worker.h"

namespace {

void printHelp() {
    wp::outLine(std::wstring(L"WindowsPerfAdjuster ") + wp::kVersionText +
                L" — Windows 进程性能调优演示（CLI）");
    wp::outLine();
    wp::outLine(L"用法: winperf <命令> [参数]");
    wp::outLine(L"命令:");
    wp::outLine(L"  demo <affinity|cpusets|job|limiter|priority|memory|power|all> [选项]");
    wp::outLine(L"      运行受控对比实验并输出前后指标；demo all 运行全部并汇总。");
    wp::outLine(L"  apply (--pid <PID> | --app <映像名>) [--include-descendants] [操作...]");
    wp::outLine(L"      对单个进程、按映像名匹配的全部进程（如 Chrome 的所有 chrome.exe）或进程树");
    wp::outLine(L"      统一设置亲和性、优先级、CPU Sets、电源/内存提示或修剪工作集；每项修改用 API 读回验证。");
    wp::outLine(L"  inspect (--pid <PID> | --app <映像名>) [--include-descendants]");
    wp::outLine(L"      查看单个进程或多进程目标当前的优先级、亲和性、CPU Sets、节流与内存状态");
    wp::outLine(L"  info                    显示当前环境、CPU 拓扑与 CPU Sets");
    wp::outLine(L"  policy <list|profiles|show|apply|rollback|demo>");
    wp::outLine(L"      类别 A 厂商策略：Edge、Chrome、Firefox、VS Code、OneDrive、Zoom 的官方配置；");
    wp::outLine(L"      默认只预览，必须加 --apply 才写入，支持备份与回滚；policy demo 可在模拟环境安全演示。");
    wp::outLine(L"  worker <cpu|memory|latency> ...  内部工作负载进程（由 demo 自动调用）");
    wp::outLine();
    wp::outLine(L"常用示例:");
    wp::outLine(L"  winperf demo affinity");
    wp::outLine(L"  winperf demo all --json report.json");
    wp::outLine(L"  winperf inspect --pid 1234");
    wp::outLine(L"  winperf apply --pid 1234 --affinity 0 --priority below-normal");
    wp::outLine(L"  winperf inspect --app chrome");
    wp::outLine(L"  winperf apply --app chrome --affinity 0-1 --priority below-normal");
    wp::outLine(L"  winperf apply --app chrome --include-descendants --priority below-normal");
    wp::outLine(L"  winperf policy list --app edge");
    wp::outLine(L"  winperf policy apply --profile edge-savings --scope user --apply");
    wp::outLine(L"  winperf policy demo");
    wp::outLine();
    wp::outLine(L"说明:");
    wp::outLine(L"  * 目标系统: Windows 10 1709+（CPU Sets 与电源节流需要 Windows 10）。");
    wp::outLine(L"  * 只使用公开 Win32 API；不注入、不改写目标内存、不写 IFEO 持久化规则、不设置 Realtime 优先级。");
    wp::outLine(L"  * 需要管理员权限的操作在普通权限下会返回明确错误；受保护/反作弊进程可能拒绝修改。");
    wp::outLine(L"  * 演示仅在处理器组 0 内设置亲和性/CPU Sets；更多处理器组需使用 CPU Set Masks 扩展。");
    wp::outLine(L"  * demo / apply / inspect 属于类别 B 运行时调优：是外部 API 调度操作，不是应用厂商支持策略，");
    wp::outLine(L"    应作为短时、可回滚的例外使用。");
    wp::outLine(L"  * apply/inspect 的 --app 与 --include-descendants 只处理一次进程快照；不驻留，不自动设置之后新建的进程。");
    wp::outLine(L"    批量 apply 逐进程尽力执行：失败项不阻止其余进程，但退出码非零；已成功项不会自动回滚。");
    wp::outLine(L"  * policy 属于类别 A 厂商策略：由应用自己解释执行。真实写入必须显式 --apply，先创建备份并读回验证；");
    wp::outLine(L"    可先用 --simulate-registry 或 --sandbox-registry 做无风险演练。");
    wp::outLine();
    wp::outLine(L"各子命令帮助: winperf demo --help | winperf apply --help | winperf inspect --help | winperf policy --help");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        std::vector<std::wstring> args;
        for (int i = 1; i < argc; ++i) {
            args.emplace_back(argv[i]);
        }
        if (args.empty() || args[0] == L"--help" || args[0] == L"-h" || args[0] == L"help") {
            printHelp();
            return 0;
        }
        if (args[0] == L"--version" || args[0] == L"version") {
            wp::outLine(std::wstring(L"WindowsPerfAdjuster ") + wp::kVersionText);
            return 0;
        }

        const std::wstring command = wp::toLower(args[0]);
        std::vector<std::wstring> rest(args.begin() + 1, args.end());
        if (command == L"demo") {
            return wp::runDemoCommand(rest);
        }
        if (command == L"apply") {
            return wp::runApplyCommand(rest);
        }
        if (command == L"inspect") {
            return wp::runInspectCommand(rest);
        }
        if (command == L"info") {
            return wp::runInfoCommand(rest);
        }
        if (command == L"policy") {
            return wp::runPolicyCommand(rest);
        }
        if (command == L"worker") {
            return wp::runWorker(rest);
        }

        wp::outLine(L"错误: 未知命令 " + args[0]);
        wp::outLine();
        printHelp();
        return 2;
    } catch (const std::exception& error) {
        wp::outLine(std::wstring(L"错误: ") + wp::fromUtf8(error.what()));
        return 1;
    }
}
