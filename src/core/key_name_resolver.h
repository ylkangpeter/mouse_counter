#pragma once

#include <string>
#include <string_view>

namespace mcr::core {

class KeyNameResolver {
public:
    static std::string GetKeyName(int vkCode);
    static std::string GetKeycapLabel(std::string_view keyName);
};

} // namespace mcr::core
