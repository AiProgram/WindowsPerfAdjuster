#include "demos.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iomanip>
#include <map>
#include <memory>
#include <sstream>
#include <thread>

#include "child_process.h"
#include "winapi.h"

namespace wp {

namespace {

constexpr double kSettleSeconds = 0.30;

double qpcFrequency() {
    static const double frequency = []() {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return static_cast<double>(value.QuadPart);
    }();
    return frequency;
}

long long qpcNow() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

double secondsBetween(long long start, long long end) {
    return static_cast<double>(end - start) / qpcFrequency();
}

double percentChange(double before, double after) {
    if (std::fabs(before) < 1e-12) {
        return 0.0;
    }
    return (after - before) / before * 100.0;
}

std::wstring signedPercent(double value) {
    const std::wstring number = formatDouble(value, 1);
    if (value > 0.0) {
        return L"+" + number + L"%";
    }
    return number + L"%";
}

std::wstring hexValue(uint64_t value) {
    wchar_t buffer[32];
    swprintf_s(buffer, L"0x%llX", static_cast<unsigned long long>(value));
    return buffer;
}

std::wstring workerOption(const wchar_t* name, int value) {
    return std::wstring(name) + L"=" + std::to_wstring(value);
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

int parseInt(const std::wstring& text, const std::wstring& name, int minimum, int maximum) {
    try {
        size_t used = 0;
        const long long value = std::stoll(text, &used, 10);
        if (used != text.size() || value < minimum || value > maximum) {
            fail(L"参数 " + name + L" 的取值无效: " + text);
        }
        return static_cast<int>(value);
    } catch (const std::invalid_argument&) {
        fail(L"参数 " + name + L" 的取值无效: " + text);
    } catch (const std::out_of_range&) {
        fail(L"参数 " + name + L" 的取值超出范围: " + text);
    }
}

double parseDouble(const std::wstring& text, const std::wstring& name, double minimum, double maximum) {
    try {
        size_t used = 0;
        const double value = std::stod(text, &used);
        if (used != text.size() || !std::isfinite(value) || value < minimum || value > maximum) {
            fail(L"参数 " + name + L" 的取值无效: " + text);
        }
        return value;
    } catch (const std::invalid_argument&) {
        fail(L"参数 " + name + L" 的取值无效: " + text);
    } catch (const std::out_of_range&) {
        fail(L"参数 " + name + L" 的取值超出范围: " + text);
    }
}

struct CpuMeasure {
    double cores = 0.0;
    double systemPercent = 0.0;
    double wallSeconds = 0.0;
};

CpuMeasure measureCpu(HANDLE process, double seconds) {
    const double cpuStart = processCpuSeconds(process);
    const long long wallStart = qpcNow();
    Sleep(static_cast<DWORD>(std::max(50.0, seconds * 1000.0)));
    const long long wallEnd = qpcNow();
    const double cpuEnd = processCpuSeconds(process);

    CpuMeasure result;
    result.wallSeconds = secondsBetween(wallStart, wallEnd);
    result.cores = (cpuEnd - cpuStart) / result.wallSeconds;
    result.systemPercent = result.cores / static_cast<double>(activeCpuCountAll()) * 100.0;
    return result;
}

std::wstring cpuSummary(const CpuMeasure& measure) {
    return formatDouble(measure.systemPercent, 1) + L"% 总CPU（" + formatDouble(measure.cores, 2) + L" 核）";
}

void expectReady(ChildProcess& child) {
    const std::string line = child.readLine(5000);
    if (line.rfind("READY", 0) == 0) {
        return;
    }
    if (line.rfind("ERROR", 0) == 0) {
        fail(L"工作进程启动失败: " + fromUtf8(line));
    }
    fail(L"工作进程握手失败，收到: " + fromUtf8(line));
}

std::unique_ptr<ChildProcess> launchGated(const std::vector<std::wstring>& workerArgs,
                                          const std::function<void(ChildProcess&)>& configure) {
    std::vector<std::wstring> args;
    args.push_back(L"worker");
    args.insert(args.end(), workerArgs.begin(), workerArgs.end());
    auto child = std::make_unique<ChildProcess>(args);
    const std::string hello = child->readLine(5000);
    if (hello != "INIT") {
        if (hello.rfind("ERROR", 0) == 0) {
            fail(L"工作进程初始化失败: " + fromUtf8(hello));
        }
        fail(L"工作进程握手失败，收到: " + fromUtf8(hello));
    }
    if (configure) {
        configure(*child);
    }
    child->sendLine("GO");
    return child;
}

void stopWorker(std::unique_ptr<ChildProcess>& child) {
    if (!child) {
        return;
    }
    child->closeInput();
    if (!child->waitForExit(3000)) {
        child->terminate();
        child->waitForExit(2000);
    }
    child.reset();
}

std::map<std::string, double> parseKeyValues(const std::string& line, const std::string& prefix) {
    if (line.rfind(prefix, 0) != 0) {
        fail(L"工作进程返回了意外消息: " + fromUtf8(line));
    }
    std::map<std::string, double> values;
    std::istringstream stream(line.substr(prefix.size()));
    std::string token;
    while (stream >> token) {
        const size_t equals = token.find('=');
        if (equals == std::string::npos || equals == 0 || equals + 1 >= token.size()) {
            continue;
        }
        try {
            values[token.substr(0, equals)] = std::stod(token.substr(equals + 1));
        } catch (const std::exception&) {
            fail(L"无法解析工作进程指标: " + fromUtf8(token));
        }
    }
    return values;
}

double metric(const std::map<std::string, double>& values, const std::string& key) {
    const auto it = values.find(key);
    if (it == values.end()) {
        fail(L"工作进程没有返回指标: " + fromUtf8(key));
    }
    return it->second;
}

std::wstring joinCpuSetIds(const std::vector<uint32_t>& ids) {
    std::wostringstream stream;
    stream << L"{";
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i != 0) {
            stream << L", ";
        }
        stream << ids[i];
    }
    stream << L"}";
    return stream.str();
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

struct LatencyProbe {
    double avgMs = 0.0;
    double p50Ms = 0.0;
    double p95Ms = 0.0;
    double maxMs = 0.0;
    double iterations = 0.0;
    double elapsedMs = 0.0;
};

LatencyProbe runLatencyProbe(uint64_t cpuMask, int durationMs, long long batchOps) {
    auto child = launchGated(
        {L"latency", L"--gate", workerOption(L"--duration-ms", durationMs),
         L"--batch-ops=" + std::to_wstring(batchOps)},
        [cpuMask](ChildProcess& process) {
            setAffinity(process.handle(), cpuMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
        });

    std::map<std::string, double> values;
    for (;;) {
        const std::string line = child->readLine(durationMs + 10000);
        if (line.rfind("RESULT ", 0) == 0) {
            values = parseKeyValues(line, "RESULT ");
            break;
        }
        if (line.rfind("ERROR", 0) == 0) {
            fail(L"延迟探针失败: " + fromUtf8(line));
        }
    }
    child->closeInput();
    child->waitForExit(2000);
    child.reset();

    LatencyProbe probe;
    probe.avgMs = metric(values, "avg_ms");
    probe.p50Ms = metric(values, "p50_ms");
    probe.p95Ms = metric(values, "p95_ms");
    probe.maxMs = metric(values, "max_ms");
    probe.iterations = metric(values, "iterations");
    probe.elapsedMs = metric(values, "elapsed_ms");
    return probe;
}

void writeReportJson(const std::wstring& path, const std::vector<DemoResult>& results) {
    const AffinityInfo affinity = getAffinity(GetCurrentProcess());
    std::ostringstream json;
    json << "{\n";
    json << "  \"tool\": \"WindowsPerfAdjuster\",\n";
    json << "  \"version\": " << jsonString(kVersionText) << ",\n";
    json << "  \"timestampUtc\": " << jsonString(fromUtf8(nowIso8601Utc())) << ",\n";
    json << "  \"machine\": {\n";
    json << "    \"logicalProcessors\": " << activeCpuCountAll() << ",\n";
    json << "    \"processorGroups\": " << processorGroupCount() << ",\n";
    json << "    \"availableProcessorsInCurrentMask\": " << bitCount(affinity.processMask) << ",\n";
    json << "    \"currentAffinityMask\": " << jsonString(maskRanges(affinity.processMask)) << ",\n";
    json << "    \"architecture\": " << jsonString(nativeArchitecture()) << "\n";
    json << "  },\n";
    json << "  \"results\": [\n";
    for (size_t i = 0; i < results.size(); ++i) {
        const DemoResult& result = results[i];
        json << "    {\n";
        json << "      \"id\": " << jsonString(fromUtf8(result.id)) << ",\n";
        json << "      \"title\": " << jsonString(result.title) << ",\n";
        json << "      \"ok\": " << (result.ok ? "true" : "false") << ",\n";
        json << "      \"before\": " << jsonNumber(result.before, 4) << ",\n";
        json << "      \"after\": " << jsonNumber(result.after, 4) << ",\n";
        json << "      \"beforeText\": " << jsonString(result.beforeText) << ",\n";
        json << "      \"afterText\": " << jsonString(result.afterText) << ",\n";
        json << "      \"unit\": " << jsonString(result.unit) << ",\n";
        json << "      \"changePercent\": " << jsonNumber(result.changePercent, 3) << ",\n";
        json << "      \"note\": " << jsonString(result.note) << ",\n";
        json << "      \"metrics\": {";
        for (size_t j = 0; j < result.metrics.size(); ++j) {
            if (j != 0) {
                json << ", ";
            }
            json << jsonString(fromUtf8(result.metrics[j].first)) << ": "
                 << jsonNumber(result.metrics[j].second, 4);
        }
        json << "}\n";
        json << "    }" << (i + 1 == results.size() ? "" : ",") << "\n";
    }
    json << "  ]\n";
    json << "}\n";
    writeTextFileUtf8(path, json.str());
}

void printResult(const DemoResult& result) {
    outLine();
    if (!result.ok) {
        outLine(L"演示失败: " + result.note);
        return;
    }
    outLine(L"结果: " + result.beforeText + L" → " + result.afterText + L"（" +
            signedPercent(result.changePercent) + L"）");
    outLine(L"结论: " + result.note);
}

}  // namespace

DemoResult demoAffinity(const DemoOptions& options) {
    const AffinityInfo own = getAffinity(GetCurrentProcess());
    const uint64_t fullMask = own.processMask;
    const int available = bitCount(fullMask);
    if (available < 2) {
        fail(L"CPU 亲和度演示至少需要 2 个可用逻辑 CPU；当前仅有 " + std::to_wstring(available) + L" 个");
    }

    const std::vector<int> allIndices = indicesFromMask(fullMask);
    int midCores = available / 2;
    if (midCores >= available) {
        midCores = available - 1;
    }
    const bool hasMid = midCores > 1 && midCores < available;
    const uint64_t midMask = buildMask(std::vector<int>(allIndices.begin(), allIndices.begin() + midCores));
    const uint64_t oneMask = buildMask(std::vector<int>{allIndices[0]});
    const int threads = options.threads > 0 ? options.threads : available * 2;

    outLine(L"=== 1. CPU 亲和度硬限制（SetProcessAffinityMask） ===");
    outLine(L"工作负载: " + std::to_wstring(threads) + L" 个忙等线程；可用逻辑 CPU " +
            std::to_wstring(available) + L" 个，掩码 " + maskRanges(fullMask) + L"（" + hexValue(fullMask) +
            L"）；系统逻辑 CPU " + std::to_wstring(activeCpuCountAll()) + L" 个");

    auto child = launchGated(
        {L"cpu", L"--gate", workerOption(L"--threads", threads)},
        [fullMask](ChildProcess& process) {
            setAffinity(process.handle(), fullMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
        });
    expectReady(*child);
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));

    const CpuMeasure baseline = measureCpu(child->handle(), options.seconds);
    outLine(L"[基线] 全核 " + maskRanges(fullMask) + L"（" + std::to_wstring(available) + L" 核）: " +
            cpuSummary(baseline));

    CpuMeasure middle;
    if (hasMid) {
        setAffinity(child->handle(), midMask);
        if (getAffinity(child->handle()).processMask != midMask) {
            fail(L"SetProcessAffinityMask 读回值不匹配");
        }
        Sleep(static_cast<DWORD>(kSettleSeconds * 1000));
        middle = measureCpu(child->handle(), options.seconds);
        outLine(L"[限制] 绑定 " + maskRanges(midMask) + L"（" + std::to_wstring(midCores) + L" 核）: " +
                cpuSummary(middle));
    }

    setAffinity(child->handle(), oneMask);
    const uint64_t readbackMask = getAffinity(child->handle()).processMask;
    if (readbackMask != oneMask) {
        fail(L"SetProcessAffinityMask 读回值不匹配：期望 " + maskRanges(oneMask) + L"，实际 " +
             maskRanges(readbackMask));
    }
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));
    const CpuMeasure restricted = measureCpu(child->handle(), options.seconds);
    outLine(L"[限制] 绑定 " + maskRanges(oneMask) + L"（1 核）: " + cpuSummary(restricted) +
            L"；读回掩码 " + maskRanges(readbackMask));

    stopWorker(child);

    DemoResult result;
    result.id = "affinity";
    result.title = L"CPU 亲和度硬限制";
    result.before = baseline.systemPercent;
    result.after = restricted.systemPercent;
    result.beforeText = cpuSummary(baseline);
    result.afterText = cpuSummary(restricted);
    result.unit = L"% 系统总 CPU";
    result.changePercent = percentChange(result.before, result.after);
    result.note = L"SetProcessAffinityMask 是硬亲和性：把高负载进程限制到 1 个逻辑 CPU 后，总 CPU 使用由 " +
                  formatDouble(baseline.systemPercent, 1) + L"% 降至 " + formatDouble(restricted.systemPercent, 1) +
                  L"%，从 " + formatDouble(baseline.cores, 2) + L" 核压到 " + formatDouble(restricted.cores, 2) +
                  L" 核（" + signedPercent(result.changePercent) + L"）。进程即使还有更多忙等线程，也只能在被选中的 CPU 上运行。";
    result.metrics = {{"beforeCores", baseline.cores},
                      {"afterCores", restricted.cores},
                      {"beforeSystemPercent", baseline.systemPercent},
                      {"afterSystemPercent", restricted.systemPercent},
                      {"availableProcessors", static_cast<double>(available)},
                      {"workerThreads", static_cast<double>(threads)}};
    if (hasMid) {
        result.metrics.push_back({"midCores", middle.cores});
        result.metrics.push_back({"midSystemPercent", middle.systemPercent});
    }
    return result;
}

DemoResult demoCpuSets(const DemoOptions& options) {
    const AffinityInfo own = getAffinity(GetCurrentProcess());
    const uint64_t fullMask = own.processMask;
    const int available = bitCount(fullMask);
    if (available < 2) {
        fail(L"CPU Sets 演示至少需要 2 个可用逻辑 CPU；当前仅有 " + std::to_wstring(available) + L" 个");
    }
    if (processorGroupCount() > 1) {
        outLine(L"注意: 本演示仅在处理器组 0 中选择 CPU Set；多处理器组机器请结合 SetProcessDefaultCpuSetMasks 扩展。");
    }

    const std::vector<CpuSetInfo> sets = systemCpuSets();
    const std::vector<int> indices = indicesFromMask(fullMask);
    const std::vector<uint32_t> targetIds = cpuSetIdsForLogical(sets, {indices[0]}, 0);
    const int threads = options.threads > 0 ? options.threads : available * 2;

    outLine(L"=== 2. CPU Sets 软亲和性（SetProcessDefaultCpuSets） ===");
    outLine(L"系统 CPU Sets: " + std::to_wstring(sets.size()) + L" 个；目标: 逻辑 CPU " +
            std::to_wstring(indices[0]) + L" → CPU Set " + joinCpuSetIds(targetIds) +
            L"；工作负载 " + std::to_wstring(threads) + L" 个忙等线程");

    auto child = launchGated(
        {L"cpu", L"--gate", workerOption(L"--threads", threads)},
        [fullMask](ChildProcess& process) {
            setAffinity(process.handle(), fullMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
        });
    expectReady(*child);
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));

    const CpuMeasure baseline = measureCpu(child->handle(), options.seconds);
    outLine(L"[基线] 全部 CPU Sets: " + cpuSummary(baseline));

    setDefaultCpuSets(child->handle(), targetIds);
    const std::vector<uint32_t> readback = getDefaultCpuSets(child->handle());
    if (readback != targetIds) {
        fail(L"SetProcessDefaultCpuSets 读回不一致：期望 " + joinCpuSetIds(targetIds) + L"，实际 " +
             joinCpuSetIds(readback));
    }
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));
    const CpuMeasure restricted = measureCpu(child->handle(), options.seconds);
    outLine(L"[限制] 默认 CPU Set " + joinCpuSetIds(targetIds) + L": " + cpuSummary(restricted) +
            L"；读回 " + joinSetDescription(readback, sets));

    stopWorker(child);

    DemoResult result;
    result.id = "cpusets";
    result.title = L"CPU Sets 软亲和性";
    result.before = baseline.systemPercent;
    result.after = restricted.systemPercent;
    result.beforeText = cpuSummary(baseline);
    result.afterText = cpuSummary(restricted);
    result.unit = L"% 系统总 CPU";
    result.changePercent = percentChange(result.before, result.after);
    result.note = L"CPU Sets 是软亲和性（调度偏好），与 SetProcessAffinityMask 的硬掩码不同。SetProcessDefaultCpuSets 成功设置并读回 " +
                  joinCpuSetIds(targetIds) + L" 后，进程总 CPU 使用由 " + formatDouble(baseline.systemPercent, 1) +
                  L"% 变为 " + formatDouble(restricted.systemPercent, 1) + L"%（" + signedPercent(result.changePercent) +
                  L"）。当系统处于争用、电源管理或核心保留场景时，CPU Sets 可能不如硬亲和性严格；需要强限制时应使用亲和性掩码或 Job 配额。";
    result.metrics = {{"beforeCores", baseline.cores},
                      {"afterCores", restricted.cores},
                      {"cpuSetCount", static_cast<double>(sets.size())},
                      {"targetCpuSetId", static_cast<double>(targetIds[0])},
                      {"readbackCount", static_cast<double>(readback.size())},
                      {"availableProcessors", static_cast<double>(available)}};
    return result;
}

DemoResult demoJob(const DemoOptions& options) {
    const AffinityInfo own = getAffinity(GetCurrentProcess());
    const uint64_t fullMask = own.processMask;
    const int available = bitCount(fullMask);
    const int threads = options.threads > 0 ? options.threads : available * 2;
    const int capPercent = options.jobCapPercent;
    const double capCores = static_cast<double>(activeCpuCountAll()) * capPercent / 100.0;

    outLine(L"=== 3. Job Objects CPU 速率硬上限 ===");
    outLine(L"Job 设置: " + std::to_wstring(capPercent) + L"% 系统 CPU ≈ " + formatDouble(capCores, 2) +
            L" 核（系统逻辑 CPU " + std::to_wstring(activeCpuCountAll()) + L" 个）；工作负载 " +
            std::to_wstring(threads) + L" 个忙等线程");

    Handle job = createJob();
    setJobKillOnClose(job.get());

    auto child = launchGated(
        {L"cpu", L"--gate", workerOption(L"--threads", threads)},
        [&](ChildProcess& process) {
            setAffinity(process.handle(), fullMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
            assignToJob(job.get(), process.handle());
        });
    expectReady(*child);
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));

    const CpuMeasure baseline = measureCpu(child->handle(), options.seconds);
    outLine(L"[基线] 已加入 Job，但尚未启用 CPU 速率限制: " + cpuSummary(baseline));

    setJobCpuHardCap(job.get(), capPercent);
    const JobCpuInfo info = queryJobCpu(job.get());
    if (!info.enabled || !info.hardCap || info.percent != capPercent) {
        fail(L"Job CPU 速率限制读回不一致");
    }
    outLine(L"[限制] SetInformationJobObject 读回: enabled=" + std::wstring(info.enabled ? L"是" : L"否") +
            L", hardCap=" + std::wstring(info.hardCap ? L"是" : L"否") + L", CpuRate=" +
            std::to_wstring(info.percent * 100) + L"/10000");
    // Job CPU rate control is accounted per scheduling interval. Give it a
    // full second to settle so short --seconds runs do not straddle an old
    // unlimited interval.
    Sleep(1000);
    const CpuMeasure restricted = measureCpu(child->handle(), options.seconds);
    outLine(L"[限制] Job 内实际使用: " + cpuSummary(restricted));

    stopWorker(child);
    job.reset();

    DemoResult result;
    result.id = "job";
    result.title = L"Job Objects CPU 速率硬上限";
    result.before = baseline.systemPercent;
    result.after = restricted.systemPercent;
    result.beforeText = cpuSummary(baseline);
    result.afterText = cpuSummary(restricted);
    result.unit = L"% 系统总 CPU";
    result.changePercent = percentChange(result.before, result.after);
    result.note = L"Job Objects 的 CPU 速率控制是硬配额：达到每个调度间隔的配额后，Job 内所有线程在剩余间隔内不再运行。本例先将进程加入 Job（带 KILL_ON_JOB_CLOSE 兜底），运行中再设置 " +
                  std::to_wstring(capPercent) + L"% 系统 CPU 硬上限，实际由 " + formatDouble(baseline.cores, 2) +
                  L" 核降至 " + formatDouble(restricted.cores, 2) + L" 核（" + signedPercent(result.changePercent) +
                  L"）。它覆盖整个 Job（含子进程），不是优先级提示。";
    result.metrics = {{"beforeCores", baseline.cores},
                      {"afterCores", restricted.cores},
                      {"capPercent", static_cast<double>(capPercent)},
                      {"capCores", capCores},
                      {"beforeSystemPercent", baseline.systemPercent},
                      {"afterSystemPercent", restricted.systemPercent}};
    return result;
}

DemoResult demoLimiter(const DemoOptions& options) {
    const AffinityInfo own = getAffinity(GetCurrentProcess());
    const uint64_t fullMask = own.processMask;
    const int available = bitCount(fullMask);
    if (available < 2) {
        fail(L"CPU Limiter 演示至少需要 2 个可用逻辑 CPU；当前仅有 " + std::to_wstring(available) + L" 个");
    }

    const uint32_t totalProcessors = activeCpuCountAll();
    const double requestedPercent = options.limitPercent;
    const double requestedCores = requestedPercent / 100.0 * static_cast<double>(totalProcessors);
    double targetCores = requestedCores;
    std::wstring clampNote;
    if (targetCores < 1.0) {
        targetCores = 1.0;
        clampNote = L"目标低于 1 个逻辑 CPU 的最低占空比，已按 1 核执行；";
    }
    if (targetCores > available) {
        targetCores = available;
        clampNote += L"目标高于当前可用 CPU 数，已按可用核数执行；";
    }

    const int baseCores = std::max(1, static_cast<int>(std::floor(targetCores + 1e-9)));
    const double fraction = targetCores - static_cast<double>(baseCores);
    const bool usePulse = fraction > 0.02 && baseCores < available;
    const uint64_t baseMask = buildMask(firstIndices(fullMask, static_cast<size_t>(baseCores)));
    const uint64_t highMask = buildMask(firstIndices(fullMask, static_cast<size_t>(baseCores + 1)));
    const int threads = options.threads > 0 ? options.threads : available * 2;

    outLine(L"=== 4. CPU Limiter：动态亲和度占空比（Process Lasso 同类思路） ===");
    outLine(L"目标: " + formatDouble(requestedPercent, 1) + L"% 系统 CPU = " + formatDouble(requestedCores, 2) +
            L" 核（系统逻辑 CPU " + std::to_wstring(totalProcessors) + L" 个）；实际控制目标 " +
            formatDouble(targetCores, 2) + L" 核" + (clampNote.empty() ? L"" : L"（" + clampNote + L"）"));
    outLine(L"控制方式: 基底掩码 " + maskRanges(baseMask) + (usePulse
            ? L"，按需短时加入下一个 CPU 形成 " + maskRanges(highMask) + L"，20 ms 时间片"
            : L"（本目标不需要占空比脉冲）"));
    if (!clampNote.empty()) {
        outLine(L"说明: " + clampNote);
    }

    auto child = launchGated(
        {L"cpu", L"--gate", workerOption(L"--threads", threads)},
        [fullMask](ChildProcess& process) {
            setAffinity(process.handle(), fullMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
        });
    expectReady(*child);
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));

    const double baselineSeconds = std::max(0.6, options.seconds * 0.75);
    const CpuMeasure baseline = measureCpu(child->handle(), baselineSeconds);
    outLine(L"[基线] 全核 " + maskRanges(fullMask) + L": " + cpuSummary(baseline));

    const double limitSeconds = std::max(2.5, options.seconds * 1.5);
    const int tickMs = 20;
    const double cpuStart = processCpuSeconds(child->handle());
    const long long wallStart = qpcNow();
    setAffinity(child->handle(), baseMask);
    uint64_t lastMask = baseMask;
    uint64_t switchCount = 1;
    uint64_t highTicks = 0;
    uint64_t lowTicks = 0;
    while (secondsBetween(wallStart, qpcNow()) < limitSeconds) {
        const double elapsed = secondsBetween(wallStart, qpcNow());
        const double cpuUsed = processCpuSeconds(child->handle()) - cpuStart;
        const bool useHigh = usePulse && (targetCores * elapsed - cpuUsed) > 0.0;
        const uint64_t mask = useHigh ? highMask : baseMask;
        if (useHigh) {
            ++highTicks;
        } else {
            ++lowTicks;
        }
        if (mask != lastMask) {
            setAffinity(child->handle(), mask);
            lastMask = mask;
            ++switchCount;
        }
        Sleep(tickMs - 2);
    }
    const long long wallEnd = qpcNow();
    const double cpuEnd = processCpuSeconds(child->handle());
    setAffinity(child->handle(), fullMask);
    const double limitedWall = secondsBetween(wallStart, wallEnd);
    const double limitedCores = (cpuEnd - cpuStart) / limitedWall;
    const double limitedPercent = limitedCores / static_cast<double>(totalProcessors) * 100.0;
    CpuMeasure restricted;
    restricted.cores = limitedCores;
    restricted.systemPercent = limitedPercent;
    restricted.wallSeconds = limitedWall;

    outLine(L"[限制] 动态运行 " + formatDouble(limitedWall, 2) + L" s，切换 " +
            std::to_wstring(switchCount) + L" 次: " + cpuSummary(restricted) + L"；目标 " +
            formatDouble(targetCores, 2) + L" 核，偏差 " +
            signedPercent(percentChange(targetCores, limitedCores)));

    stopWorker(child);

    DemoResult result;
    result.id = "limiter";
    result.title = L"CPU Limiter：动态亲和度占空比";
    result.before = baseline.systemPercent;
    result.after = restricted.systemPercent;
    result.beforeText = cpuSummary(baseline);
    result.afterText = cpuSummary(restricted);
    result.unit = L"% 系统总 CPU";
    result.changePercent = percentChange(result.before, result.after);
    const double targetPercentEffective = targetCores / static_cast<double>(totalProcessors) * 100.0;
    result.note = clampNote + L"这不是 Process Lasso 的代码，而是对报告中“CPU Limiter 通过动态改变亲和性并恢复实现限制”的教学式复现：在基底掩码与多开放 1 个 CPU 的掩码之间按实际 CPU 时间预算切换。目标 " +
                  formatDouble(targetCores, 2) + L" 核，实测 " + formatDouble(limitedCores, 2) +
                  L" 核；未使用应用配额或注入。强约束场景应优先使用 Job CPU 速率硬上限。";
    result.metrics = {{"beforeCores", baseline.cores},
                      {"afterCores", restricted.cores},
                      {"targetCores", targetCores},
                      {"targetPercent", targetPercentEffective},
                      {"requestedPercent", requestedPercent},
                      {"baseCores", static_cast<double>(baseCores)},
                      {"switchCount", static_cast<double>(switchCount)},
                      {"highTicks", static_cast<double>(highTicks)},
                      {"lowTicks", static_cast<double>(lowTicks)}};
    return result;
}

DemoResult demoPriority(const DemoOptions& options) {
    const AffinityInfo own = getAffinity(GetCurrentProcess());
    const uint64_t fullMask = own.processMask;
    const std::vector<int> indices = indicesFromMask(fullMask);
    if (indices.empty()) {
        fail(L"没有可用的逻辑 CPU");
    }
    const uint64_t cpuMask = uint64_t{1} << indices[0];
    const int backgroundThreads = options.threads > 0 ? options.threads : 4;
    const int probeMs = std::max(1200, static_cast<int>(options.seconds * 1000.0));
    const long long batchOps = 4000000;

    outLine(L"=== 5. 优先级类（SetPriorityClass）：竞争下的响应性 ===");
    outLine(L"竞争设置: 后台忙等进程（" + std::to_wstring(backgroundThreads) + L" 个 Normal 线程）与延迟探针都绑定 CPU " +
            std::to_wstring(indices[0]) + L"；探针每批 " + std::to_wstring(batchOps) + L" 次乘加，批间 Sleep(1)");

    auto background = launchGated(
        {L"cpu", L"--gate", workerOption(L"--threads", backgroundThreads)},
        [cpuMask](ChildProcess& process) {
            setAffinity(process.handle(), cpuMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
        });
    expectReady(*background);
    Sleep(250);

    const LatencyProbe first = runLatencyProbe(cpuMask, probeMs, batchOps);
    outLine(L"[阶段 A] 后台 Normal: 探针平均批处理 " + formatDouble(first.avgMs, 2) + L" ms，p95 " +
            formatDouble(first.p95Ms, 2) + L" ms，完成 " + formatDouble(first.iterations, 0) + L" 批");

    const DWORD beforePriority = getPriorityClass(background->handle());
    setPriorityClass(background->handle(), IDLE_PRIORITY_CLASS);
    const DWORD afterPriority = getPriorityClass(background->handle());
    if (afterPriority != IDLE_PRIORITY_CLASS) {
        fail(L"SetPriorityClass 读回不一致");
    }
    outLine(L"  SetPriorityClass(后台): " + priorityClassName(beforePriority) + L" → " +
            priorityClassName(afterPriority) + L"（读回确认）");
    Sleep(250);

    const LatencyProbe second = runLatencyProbe(cpuMask, probeMs, batchOps);
    outLine(L"[阶段 B] 后台 Idle  : 探针平均批处理 " + formatDouble(second.avgMs, 2) + L" ms，p95 " +
            formatDouble(second.p95Ms, 2) + L" ms，完成 " + formatDouble(second.iterations, 0) + L" 批");

    stopWorker(background);

    DemoResult result;
    result.id = "priority";
    result.title = L"优先级类与竞争响应性";
    result.before = first.avgMs;
    result.after = second.avgMs;
    result.beforeText = formatDouble(first.avgMs, 2) + L" ms 平均批延迟";
    result.afterText = formatDouble(second.avgMs, 2) + L" ms 平均批延迟";
    result.unit = L"平均批处理延迟 (ms)";
    result.changePercent = percentChange(first.avgMs, second.avgMs);
    result.note = L"把同核竞争的 " + std::to_wstring(backgroundThreads) +
                  L" 线程后台工作负载由 Normal 降到 Idle 后，Normal 延迟探针的平均批处理延迟由 " +
                  formatDouble(first.avgMs, 2) + L" ms 降到 " + formatDouble(second.avgMs, 2) + L" ms（" +
                  signedPercent(result.changePercent) + L"），完成批次数由 " + formatDouble(first.iterations, 0) +
                  L" 增至 " + formatDouble(second.iterations, 0) +
                  L"。优先级只决定竞争时的调度先后，不提供 CPU 配额；被降级的进程在 CPU 空闲时仍可运行。";
    result.metrics = {{"avgBeforeMs", first.avgMs},
                      {"avgAfterMs", second.avgMs},
                      {"p95BeforeMs", first.p95Ms},
                      {"p95AfterMs", second.p95Ms},
                      {"iterationsBefore", first.iterations},
                      {"iterationsAfter", second.iterations},
                      {"backgroundThreads", static_cast<double>(backgroundThreads)}};
    return result;
}

DemoResult demoMemory(const DemoOptions& options) {
    const int memoryMb = options.memoryMb;
    outLine(L"=== 6. 工作集修剪（SetProcessWorkingSetSize）：节省与代价 ===");
    outLine(L"工作负载: 分配并触页 " + std::to_wstring(memoryMb) + L" MB 私有内存");

    auto child = launchGated({L"memory", L"--gate", workerOption(L"--mb", memoryMb)}, nullptr);
    expectReady(*child);
    Sleep(200);

    const MemoryStats before = getMemoryStats(child->handle());
    outLine(L"[修剪前] 工作集 " + formatBytes(before.workingSetBytes) + L"，私有提交 " +
            formatBytes(before.privateBytes));

    trimWorkingSet(child->handle());
    Sleep(150);
    const MemoryStats trimmed = getMemoryStats(child->handle());
    outLine(L"[修剪后] 工作集 " + formatBytes(trimmed.workingSetBytes) + L"，私有提交 " +
            formatBytes(trimmed.privateBytes) + L"（提交内存未释放）");

    child->sendLine("TOUCH");
    std::map<std::string, double> touchMetrics;
    for (;;) {
        const std::string line = child->readLine(15000);
        if (line.rfind("TOUCHED ", 0) == 0) {
            touchMetrics = parseKeyValues(line, "TOUCHED ");
            break;
        }
        if (line.rfind("ERROR", 0) == 0) {
            fail(L"内存工作负载失败: " + fromUtf8(line));
        }
    }
    Sleep(100);
    const MemoryStats afterTouch = getMemoryStats(child->handle());
    const double refaults = static_cast<double>(afterTouch.pageFaultCount - trimmed.pageFaultCount);
    const double reTouchMs = metric(touchMetrics, "elapsed_ms");
    outLine(L"[重新触页] 工作集回到 " + formatBytes(afterTouch.workingSetBytes) + L"，新增缺页 " +
            formatDouble(refaults, 0) + L" 次，耗时 " + formatDouble(reTouchMs, 1) + L" ms");

    stopWorker(child);

    const double beforeMb = static_cast<double>(before.workingSetBytes) / (1024.0 * 1024.0);
    const double trimmedMb = static_cast<double>(trimmed.workingSetBytes) / (1024.0 * 1024.0);
    const double afterTouchMb = static_cast<double>(afterTouch.workingSetBytes) / (1024.0 * 1024.0);
    DemoResult result;
    result.id = "memory";
    result.title = L"工作集修剪与重新缺页";
    result.before = beforeMb;
    result.after = trimmedMb;
    result.beforeText = L"工作集 " + formatBytes(before.workingSetBytes);
    result.afterText = L"工作集 " + formatBytes(trimmed.workingSetBytes);
    result.unit = L"工作集 (MB)";
    result.changePercent = percentChange(beforeMb, trimmedMb);
    result.note = L"SetProcessWorkingSetSize(h, -1, -1) 把工作集从 " + formatBytes(before.workingSetBytes) +
                  L" 压到 " + formatBytes(trimmed.workingSetBytes) + L"（" + signedPercent(result.changePercent) +
                  L"），但私有提交仍是 " + formatBytes(trimmed.privateBytes) + L"；重新触页后工作集恢复并由系统补回缺页 " +
                  formatDouble(refaults, 0) + L" 次。工作集修剪只能作为显式的短时手段，反复清内存可能增加缺页、延迟和耗电，报告中不推荐作为通用优化。";
    result.metrics = {{"beforeMb", beforeMb},
                      {"afterTrimMb", trimmedMb},
                      {"afterTouchMb", afterTouchMb},
                      {"privateBeforeMb", static_cast<double>(before.privateBytes) / (1024.0 * 1024.0)},
                      {"privateTrimmedMb", static_cast<double>(trimmed.privateBytes) / (1024.0 * 1024.0)},
                      {"refaultPageFaults", refaults},
                      {"reTouchMs", reTouchMs}};
    return result;
}

DemoResult demoPower(const DemoOptions& options) {
    const AffinityInfo own = getAffinity(GetCurrentProcess());
    const uint64_t fullMask = own.processMask;
    const int available = bitCount(fullMask);
    const int threads = options.threads > 0 ? options.threads : available * 2;

    outLine(L"=== 7. 执行速度节流（ProcessPowerThrottling）：API 提示而非硬配额 ===");
    outLine(L"工作负载: " + std::to_wstring(threads) + L" 个忙等线程，全核掩码 " + maskRanges(fullMask));

    auto child = launchGated(
        {L"cpu", L"--gate", workerOption(L"--threads", threads)},
        [fullMask](ChildProcess& process) {
            setAffinity(process.handle(), fullMask);
            setPriorityClass(process.handle(), NORMAL_PRIORITY_CLASS);
        });
    expectReady(*child);
    Sleep(static_cast<DWORD>(kSettleSeconds * 1000));

    const CpuMeasure baseline = measureCpu(child->handle(), options.seconds);
    outLine(L"[基线] 未启用执行速度节流: " + cpuSummary(baseline));

    const PowerThrottleState enabled = setPowerThrottle(child->handle(), true);
    outLine(L"[API] SetProcessInformation(ProcessPowerThrottling) 读回: Version=" +
            std::to_wstring(enabled.version) + L", ControlMask=" + hexValue(enabled.controlMask) + L", StateMask=" +
            hexValue(enabled.stateMask) + L"，execution-speed=" + (enabled.executionSpeed ? L"on" : L"off"));
    Sleep(450);
    const CpuMeasure throttled = measureCpu(child->handle(), options.seconds);
    outLine(L"[节流] 启用后实测: " + cpuSummary(throttled));

    setPowerThrottle(child->handle(), false);
    stopWorker(child);

    DemoResult result;
    result.id = "power";
    result.title = L"ProcessPowerThrottling 执行速度节流";
    result.before = baseline.systemPercent;
    result.after = throttled.systemPercent;
    result.beforeText = cpuSummary(baseline);
    result.afterText = cpuSummary(throttled);
    result.unit = L"% 系统总 CPU";
    result.changePercent = percentChange(result.before, result.after);
    const bool measurableDrop = throttled.systemPercent < baseline.systemPercent * 0.93;
    result.note = (measurableDrop
                       ? L"系统接受了执行速度节流，且本次采样中目标 CPU 使用下降（" + signedPercent(result.changePercent) +
                             L"）。它仍是调度/电源提示，不是 Job 那样的硬配额，不能替代 CPU Limiter。"
                       : L"API 成功设置并读回 execution-speed=on，但本次采样中 CPU 使用基本不变（" +
                             signedPercent(result.changePercent) +
                             L"）。这正说明 ProcessPowerThrottling 是调度/电源提示而非硬配额：效果取决于电源模式、电池/散热与系统调度策略，不能把它当作 CPU 限幅器。") +
                  L"该公开结构最低要求 Windows 10 1709；本 demo 只使用 Version、ControlMask、StateMask 的公开执行速度位。";
    result.metrics = {{"beforeCores", baseline.cores},
                      {"afterCores", throttled.cores},
                      {"controlMask", static_cast<double>(enabled.controlMask)},
                      {"stateMask", static_cast<double>(enabled.stateMask)},
                      {"executionSpeedOn", enabled.executionSpeed ? 1.0 : 0.0}};
    return result;
}

namespace {

struct DemoDescriptor {
    std::wstring id;
    DemoResult (*run)(const DemoOptions&);
};

const std::vector<DemoDescriptor>& demoDescriptors() {
    static const std::vector<DemoDescriptor> descriptors = {
        {L"affinity", demoAffinity}, {L"cpusets", demoCpuSets}, {L"job", demoJob},
        {L"limiter", demoLimiter},   {L"priority", demoPriority}, {L"memory", demoMemory},
        {L"power", demoPower},
    };
    return descriptors;
}

std::wstring demoListText() {
    std::wstring text;
    for (const DemoDescriptor& descriptor : demoDescriptors()) {
        if (!text.empty()) {
            text += L" | ";
        }
        text += descriptor.id;
    }
    return text + L" | all";
}

void printDemoHelp() {
    outLine(L"用法: winperf demo <affinity|cpusets|job|limiter|priority|memory|power|all> [选项]");
    outLine(L"选项:");
    outLine(L"  --seconds <秒>          每次 CPU 采样窗口，默认 2.0（0.5-30）");
    outLine(L"  --threads <数量>        忙等线程数覆盖（默认: 可用 CPU 数的 2 倍；priority 默认 4）");
    outLine(L"  --job-cap <百分比>      Job CPU 硬上限，默认 25（1-100）");
    outLine(L"  --limit-percent <百分比> CPU Limiter 目标，默认 30（1-95）");
    outLine(L"  --memory-mb <MB>        内存演示触页大小，默认 256（16-4096）");
    outLine(L"  --json <路径>           写出 UTF-8 JSON 报告");
    outLine(L"可用演示: " + demoListText());
}

}  // namespace

int runDemoCommand(const std::vector<std::wstring>& args) {
    if (args.empty() || args[0] == L"help" || args[0] == L"--help" || args[0] == L"-h") {
        printDemoHelp();
        return args.empty() ? 2 : 0;
    }

    std::wstring requested = toLower(args[0]);
    DemoOptions options;
    std::wstring jsonPath;
    size_t index = 1;
    while (index < args.size()) {
        const std::wstring& token = args[index];
        std::wstring value;
        if (token == L"--help" || token == L"-h") {
            printDemoHelp();
            return 0;
        }
        if (takeOption(args, index, L"--seconds", value)) {
            options.seconds = parseDouble(value, L"--seconds", 0.5, 30.0);
        } else if (takeOption(args, index, L"--threads", value)) {
            options.threads = parseInt(value, L"--threads", 1, 4096);
        } else if (takeOption(args, index, L"--job-cap", value)) {
            options.jobCapPercent = parseInt(value, L"--job-cap", 1, 100);
        } else if (takeOption(args, index, L"--limit-percent", value)) {
            options.limitPercent = parseDouble(value, L"--limit-percent", 1.0, 95.0);
        } else if (takeOption(args, index, L"--memory-mb", value)) {
            options.memoryMb = parseInt(value, L"--memory-mb", 16, 4096);
        } else if (takeOption(args, index, L"--json", value)) {
            jsonPath = value;
        } else {
            fail(L"未知的 demo 参数: " + token);
        }
        ++index;
    }

    const bool runAll = requested == L"all";
    const DemoDescriptor* selected = nullptr;
    if (!runAll) {
        for (const DemoDescriptor& descriptor : demoDescriptors()) {
            if (descriptor.id == requested) {
                selected = &descriptor;
                break;
            }
        }
        if (selected == nullptr) {
            fail(L"未知的演示名称: " + requested + L"。可用: " + demoListText());
        }
    }

    std::vector<DemoResult> results;
    auto runOne = [&](const DemoDescriptor& descriptor) {
        if (!results.empty()) {
            outLine();
        }
        try {
            results.push_back(descriptor.run(options));
        } catch (const std::exception& error) {
            DemoResult failed;
            failed.id = toUtf8(descriptor.id);
            failed.title = L"演示失败";
            failed.ok = false;
            failed.beforeText = L"-";
            failed.afterText = L"-";
            failed.note = fromUtf8(error.what());
            if (!runAll) {
                throw;
            }
            results.push_back(failed);
        }
        const DemoResult& result = results.back();
        printResult(result);
    };

    if (runAll) {
        for (const DemoDescriptor& descriptor : demoDescriptors()) {
            runOne(descriptor);
        }
        outLine();
        outLine(L"================ 汇总 ================");
        bool allOk = true;
        for (const DemoResult& result : results) {
            allOk = allOk && result.ok;
            outLine(L"[" + fromUtf8(result.id) + L"] " + (result.ok ? L"成功" : L"失败") + L" | " +
                    result.beforeText + L" → " + result.afterText +
                    (result.ok ? L" | " + signedPercent(result.changePercent) : L""));
        }
        if (!jsonPath.empty()) {
            writeReportJson(jsonPath, results);
            outLine(L"JSON 报告: " + jsonPath);
        }
        return allOk ? 0 : 1;
    }

    runOne(*selected);
    if (!jsonPath.empty()) {
        writeReportJson(jsonPath, results);
        outLine(L"JSON 报告: " + jsonPath);
    }
    return 0;
}

}  // namespace wp
