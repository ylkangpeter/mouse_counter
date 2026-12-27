#include "test_harness.h"

#include "core/utf8.h"

#include <windows.h>

#include <iostream>
#include <string>

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    auto& opts = mcr::test::Options();
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--filter" && i + 1 < argc) {
            opts.filter = mcr::core::WideToUtf8(argv[++i]);
        } else if (arg == L"--capture-dir" && i + 1 < argc) {
            opts.captureDir = argv[++i];
        } else if (arg == L"--capture-db" && i + 1 < argc) {
            opts.captureDb = argv[++i];
        }
    }

    int passed = 0;
    int failed = 0;
    int skipped = 0;

    for (const auto& tc : mcr::test::Registry()) {
        std::string name(tc.name);
        if (!opts.filter.empty() && name.find(opts.filter) == std::string::npos) {
            skipped++;
            continue;
        }
        try {
            tc.fn();
            std::cout << "[PASS] " << name << "\n";
            passed++;
        } catch (const std::exception& ex) {
            std::cerr << "[FAIL] " << name << "\n       " << ex.what() << "\n";
            failed++;
        } catch (...) {
            std::cerr << "[FAIL] " << name << "\n       Unknown exception\n";
            failed++;
        }
    }

    std::cout << "\nSummary: " << passed << " passed, " << failed << " failed";
    if (skipped > 0) std::cout << ", " << skipped << " skipped";
    std::cout << ".\n";
    return failed == 0 ? 0 : 1;
}
