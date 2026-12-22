#pragma once

#include "common.h"

#include <string>
#include <utility>
#include <vector>

namespace wp {

struct DemoOptions {
    double seconds = 2.0;
    int threads = 0;
    int jobCapPercent = 25;
    double limitPercent = 30.0;
    int memoryMb = 256;
};

struct DemoResult {
    std::string id;
    std::wstring title;
    bool ok = true;
    double before = 0.0;
    double after = 0.0;
    std::wstring beforeText;
    std::wstring afterText;
    std::wstring unit;
    double changePercent = 0.0;
    std::wstring note;
    std::vector<std::pair<std::string, double>> metrics;
};

DemoResult demoAffinity(const DemoOptions& options);
DemoResult demoCpuSets(const DemoOptions& options);
DemoResult demoJob(const DemoOptions& options);
DemoResult demoLimiter(const DemoOptions& options);
DemoResult demoPriority(const DemoOptions& options);
DemoResult demoMemory(const DemoOptions& options);
DemoResult demoPower(const DemoOptions& options);

int runDemoCommand(const std::vector<std::wstring>& args);

}  // namespace wp
