#include "infra/startup_manager.h"

#include "core/utf8.h"

#include <windows.h>

#include <cstdio>

namespace mcr::infra {

StartupManager::StartupManager(std::wstring runKeySubPath, std::wstring valueName)
    : runKeySubPath_(std::move(runKeySubPath)), valueName_(std::move(valueName)) {}

bool StartupManager::IsEnabled() const {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, runKeySubPath_.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD byteSize = 0;
    const LONG rc = RegQueryValueExW(key, valueName_.c_str(), nullptr, &type, nullptr, &byteSize);
    bool enabled = false;
    if (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && byteSize >= sizeof(wchar_t)) {
        std::wstring value(byteSize / sizeof(wchar_t), L'\0');
        if (RegQueryValueExW(key, valueName_.c_str(), nullptr, &type, reinterpret_cast<BYTE*>(value.data()), &byteSize) == ERROR_SUCCESS) {
            while (!value.empty() && (value.back() == L'\0' || value.back() == L' ' || value.back() == L'\t')) {
                value.pop_back();
            }
            enabled = !value.empty();
        }
    }
    RegCloseKey(key);
    return enabled;
}

bool StartupManager::SetEnabled(bool enabled, std::string* errorOut) {
    HKEY key = nullptr;
    const LONG openRc = RegOpenKeyExW(HKEY_CURRENT_USER, runKeySubPath_.c_str(), 0, KEY_SET_VALUE, &key);
    if (openRc != ERROR_SUCCESS) {
        if (errorOut) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "Unable to open Windows startup registry key (error %ld).", openRc);
            *errorOut = buf;
        }
        return false;
    }

    LONG rc = ERROR_SUCCESS;
    if (enabled) {
        const std::wstring exePath = core::GetExecutablePath();
        const std::wstring quoted = L"\"" + exePath + L"\"";
        const DWORD bytes = static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(key, valueName_.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(quoted.c_str()), bytes);
    } else {
        rc = RegDeleteValueW(key, valueName_.c_str());
        if (rc == ERROR_FILE_NOT_FOUND) {
            rc = ERROR_SUCCESS;
        }
    }

    RegCloseKey(key);
    if (rc != ERROR_SUCCESS && errorOut) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "Unable to update Windows startup registry value (error %ld).", rc);
        *errorOut = buf;
    }
    return rc == ERROR_SUCCESS;
}

} // namespace mcr::infra
