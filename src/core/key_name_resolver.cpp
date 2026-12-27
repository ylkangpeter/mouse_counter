#include "core/key_name_resolver.h"

#include "core/models.h"

#include <cstdio>

namespace mcr::core {

std::string KeyNameResolver::GetKeyName(int vkCode) {
    // A-Z
    if (vkCode >= 0x41 && vkCode <= 0x5A) {
        return std::string(1, static_cast<char>(vkCode));
    }
    // 0-9
    if (vkCode >= 0x30 && vkCode <= 0x39) {
        return std::string(1, static_cast<char>(vkCode));
    }
    // F1-F24
    if (vkCode >= 0x70 && vkCode <= 0x87) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "F%d", vkCode - 0x6F);
        return std::string(buf);
    }
    // Numpad 0-9
    if (vkCode >= 0x60 && vkCode <= 0x69) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "Numpad %d", vkCode - 0x60);
        return std::string(buf);
    }

    switch (vkCode) {
        // Control & editing
        case 0x08: return "Backspace";
        case 0x09: return "Tab";
        case 0x0C: return "Clear";
        case 0x0D: return "Enter";
        case 0x13: return "Pause";
        case 0x14: return "Caps Lock";
        case 0x1B: return "Esc";
        case 0x20: return "Space";
        case 0x21: return "Page Up";
        case 0x22: return "Page Down";
        case 0x23: return "End";
        case 0x24: return "Home";
        case 0x25: return "Left";
        case 0x26: return "Up";
        case 0x27: return "Right";
        case 0x28: return "Down";
        case 0x29: return "Select";
        case 0x2A: return "Print";
        case 0x2C: return "Print Screen";
        case 0x2D: return "Insert";
        case 0x2E: return "Delete";
        case 0x2F: return "Help";

        // Modifiers
        case 0x10: return "Shift";
        case 0x11: return "Ctrl";
        case 0x12: return "Alt";
        case 0x5B: return "Left Win";
        case 0x5C: return "Right Win";
        case 0x5D: return "Menu";
        case 0xA0: return "Left Shift";
        case 0xA1: return "Right Shift";
        case 0xA2: return "Left Ctrl";
        case 0xA3: return "Right Ctrl";
        case 0xA4: return "Left Alt";
        case 0xA5: return "Right Alt";

        // Locks
        case 0x90: return "Num Lock";
        case 0x91: return "Scroll Lock";

        // Numpad
        case 0x6A: return "Numpad *";
        case 0x6B: return "Numpad +";
        case 0x6C: return "Numpad Sep";
        case 0x6D: return "Numpad -";
        case 0x6E: return "Numpad .";
        case 0x6F: return "Numpad /";

        // Browser & media
        case 0xA6: return "Browser Back";
        case 0xA7: return "Browser Forward";
        case 0xA8: return "Browser Refresh";
        case 0xA9: return "Browser Stop";
        case 0xAA: return "Browser Search";
        case 0xAB: return "Browser Favorites";
        case 0xAC: return "Browser Home";
        case 0xAD: return "Volume Mute";
        case 0xAE: return "Volume Down";
        case 0xAF: return "Volume Up";
        case 0xB0: return "Media Next";
        case 0xB1: return "Media Prev";
        case 0xB2: return "Media Stop";
        case 0xB3: return "Media Play/Pause";
        case 0xB4: return "Launch Mail";
        case 0xB5: return "Media Select";
        case 0xB6: return "Launch App 1";
        case 0xB7: return "Launch App 2";

        // OEM punctuation (US layout)
        case 0xBA: return ";";
        case 0xBB: return "=";
        case 0xBC: return ",";
        case 0xBD: return "-";
        case 0xBE: return ".";
        case 0xBF: return "/";
        case 0xC0: return "`";
        case 0xDB: return "[";
        case 0xDC: return "\\";
        case 0xDD: return "]";
        case 0xDE: return "'";
        case 0xDF: return "OEM 8";
        case 0xE2: return "OEM 102";

        // IME / special
        case 0x15: return "IME Hangul";
        case 0x19: return "IME Hanja";
        case 0x1C: return "IME Convert";
        case 0x1D: return "IME NonConvert";
        case 0x5F: return "Sleep";
        case 0xE5: return "IME Process";
        case 0xF6: return "Attn";
        case 0xF7: return "CrSel";
        case 0xF8: return "ExSel";
        case 0xFA: return "Play";
        case 0xFB: return "Zoom";
        default: break;
    }

    char buf[16];
    std::snprintf(buf, sizeof(buf), "Key 0x%02X", static_cast<unsigned>(vkCode));
    return std::string(buf);
}

std::string KeyNameResolver::GetKeycapLabel(std::string_view keyName) {
    while (!keyName.empty() && keyName.front() == ' ') keyName.remove_prefix(1);
    while (!keyName.empty() && keyName.back() == ' ') keyName.remove_suffix(1);
    if (keyName.empty()) return "?";

    struct BadgePair {
        std::string_view name;
        std::string_view badge;
    };
    static constexpr BadgePair kBadges[] = {
        {"Backspace", "\xE2\x8C\xAB"},       // ⌫
        {"Enter", "\xE2\x86\xB5"},           // ↵
        {"Tab", "\xE2\x87\xA5"},             // ⇥
        {"Space", "\xE2\x90\xA3"},           // ␣
        {"Esc", "ESC"},
        {"Caps Lock", "\xE2\x87\xAA"},       // ⇪
        {"Shift", "\xE2\x87\xA7"},           // ⇧
        {"Left Shift", "L\xE2\x87\xA7"},     // L⇧
        {"Right Shift", "R\xE2\x87\xA7"},    // R⇧
        {"Ctrl", "CTL"},
        {"Left Ctrl", "LCTL"},
        {"Right Ctrl", "RCTL"},
        {"Alt", "ALT"},
        {"Left Alt", "LALT"},
        {"Right Alt", "RALT"},
        {"Left Win", "L\xE2\x8A\x9E"},       // L⊞
        {"Right Win", "R\xE2\x8A\x9E"},      // R⊞
        {"Menu", "\xE2\x98\xB0"},            // ☰
        {"Up", "\xE2\x86\x91"},              // ↑
        {"Down", "\xE2\x86\x93"},            // ↓
        {"Left", "\xE2\x86\x90"},            // ←
        {"Right", "\xE2\x86\x92"},           // →
        {"Page Up", "PGU"},
        {"Page Down", "PGD"},
        {"Insert", "INS"},
        {"Delete", "DEL"},
        {"Home", "HM"},
        {"End", "END"},
        {"Print Screen", "PRT"},
        {"Scroll Lock", "SCR"},
        {"Num Lock", "NUM"},
        {"Pause", "PAU"},
        {"Volume Mute", "MUTE"},
        {"Volume Down", "VOL-"},
        {"Volume Up", "VOL+"},
        {"Media Play/Pause", "\xE2\x8F\xAF"}, // ⏯
        {"Media Next", "\xE2\x8F\xAD"},       // ⏭
        {"Media Prev", "\xE2\x8F\xAE"},       // ⏮
        {"Media Stop", "\xE2\x8F\xB9"}        // ⏹
    };

    for (const auto& pair : kBadges) {
        if (EqualsIgnoreCaseAscii(keyName, pair.name)) {
            return std::string(pair.badge);
        }
    }

    if (keyName.size() > 7 && EqualsIgnoreCaseAscii(keyName.substr(0, 7), "Numpad ")) {
        return std::string("N") + std::string(keyName.substr(7));
    }

    if (keyName.size() > 6 && EqualsIgnoreCaseAscii(keyName.substr(0, 6), "Key 0x")) {
        return std::string(keyName.substr(6));
    }

    std::string out;
    const size_t limit = std::min<size_t>(keyName.size(), 4);
    out.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        unsigned char c = static_cast<unsigned char>(keyName[i]);
        out.push_back(static_cast<char>(c < 128 ? std::toupper(c) : c));
    }
    return out;
}

} // namespace mcr::core
