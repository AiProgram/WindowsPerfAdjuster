#include "child_process.h"

#include <algorithm>
#include <chrono>

#include "winapi.h"

namespace wp {

namespace {

void closePipeHandle(HANDLE& handle) {
    if (handle != nullptr) {
        CloseHandle(handle);
        handle = nullptr;
    }
}

}  // namespace

ChildProcess::ChildProcess(const std::vector<std::wstring>& arguments) {
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;

    HANDLE inRead = nullptr;
    HANDLE inWrite = nullptr;
    HANDLE outRead = nullptr;
    HANDLE outWrite = nullptr;

    auto closeAll = [&]() {
        closePipeHandle(inRead);
        closePipeHandle(inWrite);
        closePipeHandle(outRead);
        closePipeHandle(outWrite);
    };

    if (!CreatePipe(&inRead, &inWrite, &security, 0)) {
        const DWORD error = GetLastError();
        closeAll();
        throwWin32(L"CreatePipe(stdin)", error);
    }
    if (!CreatePipe(&outRead, &outWrite, &security, 0)) {
        const DWORD error = GetLastError();
        closeAll();
        throwWin32(L"CreatePipe(stdout)", error);
    }
    // Only the child ends stay inheritable. The controller ends must not leak
    // into other worker processes, otherwise pipe EOF would never be observed.
    if (!SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0)) {
        const DWORD error = GetLastError();
        closeAll();
        throwWin32(L"SetHandleInformation", error);
    }

    const std::wstring application = executablePath();
    std::wstring commandLine = quoteArg(application);
    for (const std::wstring& argument : arguments) {
        commandLine += L" ";
        commandLine += quoteArg(argument);
    }
    std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = inRead;
    startup.hStdOutput = outWrite;
    startup.hStdError = outWrite;

    PROCESS_INFORMATION processInfo{};
    const BOOL created = CreateProcessW(application.c_str(), mutableCommandLine.data(), nullptr, nullptr,
                                        TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &processInfo);
    const DWORD createError = created ? ERROR_SUCCESS : GetLastError();

    // These ends belong to the child and must not stay open in the controller.
    closePipeHandle(inRead);
    closePipeHandle(outWrite);

    if (!created) {
        closePipeHandle(inWrite);
        closePipeHandle(outRead);
        throwWin32(L"CreateProcessW(worker)", createError);
    }

    CloseHandle(processInfo.hThread);
    hProcess_ = processInfo.hProcess;
    pid_ = processInfo.dwProcessId;
    hInWrite_ = inWrite;
    hOutRead_ = outRead;

    try {
        reader_ = std::thread([this]() { readerLoop(); });
    } catch (...) {
        cleanup();
        throw;
    }
}

ChildProcess::~ChildProcess() {
    cleanup();
}

void ChildProcess::cleanup() {
    closeInput();
    if (hProcess_ != nullptr) {
        if (WaitForSingleObject(hProcess_, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(hProcess_, 1);
            WaitForSingleObject(hProcess_, 2000);
        }
    }
    if (reader_.joinable()) {
        reader_.join();
    }
    closePipeHandle(hOutRead_);
    closePipeHandle(hProcess_);
    pid_ = 0;
}

void ChildProcess::readerLoop() {
    char buffer[4096];
    for (;;) {
        DWORD read = 0;
        const BOOL ok = ReadFile(hOutRead_, buffer, sizeof(buffer), &read, nullptr);
        if (!ok || read == 0) {
            break;
        }
        std::vector<std::string> completed;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            partial_.append(buffer, read);
            for (;;) {
                const size_t newline = partial_.find('\n');
                if (newline == std::string::npos) {
                    break;
                }
                std::string line = partial_.substr(0, newline);
                partial_.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                completed.push_back(std::move(line));
            }
        }
        if (!completed.empty()) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (std::string& line : completed) {
                    lines_.push_back(std::move(line));
                }
            }
            condition_.notify_all();
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!partial_.empty()) {
            if (partial_.back() == '\r') {
                partial_.pop_back();
            }
            lines_.push_back(std::move(partial_));
            partial_.clear();
        }
        eof_ = true;
    }
    condition_.notify_all();
}

std::string ChildProcess::readLine(int timeoutMs) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!condition_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                             [this]() { return !lines_.empty() || eof_; })) {
        fail(L"等待工作进程响应超时（" + std::to_wstring(timeoutMs) + L" ms）");
    }
    if (lines_.empty()) {
        fail(L"工作进程在发送预期消息前退出");
    }
    std::string line = std::move(lines_.front());
    lines_.pop_front();
    return line;
}

void ChildProcess::sendLine(const std::string& line) {
    if (hInWrite_ == nullptr) {
        fail(L"工作进程的标准输入已关闭");
    }
    const std::string payload = line + "\n";
    size_t offset = 0;
    while (offset < payload.size()) {
        DWORD written = 0;
        if (!WriteFile(hInWrite_, payload.data() + offset, static_cast<DWORD>(payload.size() - offset),
                       &written, nullptr)) {
            throwLastError(L"WriteFile(worker stdin)");
        }
        offset += written;
    }
}

void ChildProcess::closeInput() {
    if (hInWrite_ != nullptr) {
        CloseHandle(hInWrite_);
        hInWrite_ = nullptr;
    }
}

bool ChildProcess::waitForExit(DWORD timeoutMs) {
    if (hProcess_ == nullptr) {
        return true;
    }
    return WaitForSingleObject(hProcess_, timeoutMs) == WAIT_OBJECT_0;
}

void ChildProcess::terminate() {
    if (hProcess_ != nullptr) {
        TerminateProcess(hProcess_, 1);
    }
}

DWORD ChildProcess::exitCode() const {
    DWORD code = 0;
    if (hProcess_ != nullptr) {
        GetExitCodeProcess(hProcess_, &code);
    }
    return code;
}

}  // namespace wp
