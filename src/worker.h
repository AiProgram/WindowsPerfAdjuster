#pragma once

#include "common.h"

#include <string>
#include <vector>

namespace wp {

// Internal workload process used by the demos. The parent talks to it over
// stdin/stdout with a tiny line protocol (INIT/GO/READY/RESULT/TOUCHED).
int runWorker(const std::vector<std::wstring>& args);

}  // namespace wp
