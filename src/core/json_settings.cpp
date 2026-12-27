#include "core/json_settings.h"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace mcr::core {

namespace {

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {
        // Skip UTF-8 BOM if present.
        if (text_.size() >= 3 &&
            static_cast<unsigned char>(text_[0]) == 0xEF &&
            static_cast<unsigned char>(text_[1]) == 0xBB &&
            static_cast<unsigned char>(text_[2]) == 0xBF) {
            pos_ = 3;
        }
    }

    bool ParseRootObject(AppSettings& settings, std::string* errorOut) {
        SkipWhitespace();
        if (!Consume('{')) {
            return Fail("Expected '{' at start of JSON object", errorOut);
        }

        SkipWhitespace();
        if (Consume('}')) {
            SkipWhitespace();
            return pos_ == text_.size() ? true : Fail("Unexpected trailing characters", errorOut);
        }

        while (true) {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key, errorOut)) return false;

            SkipWhitespace();
            if (!Consume(':')) return Fail("Expected ':' after object key", errorOut);

            SkipWhitespace();
            if (!ParseFieldValue(key, settings, errorOut)) return false;

            SkipWhitespace();
            if (Consume('}')) break;
            if (!Consume(',')) return Fail("Expected ',' or '}' in object", errorOut);
        }

        SkipWhitespace();
        if (pos_ != text_.size()) {
            return Fail("Unexpected trailing characters after JSON object", errorOut);
        }
        return true;
    }

private:
    bool Fail(const char* msg, std::string* errorOut) const {
        if (errorOut) *errorOut = msg;
        return false;
    }

    void SkipWhitespace() noexcept {
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool Consume(char expected) noexcept {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool MatchLiteral(std::string_view lit) noexcept {
        if (text_.substr(pos_, lit.size()) == lit) {
            pos_ += lit.size();
            return true;
        }
        return false;
    }

    static void AppendUtf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool ParseHex4(uint32_t& out) noexcept {
        if (pos_ + 4 > text_.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = text_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    bool ParseString(std::string& out, std::string* errorOut) {
        if (!Consume('"')) return Fail("Expected string literal", errorOut);
        out.clear();
        while (pos_ < text_.size()) {
            char c = text_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return Fail("Unescaped control character in string", errorOut);
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) return Fail("Unterminated escape sequence", errorOut);
            char esc = text_[pos_++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!ParseHex4(cp)) return Fail("Invalid \\u escape", errorOut);
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        if (pos_ + 2 <= text_.size() && text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t low = 0;
                            if (!ParseHex4(low) || low < 0xDC00u || low > 0xDFFFu) {
                                return Fail("Invalid surrogate pair", errorOut);
                            }
                            cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                        } else {
                            return Fail("Missing low surrogate", errorOut);
                        }
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: return Fail("Invalid escape character", errorOut);
            }
        }
        return Fail("Unterminated string literal", errorOut);
    }

    bool ParseIntValue(int& out, std::string* errorOut) {
        std::string token;
        if (!ConsumeNumberToken(token, errorOut)) return false;
        char* end = nullptr;
        double d = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(d)) {
            return Fail("Invalid numeric value", errorOut);
        }
        d = std::clamp(d, static_cast<double>(std::numeric_limits<int>::min()), static_cast<double>(std::numeric_limits<int>::max()));
        out = static_cast<int>(std::llround(d));
        return true;
    }

    bool ConsumeNumberToken(std::string& out, std::string* errorOut) {
        const size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
            return Fail("Invalid number", errorOut);
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else {
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                return Fail("Invalid fractional number", errorOut);
            }
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                return Fail("Invalid exponent", errorOut);
            }
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        out.assign(text_.substr(start, pos_ - start));
        return true;
    }

    bool SkipAnyValue(int depth, std::string* errorOut) {
        if (depth > 32) return Fail("JSON nesting too deep", errorOut);
        SkipWhitespace();
        if (pos_ >= text_.size()) return Fail("Unexpected end of JSON", errorOut);
        char c = text_[pos_];
        if (c == '"') {
            std::string dummy;
            return ParseString(dummy, errorOut);
        }
        if (c == '{') {
            ++pos_;
            SkipWhitespace();
            if (Consume('}')) return true;
            while (true) {
                SkipWhitespace();
                std::string k;
                if (!ParseString(k, errorOut)) return false;
                SkipWhitespace();
                if (!Consume(':')) return Fail("Expected ':'", errorOut);
                if (!SkipAnyValue(depth + 1, errorOut)) return false;
                SkipWhitespace();
                if (Consume('}')) return true;
                if (!Consume(',')) return Fail("Expected ',' or '}'", errorOut);
            }
        }
        if (c == '[') {
            ++pos_;
            SkipWhitespace();
            if (Consume(']')) return true;
            while (true) {
                if (!SkipAnyValue(depth + 1, errorOut)) return false;
                SkipWhitespace();
                if (Consume(']')) return true;
                if (!Consume(',')) return Fail("Expected ',' or ']'", errorOut);
            }
        }
        if (MatchLiteral("true") || MatchLiteral("false") || MatchLiteral("null")) {
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            std::string dummy;
            return ConsumeNumberToken(dummy, errorOut);
        }
        return Fail("Unexpected token in JSON", errorOut);
    }

    bool ParseFieldValue(std::string_view key, AppSettings& s, std::string* errorOut) {
        if (EqualsIgnoreCaseAscii(key, "SyncInterval")) {
            return ParseIntValue(s.syncInterval, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "SyncEventThreshold")) {
            return ParseIntValue(s.syncEventThreshold, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "MaxDaysToShow")) {
            return ParseIntValue(s.maxDaysToShow, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "WindowWidth")) {
            return ParseIntValue(s.windowWidth, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "WindowHeight")) {
            return ParseIntValue(s.windowHeight, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "Theme")) {
            if (MatchLiteral("null")) { s.theme = "System"; return true; }
            return ParseString(s.theme, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "Language")) {
            if (MatchLiteral("null")) { s.language = "en"; return true; }
            return ParseString(s.language, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "ChartRange")) {
            if (MatchLiteral("null")) { s.chartRange = "Days30"; return true; }
            return ParseString(s.chartRange, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "ChartGranularity")) {
            if (MatchLiteral("null")) { s.chartGranularity = "Daily"; return true; }
            return ParseString(s.chartGranularity, errorOut);
        }
        if (EqualsIgnoreCaseAscii(key, "StartMinimized")) {
            if (MatchLiteral("true")) { s.startMinimized = true; return true; }
            if (MatchLiteral("false")) { s.startMinimized = false; return true; }
            return Fail("Expected boolean for StartMinimized", errorOut);
        }
        return SkipAnyValue(0, errorOut);
    }

    std::string_view text_;
    size_t pos_ = 0;
};

std::string EscapeJsonString(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 2);
    out.push_back('"');
    for (unsigned char c : sv) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

} // namespace

bool JsonSettings::Parse(std::string_view jsonText, AppSettings& out, std::string* errorOut) {
    AppSettings parsed;
    JsonParser parser(jsonText);
    if (!parser.ParseRootObject(parsed, errorOut)) {
        return false;
    }
    parsed.Normalize();
    out = std::move(parsed);
    return true;
}

std::string JsonSettings::Serialize(const AppSettings& settings) {
    AppSettings normalized = settings;
    normalized.Normalize();

    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"SyncInterval\": " << normalized.syncInterval << ",\n";
    oss << "  \"SyncEventThreshold\": " << normalized.syncEventThreshold << ",\n";
    oss << "  \"MaxDaysToShow\": " << normalized.maxDaysToShow << ",\n";
    oss << "  \"Theme\": " << EscapeJsonString(normalized.theme) << ",\n";
    oss << "  \"Language\": " << EscapeJsonString(normalized.language) << ",\n";
    oss << "  \"StartMinimized\": " << (normalized.startMinimized ? "true" : "false") << ",\n";
    oss << "  \"ChartRange\": " << EscapeJsonString(normalized.chartRange) << ",\n";
    oss << "  \"ChartGranularity\": " << EscapeJsonString(normalized.chartGranularity) << ",\n";
    oss << "  \"WindowWidth\": " << normalized.windowWidth << ",\n";
    oss << "  \"WindowHeight\": " << normalized.windowHeight << "\n";
    oss << "}";
    return oss.str();
}

} // namespace mcr::core
