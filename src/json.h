#pragma once

#include <string>
#include <utility>
#include <vector>

namespace wp {

// Small self-contained JSON value used for Firefox policies.json, policy
// manifests and machine-readable command output. It intentionally supports
// only standard JSON (no comments or trailing commas).
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> object;

    static JsonValue makeNull();
    static JsonValue makeBool(bool value);
    static JsonValue makeNumber(double value);
    static JsonValue makeString(std::string value);
    static JsonValue makeArray();
    static JsonValue makeObject();

    const JsonValue* find(const std::string& key) const;
    JsonValue* find(const std::string& key);
    JsonValue& set(const std::string& key, JsonValue value);
    void push(JsonValue value);

    std::string dump(int indent = 2) const;
    static JsonValue parse(const std::string& text, const std::string& source = "JSON");
};

}  // namespace wp
