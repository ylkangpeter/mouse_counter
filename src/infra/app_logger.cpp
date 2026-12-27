#include "infra/app_logger.h"

#include "core/utf8.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>

namespace mcr::infra {

namespace {

HANDLE InvalidToNull(HANDLE h) noexcept {
    return h == INVALID_HANDLE_VALUE ? nullptr : h;
}

} // namespace

AppLogger::AppLogger(std::wstring logPath) {
    if (logPath.empty()) {
        logPath_ = core::GetExecutableDirectory() + L"\\log.txt";
    } else {
        logPath_ = std::move(logPath);
    }

    std::filesystem::path p(logPath_);
    backupPath_ = (p.parent_path() / (p.stem().wstring() + L".1" + p.extension().wstring())).wstring();

    std::lock_guard<std::mutex> lock(mutex_);
    OpenUnlocked();
}

AppLogger::~AppLogger() {
    Close();
}

void AppLogger::Info(std::string_view message) {
    Write("INFO", message);
}

void AppLogger::Warn(std::string_view message) {
    Write("WARN", message);
}

void AppLogger::Error(std::string_view message, std::string_view detail) {
    if (detail.empty()) {
        Write("ERROR", message);
        return;
    }
    std::string combined;
    combined.reserve(message.size() + 2 + detail.size());
    combined.append(message);
    combined.append(": ");
    combined.append(detail);
    Write("ERROR", combined);
}

void AppLogger::Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_) return;
    closed_ = true;
    if (fileHandle_) {
        CloseHandle(static_cast<HANDLE>(fileHandle_));
        fileHandle_ = nullptr;
    }
}

void AppLogger::EnsureParentDir() const {
    try {
        std::filesystem::path p(logPath_);
        if (p.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(p.parent_path(), ec);
        }
    } catch (...) {
        // Logging must never crash or show blocking popups.
    }
}

void AppLogger::OpenUnlocked() {
    EnsureParentDir();
    HANDLE h = CreateFileW(
        logPath_.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    fileHandle_ = InvalidToNull(h);
}

void AppLogger::RotateIfNeededUnlocked() {
    if (!fileHandle_) return;

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(static_cast<HANDLE>(fileHandle_), &size)) return;
    if (static_cast<unsigned long long>(size.QuadPart) < kMaxLogBytes) return;

    CloseHandle(static_cast<HANDLE>(fileHandle_));
    fileHandle_ = nullptr;

    MoveFileExW(logPath_.c_str(), backupPath_.c_str(), MOVEFILE_REPLACE_EXISTING);
}

void AppLogger::Write(const char* level, std::string_view message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_) return;

    try {
        RotateIfNeededUnlocked();
        if (!fileHandle_) {
            OpenUnlocked();
        }
        if (!fileHandle_) return;

        SYSTEMTIME st{};
        GetLocalTime(&st);

        char prefix[64];
        const int prefixLen = std::snprintf(
            prefix,
            sizeof(prefix),
            "%04u-%02u-%02u %02u:%02u:%02u.%03u [%s] ",
            st.wYear,
            st.wMonth,
            st.wDay,
            st.wHour,
            st.wMinute,
            st.wSecond,
            st.wMilliseconds,
            level);

        std::string line;
        line.reserve(static_cast<size_t>(std::max(0, prefixLen)) + message.size() + 2);
        if (prefixLen > 0) line.append(prefix, static_cast<size_t>(prefixLen));
        line.append(message);
        line.append("\r\n");

        DWORD written = 0;
        WriteFile(
            static_cast<HANDLE>(fileHandle_),
            line.data(),
            static_cast<DWORD>(line.size()),
            &written,
            nullptr);
    } catch (...) {
        // Logging must never crash or show blocking popups.
    }
}

} // namespace mcr::infra
