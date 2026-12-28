#pragma once

#include "common.h"

#include <psapi.h>

#include <cstdint>
#include <string>
#include <vector>

#ifndef PROCESS_SET_LIMITED_INFORMATION
#define PROCESS_SET_LIMITED_INFORMATION 0x2000
#endif

namespace wp {

struct Handle {
    HANDLE h = nullptr;

    Handle() = default;
    explicit Handle(HANDLE handle) : h(handle) {}
    ~Handle() { reset(); }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    Handle(Handle&& other) noexcept : h(other.h) { other.h = nullptr; }
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            reset();
            h = other.h;
            other.h = nullptr;
        }
        return *this;
    }

    HANDLE get() const { return h; }
    explicit operator bool() const { return h != nullptr; }

    void reset(HANDLE handle = nullptr) {
        if (h != nullptr) {
            CloseHandle(h);
        }
        h = handle;
    }
};

uint32_t processorGroupCount();
uint32_t activeCpuCountAll();
uint32_t activeCpuCountGroup(int group);
std::wstring nativeArchitecture();
bool isArm64Host();

Handle openProcess(DWORD pid, DWORD access);
std::wstring processImagePath(DWORD pid);
std::wstring processImagePath(HANDLE process);
// Raw process creation FILETIME (100 ns ticks since 1601).
uint64_t processCreationTime(HANDLE process);

struct AffinityInfo {
    uint64_t processMask = 0;
    uint64_t systemMask = 0;
};

AffinityInfo getAffinity(HANDLE process);
void setAffinity(HANDLE process, uint64_t mask);
std::vector<int> indicesFromMask(uint64_t mask);
std::vector<int> firstIndices(uint64_t mask, size_t count);
uint64_t buildMask(const std::vector<int>& indices);
std::wstring maskRanges(uint64_t mask);
std::wstring joinInts(const std::vector<int>& values);
int bitCount(uint64_t value);

std::wstring priorityClassName(DWORD priorityClass);
bool parsePriorityClass(const std::wstring& text, DWORD& priorityClass);
DWORD getPriorityClass(HANDLE process);
void setPriorityClass(HANDLE process, DWORD priorityClass);

struct CpuSetInfo {
    uint32_t id = 0;
    uint16_t group = 0;
    uint8_t logicalIndex = 0;
    uint8_t coreIndex = 0;
    uint8_t efficiencyClass = 0;
};

std::vector<CpuSetInfo> systemCpuSets();
std::vector<uint32_t> cpuSetIdsForLogical(const std::vector<CpuSetInfo>& sets,
                                          const std::vector<int>& logicalIndices,
                                          uint16_t group = 0);
std::vector<uint32_t> getDefaultCpuSets(HANDLE process);
void setDefaultCpuSets(HANDLE process, const std::vector<uint32_t>& ids);

struct PowerThrottleState {
    uint32_t version = 0;
    uint32_t controlMask = 0;
    uint32_t stateMask = 0;
    bool executionSpeed = false;
};

PowerThrottleState getPowerThrottle(HANDLE process);
PowerThrottleState setPowerThrottle(HANDLE process, bool enableExecutionSpeed);

uint32_t getMemoryPriority(HANDLE process);
void setMemoryPriority(HANDLE process, uint32_t priority);
std::wstring memoryPriorityName(uint32_t priority);
bool parseMemoryPriority(const std::wstring& text, uint32_t& priority);

struct MemoryStats {
    uint64_t workingSetBytes = 0;
    uint64_t privateBytes = 0;
    uint64_t pageFaultCount = 0;
};

MemoryStats getMemoryStats(HANDLE process);
void trimWorkingSet(HANDLE process);
double processCpuSeconds(HANDLE process);

Handle createJob();
void setJobKillOnClose(HANDLE job);
void assignToJob(HANDLE job, HANDLE process);
void setJobCpuHardCap(HANDLE job, int percent);

struct JobCpuInfo {
    bool enabled = false;
    bool hardCap = false;
    int percent = 0;
};

JobCpuInfo queryJobCpu(HANDLE job);

}  // namespace wp
