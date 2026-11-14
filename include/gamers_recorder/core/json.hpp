#pragma once

#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace gamers_recorder {

class JsonValue {
public:
    using Object = std::map<std::string, JsonValue>;
    using Array = std::vector<JsonValue>;

    JsonValue() : value_(nullptr) {}
    JsonValue(std::nullptr_t) : value_(nullptr) {}
    JsonValue(bool b) : value_(b) {}
    JsonValue(int32_t i) : value_(static_cast<int64_t>(i)) {}
    JsonValue(uint32_t u) : value_(static_cast<int64_t>(u)) {}
    JsonValue(int64_t i) : value_(i) {}
    JsonValue(uint64_t u) : value_(static_cast<int64_t>(u)) {}
    JsonValue(double d) : value_(d) {}
    JsonValue(const char* s) : value_(std::string(s ? s : "")) {}
    JsonValue(std::string s) : value_(std::move(s)) {}
    JsonValue(Array a) : value_(std::move(a)) {}
    JsonValue(Object o) : value_(std::move(o)) {}

    static JsonValue make_object() { return JsonValue(Object{}); }
    static JsonValue make_array() { return JsonValue(Array{}); }

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(value_); }
    bool is_bool() const { return std::holds_alternative<bool>(value_); }
    bool is_int() const { return std::holds_alternative<int64_t>(value_); }
    bool is_double() const { return std::holds_alternative<double>(value_); }
    bool is_number() const { return is_int() || is_double(); }
    bool is_string() const { return std::holds_alternative<std::string>(value_); }
    bool is_array() const { return std::holds_alternative<Array>(value_); }
    bool is_object() const { return std::holds_alternative<Object>(value_); }

    bool as_bool(bool fallback = false) const {
        if (is_bool()) return std::get<bool>(value_);
        if (is_int()) return std::get<int64_t>(value_) != 0;
        return fallback;
    }

    int64_t as_int64(int64_t fallback = 0) const {
        if (is_int()) return std::get<int64_t>(value_);
        if (is_double()) return static_cast<int64_t>(std::get<double>(value_));
        return fallback;
    }

    uint64_t as_uint64(uint64_t fallback = 0) const {
        if (is_int()) return static_cast<uint64_t>(std::get<int64_t>(value_));
        if (is_double()) return static_cast<uint64_t>(std::get<double>(value_));
        return fallback;
    }

    double as_double(double fallback = 0.0) const {
        if (is_double()) return std::get<double>(value_);
        if (is_int()) return static_cast<double>(std::get<int64_t>(value_));
        return fallback;
    }

    std::string as_string(const std::string& fallback = "") const {
        if (is_string()) return std::get<std::string>(value_);
        return fallback;
    }

    const Array& as_array() const {
        static const Array kEmpty;
        return is_array() ? std::get<Array>(value_) : kEmpty;
    }

    Array& as_array_mut() {
        if (!is_array()) value_ = Array{};
        return std::get<Array>(value_);
    }

    const Object& as_object() const {
        static const Object kEmpty;
        return is_object() ? std::get<Object>(value_) : kEmpty;
    }

    Object& as_object_mut() {
        if (!is_object()) value_ = Object{};
        return std::get<Object>(value_);
    }

    bool contains(const std::string& key) const {
        if (!is_object()) return false;
        const auto& obj = std::get<Object>(value_);
        return obj.find(key) != obj.end();
    }

    const JsonValue& operator[](const std::string& key) const {
        static const JsonValue kNull;
        if (!is_object()) return kNull;
        const auto& obj = std::get<Object>(value_);
        auto it = obj.find(key);
        return (it != obj.end()) ? it->second : kNull;
    }

    JsonValue& operator[](const std::string& key) {
        if (!is_object()) value_ = Object{};
        return std::get<Object>(value_)[key];
    }

    void push_back(JsonValue val) {
        if (!is_array()) value_ = Array{};
        std::get<Array>(value_).push_back(std::move(val));
    }

    size_t size() const {
        if (is_array()) return std::get<Array>(value_).size();
        if (is_object()) return std::get<Object>(value_).size();
        return 0;
    }

    std::string dump(int indent = 2) const;
    static JsonValue parse(const std::string& input);

private:
    void dump_impl(std::string& out, int indent, int current_depth) const;
    std::variant<std::nullptr_t, bool, int64_t, double, std::string, Array, Object> value_;
};

}  // namespace gamers_recorder
