#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace mcr::test {

struct TestCaseEntry {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<TestCaseEntry>& Registry() {
    static std::vector<TestCaseEntry> tests;
    return tests;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        Registry().push_back(TestCaseEntry{name, std::move(fn)});
    }
};

struct TestOptions {
    std::string filter;
    std::wstring captureDir;
    std::wstring captureDb;
};

inline TestOptions& Options() {
    static TestOptions opts;
    return opts;
}

inline void Fail(const char* file, int line, const std::string& msg) {
    std::ostringstream oss;
    oss << file << ":" << line << ": " << msg;
    throw std::runtime_error(oss.str());
}

} // namespace mcr::test

#define MCR_CONCAT_IMPL(a, b) a##b
#define MCR_CONCAT(a, b) MCR_CONCAT_IMPL(a, b)

#define TEST_CASE(name_str) \
    static void MCR_CONCAT(test_fn_, __LINE__)(); \
    static ::mcr::test::Registrar MCR_CONCAT(test_reg_, __LINE__)(name_str, &MCR_CONCAT(test_fn_, __LINE__)); \
    static void MCR_CONCAT(test_fn_, __LINE__)()

#define CHECK(expr) \
    do { \
        if (!(expr)) { \
            ::mcr::test::Fail(__FILE__, __LINE__, std::string("CHECK failed: ") + #expr); \
        } \
    } while (0)

#define CHECK_EQ(actual, expected) \
    do { \
        const auto _a = (actual); \
        const auto _e = (expected); \
        if (!(_a == _e)) { \
            std::ostringstream _oss; \
            _oss << "CHECK_EQ failed: " << #actual << " != " << #expected; \
            ::mcr::test::Fail(__FILE__, __LINE__, _oss.str()); \
        } \
    } while (0)

#define CHECK_NEAR(actual, expected, tol) \
    do { \
        const double _a = static_cast<double>(actual); \
        const double _e = static_cast<double>(expected); \
        const double _t = static_cast<double>(tol); \
        if (std::fabs(_a - _e) > _t) { \
            std::ostringstream _oss; \
            _oss << "CHECK_NEAR failed: " << _a << " vs " << _e << " (tol " << _t << ")"; \
            ::mcr::test::Fail(__FILE__, __LINE__, _oss.str()); \
        } \
    } while (0)
