#include "infra/settings_store.h"

#include "core/json_settings.h"
#include "core/utf8.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace mcr::infra {

SettingsStore::SettingsStore(std::wstring filePath, AppLogger* logger)
    : filePath_(filePath.empty() ? (core::GetExecutableDirectory() + L"\\config.json") : std::move(filePath)),
      logger_(logger),
      current_(LoadInternal()) {}

core::AppSettings SettingsStore::LoadInternal() {
    core::AppSettings defaults;
    defaults.Normalize();

    std::error_code ec;
    if (!std::filesystem::exists(filePath_, ec) || ec) {
        return defaults;
    }

    HANDLE h = CreateFileW(
        filePath_.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return defaults;
    }

    std::string content;
    LARGE_INTEGER fileSize{};
    if (GetFileSizeEx(h, &fileSize) && fileSize.QuadPart > 0 && fileSize.QuadPart < 4 * 1024 * 1024) {
        content.resize(static_cast<size_t>(fileSize.QuadPart));
        DWORD readBytes = 0;
        if (!ReadFile(h, content.data(), static_cast<DWORD>(content.size()), &readBytes, nullptr)) {
            content.clear();
        } else {
            content.resize(readBytes);
        }
    }
    CloseHandle(h);

    if (content.empty()) {
        return defaults;
    }

    core::AppSettings loaded;
    std::string err;
    if (!core::JsonSettings::Parse(content, loaded, &err)) {
        if (logger_) {
            logger_->Error("Failed to load config.json; using defaults", err);
        }
        return defaults;
    }
    return loaded;
}

bool SettingsStore::Save() {
    std::lock_guard<std::mutex> lock(mutex_);
    current_.Normalize();
    const std::string json = core::JsonSettings::Serialize(current_);

    const std::wstring tempPath = filePath_ + L".tmp";
    try {
        std::filesystem::path p(filePath_);
        if (p.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(p.parent_path(), ec);
        }

        HANDLE h = CreateFileW(
            tempPath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            if (logger_) logger_->Error("Failed to create temp config.json.tmp");
            return false;
        }

        DWORD written = 0;
        const BOOL ok = WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
        FlushFileBuffers(h);
        CloseHandle(h);

        if (!ok || written != static_cast<DWORD>(json.size())) {
            DeleteFileW(tempPath.c_str());
            if (logger_) logger_->Error("Failed to write config.json.tmp");
            return false;
        }

        if (!MoveFileExW(tempPath.c_str(), filePath_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tempPath.c_str());
            if (logger_) logger_->Error("Failed to atomically replace config.json");
            return false;
        }
        return true;
    } catch (const std::exception& ex) {
        DeleteFileW(tempPath.c_str());
        if (logger_) logger_->Error("Failed to save config.json", ex.what());
        return false;
    }
}

} // namespace mcr::infra
