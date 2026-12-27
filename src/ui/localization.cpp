#include "ui/localization.h"

#include "core/models.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace mcr::ui {

namespace {

std::atomic<int> g_language{static_cast<int>(AppLanguage::En)};

struct TextPair {
    const char* key;
    const wchar_t* en;
    const wchar_t* zh;
};

static constexpr TextPair kStrings[] = {
    {"AppTitle", L"Mouse Counter", L"键鼠计数器"},
    {"Live", L"Live", L"实时监控中"},
    {"NavOverview", L"Overview", L"总览"},
    {"NavHistory", L"History", L"历史记录"},
    {"NavKeys", L"Keys", L"按键分布"},

    {"CardKeyboard", L"Keyboard", L"键盘按键"},
    {"CardLeftClick", L"Left Click", L"鼠标左键"},
    {"CardRightClick", L"Right Click", L"鼠标右键"},
    {"Today", L"Today", L"今日"},
    {"AllTime", L"All-time", L"累计"},

    {"ChartTitle", L"Activity Trend", L"活动趋势"},
    {"Range7D", L"7D", L"7天"},
    {"Range30D", L"30D", L"30天"},
    {"Range1Y", L"1Y", L"1年"},
    {"RangeAll", L"All", L"全部"},
    {"ModeDaily", L"Daily", L"按日"},
    {"ModeWeekly", L"Weekly", L"按周"},
    {"ChartEmpty", L"No activity recorded yet. Start typing or clicking!", L"暂无统计数据，开始打字或点击即可记录！"},
    {"TotalLabel", L"Total", L"总计"},

    {"SearchDate", L"Search date (e.g. 2026-03)...", L"搜索日期（如 2026-03）..."},
    {"SearchKey", L"Search key name...", L"搜索按键名称..."},
    {"ExportCsv", L"Export CSV", L"导出 CSV"},
    {"ColDate", L"Date", L"日期"},
    {"ColKeyboard", L"Keyboard", L"键盘按键"},
    {"ColLeft", L"Left Click", L"鼠标左键"},
    {"ColRight", L"Right Click", L"鼠标右键"},
    {"ColTotal", L"Total", L"总计"},
    {"KeysEmpty", L"No key presses recorded yet.", L"暂无按键分布数据。"},
    {"KeyColRank", L"#", L"#"},
    {"KeyColKey", L"Key", L"按键"},
    {"KeyColDist", L"Distribution", L"分布比例"},
    {"KeyColPresses", L"Presses", L"按压次数"},
    {"KeyColShare", L"Share", L"占比"},

    {"StatusNotSavedYet", L"Ready", L"就绪"},
    {"LangSwitch", L"中文", L"EN"},
    {"ThemeTooltipDark", L"Switch to Light theme", L"切换到浅色主题"},
    {"ThemeTooltipLight", L"Switch to Dark theme", L"切换到深色主题"},

    {"MenuImport", L"Import Historical Data (.txt / .csv / .db)...", L"导入历史数据 (.txt / .csv / .db)..."},
    {"MenuExport", L"Export Daily Data (CSV)...", L"导出每日数据 (CSV)..."},
    {"MenuStartup", L"Launch at Windows Startup", L"开机自动启动"},
    {"MenuStartMin", L"Start Minimized to Tray", L"启动时最小化到托盘"},
    {"MenuOpenFolder", L"Open Data Folder", L"打开数据目录"},
    {"MenuThemeSystem", L"Theme: Follow System", L"主题：跟随系统"},
    {"MenuThemeDark", L"Theme: Dark", L"主题：深色"},
    {"MenuThemeLight", L"Theme: Light", L"主题：浅色"},

    {"TrayOpen", L"Open Dashboard", L"打开主界面"},
    {"TrayKeys", L"Key Distribution", L"按键分布统计"},
    {"TrayImport", L"Import Historical Data...", L"导入历史数据..."},
    {"TrayExit", L"Exit", L"退出程序"},

    {"ImportDialogTitle", L"Select Historical Data File", L"选择历史数据文件"},
    {"ImportSuccessTitle", L"Import Complete", L"导入完成"},
    {"ImportErrorTitle", L"Import Failed", L"导入失败"},
    {"ImportFlushError", L"Could not save current statistics before import. Import was canceled to protect your live data.", L"导入前无法保存当前统计数据。为保护实时数据，已取消导入。"},
    {"DbLoadError", L"Failed to load existing statistics from the database. Exiting safely to prevent overwriting data.", L"无法从数据库加载现有统计数据。为防止覆盖数据，程序将安全退出。"},
    {"ExportDialogTitle", L"Export Daily Statistics", L"导出每日统计数据"},
    {"ExportSuccessTitle", L"Export Complete", L"导出完成"},
    {"ExportErrorTitle", L"Export Failed", L"导出失败"},
    {"StartupErrorTitle", L"Startup Setting Error", L"开机启动设置失败"},
};

} // namespace

AppLanguage Localization::Current() noexcept {
    return static_cast<AppLanguage>(g_language.load(std::memory_order_relaxed));
}

void Localization::SetLanguage(AppLanguage lang) noexcept {
    g_language.store(static_cast<int>(lang), std::memory_order_relaxed);
}

AppLanguage Localization::Parse(std::string_view code) noexcept {
    return core::EqualsIgnoreCaseAscii(code, "zh") ? AppLanguage::Zh : AppLanguage::En;
}

const char* Localization::ToCode(AppLanguage lang) noexcept {
    return lang == AppLanguage::Zh ? "zh" : "en";
}

std::wstring Localization::T(std::string_view key) {
    const bool isZh = Current() == AppLanguage::Zh;
    for (const auto& entry : kStrings) {
        if (key == entry.key) {
            return isZh ? entry.zh : entry.en;
        }
    }
    return std::wstring(key.begin(), key.end());
}

std::wstring Localization::FormatInt(int64_t value) {
    const bool neg = value < 0;
    uint64_t absVal = neg ? (static_cast<uint64_t>(-(value + 1)) + 1ULL) : static_cast<uint64_t>(value);

    wchar_t digits[32];
    int len = 0;
    if (absVal == 0) {
        digits[len++] = L'0';
    } else {
        while (absVal > 0) {
            digits[len++] = static_cast<wchar_t>(L'0' + (absVal % 10ULL));
            absVal /= 10ULL;
        }
    }

    std::wstring out;
    out.reserve(static_cast<size_t>(len + len / 3 + 2));
    if (neg) out.push_back(L'-');
    for (int i = len - 1; i >= 0; --i) {
        out.push_back(digits[i]);
        if (i > 0 && (i % 3) == 0) {
            out.push_back(L',');
        }
    }
    return out;
}

std::wstring Localization::FormatCompact(int64_t value) {
    wchar_t buf[32];
    if (value >= 1000000) {
        double v = static_cast<double>(value) / 1000000.0;
        if (std::abs(v - std::round(v)) < 0.05) {
            std::swprintf(buf, 32, L"%.0fM", v);
        } else {
            std::swprintf(buf, 32, L"%.1fM", v);
        }
        return buf;
    }
    if (value >= 1000) {
        double v = static_cast<double>(value) / 1000.0;
        if (std::abs(v - std::round(v)) < 0.05) {
            std::swprintf(buf, 32, L"%.0fK", v);
        } else {
            std::swprintf(buf, 32, L"%.1fK", v);
        }
        return buf;
    }
    return FormatInt(value);
}

std::wstring Localization::FormatOneDecimal(double value) {
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%.1f%%", value);
    return buf;
}

std::wstring Localization::ReplaceToken(std::wstring templ, std::wstring_view token, std::wstring_view replacement) {
    size_t pos = templ.find(token);
    if (pos != std::wstring::npos) {
        templ.replace(pos, token.size(), replacement);
    }
    return templ;
}

std::wstring Localization::HistorySummary(size_t days, int64_t events) {
    if (Current() == AppLanguage::Zh) {
        return FormatInt(static_cast<int64_t>(days)) + L" 天  ·  " + FormatInt(events) + L" 次操作";
    }
    return FormatInt(static_cast<int64_t>(days)) + L" days  ·  " + FormatInt(events) + L" events";
}

std::wstring Localization::KeysSummary(size_t keys, int64_t presses) {
    if (Current() == AppLanguage::Zh) {
        return FormatInt(static_cast<int64_t>(keys)) + L" 个按键  ·  " + FormatInt(presses) + L" 次按压";
    }
    return FormatInt(static_cast<int64_t>(keys)) + L" keys  ·  " + FormatInt(presses) + L" presses";
}

std::wstring Localization::StatusToday(int64_t count) {
    return (Current() == AppLanguage::Zh ? L"今日总计: " : L"Today: ") + FormatInt(count);
}

std::wstring Localization::StatusActiveDays(int days) {
    return (Current() == AppLanguage::Zh ? L"活跃天数: " : L"Active Days: ") + FormatInt(days);
}

std::wstring Localization::StatusSaved(std::wstring_view hhmmss) {
    return std::wstring(Current() == AppLanguage::Zh ? L"已保存 " : L"Saved ") + std::wstring(hhmmss);
}

std::wstring Localization::ChartInsight(bool weekly, int64_t peak, int64_t avg) {
    if (Current() == AppLanguage::Zh) {
        return L"峰值 " + FormatCompact(peak) + (weekly ? L"  ·  周均 " : L"  ·  日均 ") + FormatCompact(avg);
    }
    return L"Peak " + FormatCompact(peak) + L"  ·  Avg " + FormatCompact(avg) + (weekly ? L"/wk" : L"/day");
}

std::wstring Localization::TrayToday(int64_t kb, int64_t left, int64_t right) {
    if (Current() == AppLanguage::Zh) {
        return L"今日: 键 " + FormatInt(kb) + L" · 左 " + FormatInt(left) + L" · 右 " + FormatInt(right);
    }
    return L"Today: K " + FormatInt(kb) + L" · L " + FormatInt(left) + L" · R " + FormatInt(right);
}

std::wstring Localization::ImportCsvSuccess(int imported, int skipped, int64_t homeKeys) {
    if (Current() == AppLanguage::Zh) {
        return L"已导入 " + FormatInt(imported) + L" 天数据。\n跳过 " + FormatInt(skipped) +
               L" 天已存在记录。\n已映射 " + FormatInt(homeKeys) + L" 次键盘按键到 Home 键。";
    }
    return L"Imported " + FormatInt(imported) + L" day(s).\nSkipped " + FormatInt(skipped) +
           L" existing day(s).\nMapped " + FormatInt(homeKeys) + L" key presses to Home.";
}

std::wstring Localization::ImportDbSuccess(int imported, int skipped) {
    if (Current() == AppLanguage::Zh) {
        return L"已从数据库导入 " + FormatInt(imported) + L" 天数据。\n跳过 " + FormatInt(skipped) + L" 天已存在记录。";
    }
    return L"Imported " + FormatInt(imported) + L" day(s) from database.\nSkipped " + FormatInt(skipped) + L" existing day(s).";
}

std::wstring Localization::ExportSuccess(std::wstring_view path) {
    return std::wstring(Current() == AppLanguage::Zh ? L"每日统计数据已导出至：\n" : L"Daily statistics saved to:\n") +
           std::wstring(path);
}

} // namespace mcr::ui
