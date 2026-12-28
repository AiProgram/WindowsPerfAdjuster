#include "process_group.h"

#include <algorithm>
#include <cwchar>
#include <queue>
#include <set>

#include <tlhelp32.h>

#include "winapi.h"

namespace wp {

namespace {

bool isInvalidImageNameCharacter(wchar_t c) {
    return c < 0x20 || c == L'<' || c == L'>' || c == L':' || c == L'"' || c == L'/' ||
           c == L'\\' || c == L'|' || c == L'?' || c == L'*';
}

bool endsWithIgnoreCase(const std::wstring& text, const std::wstring& suffix) {
    return text.size() >= suffix.size() &&
           _wcsnicmp(text.data() + text.size() - suffix.size(), suffix.data(), suffix.size()) == 0;
}

std::wstring trimTrailingDotsAndSpaces(std::wstring text) {
    while (!text.empty() && (text.back() == L'.' || text.back() == L' ')) {
        text.pop_back();
    }
    return text;
}

}  // namespace

std::wstring normalizeImageName(const std::wstring& text) {
    const std::wstring name = trim(text);
    if (name.empty()) {
        fail(L"--app 需要非空的映像名，例如 chrome 或 chrome.exe");
    }
    for (wchar_t c : name) {
        if (isInvalidImageNameCharacter(c)) {
            fail(L"--app 只接受可执行文件名（如 chrome 或 chrome.exe），不接受路径、通配符或命令行: " + name);
        }
    }
    std::wstring normalized = name;
    if (!endsWithIgnoreCase(normalized, L".exe")) {
        normalized += L".exe";
    }
    if (_wcsicmp(trimTrailingDotsAndSpaces(normalized).c_str(), L".exe") == 0) {
        fail(L"--app 缺少可执行文件名: " + name);
    }
    if (normalized.size() > 255) {
        fail(L"--app 映像名过长: " + name);
    }
    return toLower(normalized);
}

std::vector<ProcessInfo> snapshotProcesses() {
    Handle snapshot;
    // CreateToolhelp32Snapshot documents ERROR_BAD_LENGTH as a transient retry.
    for (int attempt = 0; attempt < 5; ++attempt) {
        const HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (raw != INVALID_HANDLE_VALUE) {
            snapshot.reset(raw);
            break;
        }
        const DWORD error = GetLastError();
        if (error != ERROR_BAD_LENGTH) {
            throwWin32(L"CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS)", error);
        }
    }
    if (!snapshot) {
        throwWin32(L"CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS)", ERROR_BAD_LENGTH);
    }

    std::vector<ProcessInfo> processes;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot.get(), &entry)) {
        do {
            ProcessInfo info;
            info.pid = entry.th32ProcessID;
            info.parentPid = entry.th32ParentProcessID;
            info.imageName = toLower(entry.szExeFile);
            processes.push_back(std::move(info));
        } while (Process32NextW(snapshot.get(), &entry));
        const DWORD error = GetLastError();
        if (error != ERROR_NO_MORE_FILES) {
            throwWin32(L"Process32NextW", error);
        }
    } else {
        const DWORD error = GetLastError();
        if (error != ERROR_NO_MORE_FILES) {
            throwWin32(L"Process32FirstW", error);
        }
    }

    for (ProcessInfo& info : processes) {
        if (info.pid == 0) {
            continue;
        }
        try {
            Handle process = openProcess(info.pid, PROCESS_QUERY_LIMITED_INFORMATION);
            info.creationTime = processCreationTime(process.get());
        } catch (const std::exception&) {
            // Protected or exiting processes still participate by their snapshot
            // name; an empty creationTime simply disables the PID-reuse check.
        }
    }
    return processes;
}

std::vector<ProcessTarget> selectProcesses(const std::vector<ProcessInfo>& processes,
                                           const ProcessSelector& selector) {
    const size_t count = processes.size();
    std::vector<bool> selected(count, false);
    std::queue<size_t> pending;
    std::set<size_t> queued;

    for (size_t i = 0; i < count; ++i) {
        const ProcessInfo& info = processes[i];
        const bool root = selector.byPid ? info.pid == selector.pid
                                          : (!selector.imageName.empty() && info.imageName == selector.imageName);
        if (root) {
            selected[i] = true;
            pending.push(i);
            queued.insert(i);
        }
    }

    if (selector.includeDescendants) {
        // Parent IDs come from the same snapshot; the queued set prevents cycles
        // and duplicate visits. Creation times reject an orphan whose parent PID
        // was later recycled by a newer, unrelated process.
        while (!pending.empty()) {
            const size_t parentIndex = pending.front();
            pending.pop();
            const ProcessInfo& parent = processes[parentIndex];
            for (size_t childIndex = 0; childIndex < count; ++childIndex) {
                const ProcessInfo& child = processes[childIndex];
                if (child.parentPid != parent.pid) {
                    continue;
                }
                if (queued.count(childIndex) != 0) {
                    continue;
                }
                if (parent.creationTime != 0 && child.creationTime != 0 &&
                    child.creationTime < parent.creationTime) {
                    continue;
                }
                selected[childIndex] = true;
                queued.insert(childIndex);
                pending.push(childIndex);
            }
        }
    }

    std::vector<ProcessTarget> targets;
    for (size_t i = 0; i < count; ++i) {
        if (!selected[i]) {
            continue;
        }
        ProcessTarget target;
        target.pid = processes[i].pid;
        target.parentPid = processes[i].parentPid;
        target.imageName = processes[i].imageName;
        target.creationTime = processes[i].creationTime;
        targets.push_back(std::move(target));
    }
    std::sort(targets.begin(), targets.end(), [](const ProcessTarget& a, const ProcessTarget& b) {
        return a.pid < b.pid;
    });
    return targets;
}

}  // namespace wp
