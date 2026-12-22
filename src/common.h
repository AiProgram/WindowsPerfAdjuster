#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace wp {

inline constexpr const wchar_t* kVersionText = L"1.0.0";

std::string toUtf8(const std::wstring& text);
std::wstring fromUtf8(const std::string& text);

std::wstring win32ErrorText(DWORD code);
[[noreturn]] void throwWin32(const wchar_t* what, DWORD code);
[[noreturn]] void throwLastError(const wchar_t* what);
[[noreturn]] void fail(const std::wstring& message);

// Console output that works both on a Windows console and when redirected.
void out(const std::wstring& text);
void outLine(const std::wstring& text = L"");

void writeAll(HANDLE handle, const void* data, size_t size);
void writeTextFileUtf8(const std::wstring& path, const std::string& content);

std::wstring formatDouble(double value, int precision);
std::wstring formatBytes(uint64_t bytes);
std::wstring quoteArg(const std::wstring& arg);
std::wstring executablePath();
std::wstring trim(const std::wstring& value);
std::wstring toLower(std::wstring value);

std::string jsonString(const std::wstring& value);
std::string jsonNumber(double value, int precision = 3);
std::string nowIso8601Utc();

std::vector<int> parseIndexList(const std::wstring& text, int maxExclusive,
                                const wchar_t* what);

}  // namespace wp
