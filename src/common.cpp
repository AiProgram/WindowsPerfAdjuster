#include "common.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace wp {

namespace {

HANDLE stdoutHandle() {
    static HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    return handle;
}

}  // namespace

std::string toUtf8(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        throwLastError(L"WideCharToMultiByte");
    }
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size,
                        nullptr, nullptr);
    return result;
}

std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0);
    if (size <= 0) {
        throwLastError(L"MultiByteToWideChar");
    }
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::wstring win32ErrorText(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD length = FormatMessageW(flags, nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                        reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring message;
    if (length != 0 && buffer != nullptr) {
        message.assign(buffer, length);
        LocalFree(buffer);
        while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n' || message.back() == L' ')) {
            message.pop_back();
        }
    } else {
        message = L"未知错误";
    }
    return message + L" (Win32 error " + std::to_wstring(code) + L")";
}

void throwWin32(const wchar_t* what, DWORD code) {
    throw std::runtime_error(toUtf8(std::wstring(what) + L": " + win32ErrorText(code)));
}

void throwLastError(const wchar_t* what) {
    throwWin32(what, GetLastError());
}

void fail(const std::wstring& message) {
    throw std::runtime_error(toUtf8(message));
}

void writeAll(HANDLE handle, const void* data, size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    size_t writtenTotal = 0;
    while (writtenTotal < size) {
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(size - writtenTotal, 1u << 20));
        if (!WriteFile(handle, bytes + writtenTotal, chunk, &written, nullptr)) {
            throwLastError(L"WriteFile");
        }
        writtenTotal += written;
    }
}

void out(const std::wstring& text) {
    if (text.empty()) {
        return;
    }
    HANDLE handle = stdoutHandle();
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD mode = 0;
    if (GetConsoleMode(handle, &mode)) {
        size_t offset = 0;
        while (offset < text.size()) {
            DWORD written = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(text.size() - offset, 8192));
            if (!WriteConsoleW(handle, text.data() + offset, chunk, &written, nullptr)) {
                return;
            }
            offset += written;
        }
    } else {
        try {
            const std::string utf8 = toUtf8(text);
            writeAll(handle, utf8.data(), utf8.size());
        } catch (...) {
            // Output failure (for example a closed pipe) must not crash the demo.
        }
    }
}

void outLine(const std::wstring& text) {
    out(text + L"\n");
}

void writeTextFileUtf8(const std::wstring& path, const std::string& content) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        throwLastError((L"创建文件 " + path).c_str());
    }
    try {
        writeAll(file, content.data(), content.size());
        CloseHandle(file);
    } catch (...) {
        CloseHandle(file);
        throw;
    }
}

std::string readFileBytes(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        throwLastError((L"打开文件 " + path).c_str());
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0) {
        const DWORD error = GetLastError();
        CloseHandle(file);
        throwWin32((L"GetFileSizeEx " + path).c_str(), error);
    }
    std::string content(static_cast<size_t>(size.QuadPart), '\0');
    size_t offset = 0;
    try {
        while (offset < content.size()) {
            DWORD read = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(content.size() - offset, 1u << 20));
            if (!ReadFile(file, content.data() + offset, chunk, &read, nullptr)) {
                throwLastError((L"ReadFile " + path).c_str());
            }
            if (read == 0) {
                break;
            }
            offset += read;
        }
        content.resize(offset);
    } catch (...) {
        CloseHandle(file);
        throw;
    }
    CloseHandle(file);
    return content;
}

bool fileExists(const std::wstring& path) {
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::path(path), ec) && !ec;
}

void ensureDirectory(const std::wstring& path) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path), ec);
    if (ec && !fileExists(path)) {
        fail(L"无法创建目录 " + path + L": " + fromUtf8(ec.message()));
    }
}

void removeFileIfExists(const std::wstring& path) {
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(path), ec);
    if (ec) {
        fail(L"无法删除文件 " + path + L": " + fromUtf8(ec.message()));
    }
}

std::wstring absolutePath(const std::wstring& path) {
    std::error_code ec;
    const std::filesystem::path absolute = std::filesystem::absolute(std::filesystem::path(path), ec);
    if (ec) {
        fail(L"无法解析绝对路径 " + path + L": " + fromUtf8(ec.message()));
    }
    return absolute.lexically_normal().wstring();
}

std::wstring parentDirectory(const std::wstring& path) {
    return std::filesystem::path(path).parent_path().wstring();
}

std::wstring fileNameOf(const std::wstring& path) {
    return std::filesystem::path(path).filename().wstring();
}

std::wstring getEnvironmentVariable(const wchar_t* name) {
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0) {
        return {};
    }
    std::wstring value(required, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), required);
    value.resize(written);
    return value;
}

std::wstring localTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buffer[64];
    swprintf_s(buffer, L"%04u%02u%02u-%02u%02u%02u-%03u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
               st.wSecond, st.wMilliseconds);
    return buffer;
}

std::string base64Encode(const std::vector<unsigned char>& data) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const uint32_t b0 = data[i];
        const uint32_t b1 = i + 1 < data.size() ? data[i + 1] : 0;
        const uint32_t b2 = i + 2 < data.size() ? data[i + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        result.push_back(alphabet[(triple >> 18) & 0x3F]);
        result.push_back(alphabet[(triple >> 12) & 0x3F]);
        result.push_back(i + 1 < data.size() ? alphabet[(triple >> 6) & 0x3F] : '=');
        result.push_back(i + 2 < data.size() ? alphabet[triple & 0x3F] : '=');
    }
    return result;
}

std::vector<unsigned char> base64Decode(const std::string& text) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<unsigned char> result;
    uint32_t accumulator = 0;
    int bits = 0;
    for (char c : text) {
        if (c == '=') {
            break;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            continue;
        }
        const int v = value(c);
        if (v < 0) {
            fail(L"无效的 Base64 字符");
        }
        accumulator = (accumulator << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            result.push_back(static_cast<unsigned char>((accumulator >> bits) & 0xFF));
        }
    }
    return result;
}

std::wstring formatDouble(double value, int precision) {
    std::wostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(precision) << value;
    std::wstring result = stream.str();
    if (result == L"-0" || result == L"-0.0" || result == L"-0.00" || result == L"-0.000") {
        result.erase(0, 1);
    }
    return result;
}

std::wstring formatBytes(uint64_t bytes) {
    const wchar_t* units[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    const int precision = unit == 0 ? 0 : (value >= 100.0 ? 0 : 1);
    return formatDouble(value, precision) + L" " + units[unit];
}

std::wstring quoteArg(const std::wstring& arg) {
    if (arg.empty()) {
        return L"\"\"";
    }
    if (arg.find_first_of(L" \t\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring result = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
            backslashes = 0;
        } else {
            result.append(backslashes, L'\\');
            backslashes = 0;
            result.push_back(c);
        }
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

std::wstring executablePath() {
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            throwLastError(L"GetModuleFileNameW");
        }
        if (length < buffer.size() - 1) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring trim(const std::wstring& value) {
    size_t begin = 0;
    while (begin < value.size() && std::iswspace(value[begin])) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && std::iswspace(value[end - 1])) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::wstring toLower(std::wstring value) {
    for (wchar_t& c : value) {
        c = static_cast<wchar_t>(std::towlower(c));
    }
    return value;
}

std::string jsonString(const std::wstring& value) {
    const std::string utf8 = toUtf8(value);
    std::string result;
    result.push_back('"');
    for (unsigned char c : utf8) {
        switch (c) {
            case '"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\b': result += "\\b"; break;
            case '\f': result += "\\f"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:
                if (c < 0x20) {
                    char hex[8];
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(c));
                    result += hex;
                } else {
                    result.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    result.push_back('"');
    return result;
}

std::string jsonNumber(double value, int precision) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::string text = toUtf8(formatDouble(value, precision));
    if (text.find('.') != std::string::npos) {
        while (!text.empty() && text.back() == '0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
    }
    if (text == "-0" || text.empty()) {
        text = "0";
    }
    return text;
}

std::string nowIso8601Utc() {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02uZ", st.wYear, st.wMonth, st.wDay,
                  st.wHour, st.wMinute, st.wSecond);
    return buffer;
}

std::vector<int> parseIndexList(const std::wstring& text, int maxExclusive,
                                const wchar_t* what) {
    std::vector<int> values;
    std::wstring current;
    auto flush = [&](const std::wstring& token) {
        const std::wstring part = trim(token);
        if (part.empty()) {
            fail(std::wstring(what) + L" 中存在空项");
        }
        const size_t dash = part.find(L'-');
        auto parseOne = [&](const std::wstring& item) -> int {
            if (item.empty() || item.find_first_not_of(L"0123456789") != std::wstring::npos) {
                fail(std::wstring(what) + L" 不是有效的 CPU 编号列表: " + text);
            }
            try {
                const long long value = std::stoll(item);
                if (value < 0 || value >= maxExclusive) {
                    fail(std::wstring(what) + L" 超出范围 [0, " + std::to_wstring(maxExclusive - 1) + L"]: " + item);
                }
                return static_cast<int>(value);
            } catch (const std::invalid_argument&) {
                fail(std::wstring(what) + L" 不是有效的 CPU 编号列表: " + text);
            } catch (const std::out_of_range&) {
                fail(std::wstring(what) + L" 数值过大: " + item);
            }
        };
        if (dash == std::wstring::npos) {
            values.push_back(parseOne(part));
        } else {
            if (part.find(L'-', dash + 1) != std::wstring::npos) {
                fail(std::wstring(what) + L" 范围格式错误: " + part);
            }
            const int first = parseOne(trim(part.substr(0, dash)));
            const int last = parseOne(trim(part.substr(dash + 1)));
            if (last < first) {
                fail(std::wstring(what) + L" 范围起点大于终点: " + part);
            }
            for (int i = first; i <= last; ++i) {
                values.push_back(i);
            }
        }
    };

    for (wchar_t c : text) {
        if (c == L',' || c == L';') {
            flush(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    flush(current);
    if (values.empty()) {
        fail(std::wstring(what) + L" 不能为空");
    }
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

}  // namespace wp
