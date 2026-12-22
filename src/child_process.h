#pragma once

#include "common.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace wp {

// Launches this executable as a worker with redirected stdin/stdout pipes.
class ChildProcess {
public:
    explicit ChildProcess(const std::vector<std::wstring>& arguments);
    ~ChildProcess();

    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    DWORD pid() const { return pid_; }
    HANDLE handle() const { return hProcess_; }

    std::string readLine(int timeoutMs = 5000);
    void sendLine(const std::string& line);
    void closeInput();
    bool waitForExit(DWORD timeoutMs);
    void terminate();
    DWORD exitCode() const;

private:
    void readerLoop();
    void cleanup();

    HANDLE hProcess_ = nullptr;
    DWORD pid_ = 0;
    HANDLE hInWrite_ = nullptr;
    HANDLE hOutRead_ = nullptr;

    std::thread reader_;
    std::mutex mutex_;
    std::condition_variable condition_;
    std::deque<std::string> lines_;
    std::string partial_;
    bool eof_ = false;
};

}  // namespace wp
