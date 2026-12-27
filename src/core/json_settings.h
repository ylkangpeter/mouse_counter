#pragma once

#include "core/models.h"

#include <string>
#include <string_view>

namespace mcr::core {

class JsonSettings {
public:
    static bool Parse(std::string_view jsonText, AppSettings& out, std::string* errorOut = nullptr);
    static std::string Serialize(const AppSettings& settings);
};

} // namespace mcr::core
