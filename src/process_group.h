#pragma once

#include "common.h"

#include <cstdint>
#include <string>
#include <vector>

namespace wp {

// A point-in-time view of one process from a Toolhelp snapshot. creationTime is
// the raw FILETIME value when it could be queried, or 0 when access was denied.
struct ProcessInfo {
    DWORD pid = 0;
    DWORD parentPid = 0;
    std::wstring imageName;
    uint64_t creationTime = 0;
};

struct ProcessSelector {
    bool byPid = false;
    DWORD pid = 0;
    // Normalized, lower-case image name including the .exe suffix.
    std::wstring imageName;
    bool includeDescendants = false;
};

struct ProcessTarget {
    DWORD pid = 0;
    DWORD parentPid = 0;
    std::wstring imageName;
    uint64_t creationTime = 0;
};

// Accepts an executable base name such as "chrome" or "chrome.exe". Paths,
// wildcards and other invalid file-name characters are rejected rather than
// treated as a pattern, so the blast radius stays easy to predict.
std::wstring normalizeImageName(const std::wstring& text);

// Enumerates all processes visible to the caller. Throws if the snapshot itself
// cannot be created; per-process metadata failures only leave creationTime at 0.
std::vector<ProcessInfo> snapshotProcesses();

// Pure selection over a snapshot. Returns matching roots (and, when requested,
// all of their descendants), de-duplicated and ordered by PID ascending.
std::vector<ProcessTarget> selectProcesses(const std::vector<ProcessInfo>& processes,
                                           const ProcessSelector& selector);

}  // namespace wp
