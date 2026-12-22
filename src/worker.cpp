#include "worker.h"

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <locale>
#include <sstream>
#include <thread>
#include <vector>

#include "winapi.h"

namespace wp {

namespace {

struct WorkerOptions {
    std::wstring mode;
    bool gate = false;
    int threads = 0;
    int seconds = 0;
    int memoryMb = 256;
    int durationMs = 3000;
    long long batchOps = 4000000;
};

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

int parseStrictInt(const std::wstring& text, const std::wstring& name, int minimum, int maximum) {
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

long long parseStrictLongLong(const std::wstring& text, const std::wstring& name, long long minimum,
                              long long maximum) {
    try {
        size_t used = 0;
        const long long value = std::stoll(text, &used, 10);
        if (used != text.size() || value < minimum || value > maximum) {
            fail(L"参数 " + name + L" 的取值无效: " + text);
        }
        return value;
    } catch (const std::invalid_argument&) {
        fail(L"参数 " + name + L" 的取值无效: " + text);
    } catch (const std::out_of_range&) {
        fail(L"参数 " + name + L" 的取值超出范围: " + text);
    }
}

WorkerOptions parseOptions(const std::vector<std::wstring>& args) {
    if (args.empty()) {
        fail(L"worker 需要模式: cpu | memory | latency");
    }
    WorkerOptions options;
    options.mode = toLower(args[0]);
    if (options.mode != L"cpu" && options.mode != L"memory" && options.mode != L"latency") {
        fail(L"未知的 worker 模式: " + args[0]);
    }

    for (size_t i = 1; i < args.size(); ++i) {
        const std::wstring& token = args[i];
        std::wstring value;
        if (token == L"--gate") {
            options.gate = true;
        } else if (takeOption(args, i, L"--threads", value)) {
            options.threads = parseStrictInt(value, L"--threads", 1, 4096);
        } else if (takeOption(args, i, L"--seconds", value)) {
            options.seconds = parseStrictInt(value, L"--seconds", 0, 86400);
        } else if (takeOption(args, i, L"--mb", value)) {
            options.memoryMb = parseStrictInt(value, L"--mb", 16, 4096);
        } else if (takeOption(args, i, L"--duration-ms", value)) {
            options.durationMs = parseStrictInt(value, L"--duration-ms", 200, 600000);
        } else if (takeOption(args, i, L"--batch-ops", value)) {
            options.batchOps = parseStrictLongLong(value, L"--batch-ops", 100000, 500000000LL);
        } else {
            fail(L"未知的 worker 参数: " + token);
        }
    }
    return options;
}

void emitLine(const std::string& line) {
    std::cout << line << '\n';
    std::cout.flush();
}

bool waitForGo() {
    std::string line;
    if (!std::getline(std::cin, line)) {
        return false;
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line == "GO";
}

int runCpu(const WorkerOptions& options) {
    int threadCount = options.threads;
    if (threadCount <= 0) {
        threadCount = std::max(1, 2 * bitCount(getAffinity(GetCurrentProcess()).processMask));
    }

    emitLine("INIT");
    if (options.gate && !waitForGo()) {
        return 2;
    }

    std::atomic<bool> stop{false};
    std::atomic<int> started{0};
    std::atomic<uint64_t> sink{0};
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(threadCount));
    for (int index = 0; index < threadCount; ++index) {
        threads.emplace_back([index, &stop, &started, &sink]() {
            uint64_t x = 0x9E3779B97F4A7C15ULL ^
                         (0xD1B54A32D192ED03ULL * static_cast<uint64_t>(index + 1));
            started.fetch_add(1, std::memory_order_relaxed);
            while (!stop.load(std::memory_order_relaxed)) {
                for (int i = 0; i < 16384; ++i) {
                    x = x * 6364136223846793005ULL + 1442695040888963407ULL;
                }
                sink.fetch_xor(x, std::memory_order_relaxed);
            }
        });
    }

    while (started.load(std::memory_order_relaxed) < threadCount) {
        Sleep(1);
    }
    emitLine("READY threads=" + std::to_string(threadCount));

    if (options.seconds > 0) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(options.seconds);
        while (std::chrono::steady_clock::now() < deadline && !stop.load(std::memory_order_relaxed)) {
            Sleep(25);
        }
    } else {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line == "STOP") {
                break;
            }
        }
    }

    stop.store(true, std::memory_order_relaxed);
    for (std::thread& thread : threads) {
        thread.join();
    }
    return 0;
}

int runMemory(const WorkerOptions& options) {
    emitLine("INIT");
    if (options.gate && !waitForGo()) {
        return 2;
    }

    const size_t bytes = static_cast<size_t>(options.memoryMb) * 1024ULL * 1024ULL;
    auto* buffer = static_cast<volatile unsigned char*>(VirtualAlloc(nullptr, bytes,
                                                                      MEM_COMMIT | MEM_RESERVE,
                                                                      PAGE_READWRITE));
    if (buffer == nullptr) {
        throwLastError(L"VirtualAlloc");
    }

    SYSTEM_INFO systemInfo{};
    GetSystemInfo(&systemInfo);
    const size_t pageSize = systemInfo.dwPageSize == 0 ? 4096 : systemInfo.dwPageSize;
    for (size_t offset = 0; offset < bytes; offset += pageSize) {
        buffer[offset] = static_cast<unsigned char>(offset >> 12);
    }

    emitLine("READY mb=" + std::to_string(options.memoryMb));

    try {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line == "STOP") {
                break;
            }
            if (line != "TOUCH") {
                continue;
            }
            LARGE_INTEGER frequency{};
            LARGE_INTEGER start{};
            LARGE_INTEGER end{};
            QueryPerformanceFrequency(&frequency);
            QueryPerformanceCounter(&start);
            unsigned long long checksum = 0;
            for (size_t offset = 0; offset < bytes; offset += pageSize) {
                checksum += buffer[offset];
            }
            QueryPerformanceCounter(&end);
            const double elapsedMs =
                static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0 /
                static_cast<double>(frequency.QuadPart);
            std::ostringstream stream;
            stream.imbue(std::locale::classic());
            stream << "TOUCHED elapsed_ms=" << std::fixed << std::setprecision(3) << elapsedMs
                   << " checksum=" << checksum;
            emitLine(stream.str());
        }
        VirtualFree(const_cast<unsigned char*>(buffer), 0, MEM_RELEASE);
    } catch (...) {
        VirtualFree(const_cast<unsigned char*>(buffer), 0, MEM_RELEASE);
        throw;
    }
    return 0;
}

int runLatency(const WorkerOptions& options) {
    emitLine("INIT");
    if (options.gate && !waitForGo()) {
        return 2;
    }

    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const auto qpc = [&frequency]() {
        LARGE_INTEGER value{};
        QueryPerformanceCounter(&value);
        return value.QuadPart;
    };
    const auto qpcMs = [&frequency](long long ticks) {
        return static_cast<double>(ticks) * 1000.0 / static_cast<double>(frequency.QuadPart);
    };

    uint64_t x = 0x243F6A8885A308D3ULL;
    const auto runBatch = [&]() {
        const long long begin = qpc();
        for (long long i = 0; i < options.batchOps; ++i) {
            x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        }
        const long long finish = qpc();
        volatile uint64_t sink = x;
        (void)sink;
        return qpcMs(finish - begin);
    };

    (void)runBatch();  // warm up caches and branch predictors

    std::vector<double> samples;
    const auto wallStart = std::chrono::steady_clock::now();
    const auto duration = std::chrono::milliseconds(options.durationMs);
    while (std::chrono::steady_clock::now() - wallStart < duration) {
        samples.push_back(runBatch());
        Sleep(1);
    }
    const double elapsedMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wallStart).count();
    if (samples.empty()) {
        fail(L"延迟探针没有采集到任何样本");
    }

    double sum = 0.0;
    for (double sample : samples) {
        sum += sample;
    }
    const double avg = sum / static_cast<double>(samples.size());
    std::sort(samples.begin(), samples.end());
    const size_t p50Index = (samples.size() - 1) * 50 / 100;
    const size_t p95Index = (samples.size() - 1) * 95 / 100;
    const double p50 = samples[p50Index];
    const double p95 = samples[p95Index];
    const double max = samples.back();

    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << "RESULT iterations=" << samples.size() << " elapsed_ms=" << std::fixed
           << std::setprecision(3) << elapsedMs << " avg_ms=" << std::setprecision(4) << avg
           << " p50_ms=" << p50 << " p95_ms=" << p95 << " max_ms=" << max
           << " batch_ops=" << options.batchOps;
    emitLine(stream.str());
    return 0;
}

}  // namespace

int runWorker(const std::vector<std::wstring>& args) {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    try {
        const WorkerOptions options = parseOptions(args);
        if (options.mode == L"cpu") {
            return runCpu(options);
        }
        if (options.mode == L"memory") {
            return runMemory(options);
        }
        return runLatency(options);
    } catch (const std::exception& error) {
        emitLine(std::string("ERROR ") + error.what());
        return 1;
    }
}

}  // namespace wp
