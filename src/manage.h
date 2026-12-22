#pragma once

#include "common.h"

#include <string>
#include <vector>

namespace wp {

int runApplyCommand(const std::vector<std::wstring>& args);
int runInspectCommand(const std::vector<std::wstring>& args);
int runInfoCommand(const std::vector<std::wstring>& args);

}  // namespace wp
