#include "json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace wp {

namespace {

void appendUtf8(std::string& out, uint32_t codePoint) {
    if (codePoint <= 0x7F) {
        out.push_back(static_cast<char>(codePoint));
    } else if (codePoint <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else if (codePoint <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

class Parser {
public:
    Parser(const std::string& text, const std::string& source) : text_(text), source_(source) {}

    JsonValue parseDocument() {
        if (text_.size() >= 3 && static_cast<unsigned char>(text_[0]) == 0xEF &&
            static_cast<unsigned char>(text_[1]) == 0xBB && static_cast<unsigned char>(text_[2]) == 0xBF) {
            pos_ = 3;
        }
        skipWhitespace();
        JsonValue value = parseValue(0);
        skipWhitespace();
        if (pos_ != text_.size()) {
            error("JSON 末尾存在多余内容");
        }
        return value;
    }

private:
    const std::string& text_;
    const std::string& source_;
    size_t pos_ = 0;

    [[noreturn]] void error(const std::string& message) const {
        throw std::runtime_error(source_ + ": " + message + " (offset " + std::to_string(pos_) + ")");
    }

    void skipWhitespace() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool consumeLiteral(const char* literal) {
        const size_t length = std::char_traits<char>::length(literal);
        if (text_.compare(pos_, length, literal) == 0) {
            pos_ += length;
            return true;
        }
        return false;
    }

    JsonValue parseValue(int depth) {
        if (depth > 64) {
            error("JSON 嵌套层级过深");
        }
        skipWhitespace();
        if (pos_ >= text_.size()) {
            error("JSON 意外结束");
        }
        const char c = text_[pos_];
        if (c == '{') return parseObject(depth + 1);
        if (c == '[') return parseArray(depth + 1);
        if (c == '"') return JsonValue::makeString(parseString());
        if (c == 't') {
            if (consumeLiteral("true")) return JsonValue::makeBool(true);
            error("无效的 JSON 字面量");
        }
        if (c == 'f') {
            if (consumeLiteral("false")) return JsonValue::makeBool(false);
            error("无效的 JSON 字面量");
        }
        if (c == 'n') {
            if (consumeLiteral("null")) return JsonValue::makeNull();
            error("无效的 JSON 字面量");
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return JsonValue::makeNumber(parseNumber());
        }
        error("无效的 JSON 值");
    }

    JsonValue parseObject(int depth) {
        ++pos_;  // '{'
        JsonValue result = JsonValue::makeObject();
        skipWhitespace();
        if (consume('}')) {
            return result;
        }
        for (;;) {
            skipWhitespace();
            if (pos_ >= text_.size() || text_[pos_] != '"') {
                error("对象的键必须是字符串");
            }
            const std::string key = parseString();
            skipWhitespace();
            if (!consume(':')) {
                error("对象键后缺少冒号");
            }
            JsonValue value = parseValue(depth);
            if (JsonValue* existing = result.find(key)) {
                *existing = std::move(value);
            } else {
                result.object.emplace_back(key, std::move(value));
            }
            skipWhitespace();
            if (consume('}')) {
                return result;
            }
            if (!consume(',')) {
                error("对象成员之间缺少逗号");
            }
        }
    }

    JsonValue parseArray(int depth) {
        ++pos_;  // '['
        JsonValue result = JsonValue::makeArray();
        skipWhitespace();
        if (consume(']')) {
            return result;
        }
        for (;;) {
            result.array.push_back(parseValue(depth));
            skipWhitespace();
            if (consume(']')) {
                return result;
            }
            if (!consume(',')) {
                error("数组元素之间缺少逗号");
            }
        }
    }

    uint32_t parseHex4() {
        if (pos_ + 4 > text_.size()) {
            error("\\u 转义不完整");
        }
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<uint32_t>(c - 'A' + 10);
            else error("无效的 \\u 转义");
        }
        return value;
    }

    std::string parseString() {
        ++pos_;  // '"'
        std::string result;
        for (;;) {
            if (pos_ >= text_.size()) {
                error("字符串没有结束引号");
            }
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') {
                return result;
            }
            if (c < 0x20) {
                error("字符串中包含未转义的控制字符");
            }
            if (c != '\\') {
                result.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= text_.size()) {
                error("转义序列不完整");
            }
            const char escape = text_[pos_++];
            switch (escape) {
                case '"': result.push_back('"'); break;
                case '\\': result.push_back('\\'); break;
                case '/': result.push_back('/'); break;
                case 'b': result.push_back('\b'); break;
                case 'f': result.push_back('\f'); break;
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                case 'u': {
                    uint32_t codePoint = parseHex4();
                    if (codePoint >= 0xD800 && codePoint <= 0xDBFF) {
                        if (!consume('\\') || !consume('u')) {
                            error("高位代理项缺少配对");
                        }
                        const uint32_t low = parseHex4();
                        if (low < 0xDC00 || low > 0xDFFF) {
                            error("代理项配对无效");
                        }
                        codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
                    } else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF) {
                        error("孤立的低位代理项");
                    }
                    appendUtf8(result, codePoint);
                    break;
                }
                default: error("未知的转义序列");
            }
        }
    }

    double parseNumber() {
        const size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= text_.size()) {
            error("数字不完整");
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        } else {
            error("无效的数字");
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                error("小数部分无效");
            }
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                error("指数部分无效");
            }
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        }
        const std::string numberText = text_.substr(start, pos_ - start);
        char* end = nullptr;
        const double value = std::strtod(numberText.c_str(), &end);
        if (end == nullptr || *end != '\0' || !std::isfinite(value)) {
            error("数字超出范围");
        }
        return value;
    }
};

void dumpString(const std::string& value, std::string& out) {
    static const char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (unsigned char c : value) {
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
                    out += "\\u00";
                    out.push_back(hex[(c >> 4) & 0xF]);
                    out.push_back(hex[c & 0xF]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

void dumpValue(const JsonValue& value, int indent, int level, std::string& out) {
    const auto newline = [&](int depth) {
        if (indent > 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(depth * indent), ' ');
        }
    };
    switch (value.type) {
        case JsonValue::Type::Null: out += "null"; break;
        case JsonValue::Type::Bool: out += value.boolean ? "true" : "false"; break;
        case JsonValue::Type::Number: {
            if (!std::isfinite(value.number)) {
                out += "null";
            } else if (std::floor(value.number) == value.number && std::fabs(value.number) < 1e15) {
                char buffer[64];
                std::snprintf(buffer, sizeof(buffer), "%.0f", value.number);
                out += buffer;
            } else {
                char buffer[64];
                std::snprintf(buffer, sizeof(buffer), "%.15g", value.number);
                out += buffer;
            }
            break;
        }
        case JsonValue::Type::String: dumpString(value.string, out); break;
        case JsonValue::Type::Array: {
            if (value.array.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (size_t i = 0; i < value.array.size(); ++i) {
                if (i != 0) {
                    out.push_back(',');
                }
                newline(level + 1);
                dumpValue(value.array[i], indent, level + 1, out);
            }
            newline(level);
            out.push_back(']');
            break;
        }
        case JsonValue::Type::Object: {
            if (value.object.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (size_t i = 0; i < value.object.size(); ++i) {
                if (i != 0) {
                    out.push_back(',');
                }
                newline(level + 1);
                dumpString(value.object[i].first, out);
                out.push_back(':');
                if (indent > 0) {
                    out.push_back(' ');
                }
                dumpValue(value.object[i].second, indent, level + 1, out);
            }
            newline(level);
            out.push_back('}');
            break;
        }
    }
}

}  // namespace

JsonValue JsonValue::makeNull() {
    return JsonValue{};
}

JsonValue JsonValue::makeBool(bool value) {
    JsonValue result;
    result.type = Type::Bool;
    result.boolean = value;
    return result;
}

JsonValue JsonValue::makeNumber(double value) {
    JsonValue result;
    result.type = Type::Number;
    result.number = value;
    return result;
}

JsonValue JsonValue::makeString(std::string value) {
    JsonValue result;
    result.type = Type::String;
    result.string = std::move(value);
    return result;
}

JsonValue JsonValue::makeArray() {
    JsonValue result;
    result.type = Type::Array;
    return result;
}

JsonValue JsonValue::makeObject() {
    JsonValue result;
    result.type = Type::Object;
    return result;
}

const JsonValue* JsonValue::find(const std::string& key) const {
    if (type != Type::Object) {
        return nullptr;
    }
    for (const auto& entry : object) {
        if (entry.first == key) {
            return &entry.second;
        }
    }
    return nullptr;
}

JsonValue* JsonValue::find(const std::string& key) {
    if (type != Type::Object) {
        return nullptr;
    }
    for (auto& entry : object) {
        if (entry.first == key) {
            return &entry.second;
        }
    }
    return nullptr;
}

JsonValue& JsonValue::set(const std::string& key, JsonValue value) {
    if (type != Type::Object) {
        type = Type::Object;
        object.clear();
    }
    if (JsonValue* existing = find(key)) {
        *existing = std::move(value);
        return *existing;
    }
    object.emplace_back(key, std::move(value));
    return object.back().second;
}

void JsonValue::push(JsonValue value) {
    if (type != Type::Array) {
        type = Type::Array;
        array.clear();
    }
    array.push_back(std::move(value));
}

std::string JsonValue::dump(int indent) const {
    std::string result;
    dumpValue(*this, indent, 0, result);
    if (indent > 0) {
        result.push_back('\n');
    }
    return result;
}

JsonValue JsonValue::parse(const std::string& text, const std::string& source) {
    Parser parser(text, source);
    return parser.parseDocument();
}

}  // namespace wp
