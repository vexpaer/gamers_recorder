#include "gamers_recorder/core/json.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace gamers_recorder {

namespace {

void escape_json_string(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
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
}

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : src_(src), pos_(0) {}

    JsonValue parse_root() {
        skip_ws();
        if (pos_ >= src_.size()) return JsonValue(nullptr);
        JsonValue val = parse_value();
        skip_ws();
        return val;
    }

private:
    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    char peek() const {
        return pos_ < src_.size() ? src_[pos_] : '\0';
    }

    char get() {
        return pos_ < src_.size() ? src_[pos_++] : '\0';
    }

    JsonValue parse_value() {
        skip_ws();
        char c = peek();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') return JsonValue(parse_string());
        if (c == 't' || c == 'f') return parse_bool();
        if (c == 'n') return parse_null();
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parse_number();
        throw std::runtime_error("Unexpected character in JSON at position " + std::to_string(pos_));
    }

    JsonValue parse_object() {
        get();  // '{'
        JsonValue::Object obj;
        skip_ws();
        if (peek() == '}') {
            get();
            return JsonValue(std::move(obj));
        }
        while (pos_ < src_.size()) {
            skip_ws();
            if (peek() != '"') {
                throw std::runtime_error("Expected string key in JSON object");
            }
            std::string key = parse_string();
            skip_ws();
            if (get() != ':') {
                throw std::runtime_error("Expected ':' after key in JSON object");
            }
            obj[key] = parse_value();
            skip_ws();
            char sep = get();
            if (sep == '}') break;
            if (sep != ',') {
                throw std::runtime_error("Expected ',' or '}' in JSON object");
            }
        }
        return JsonValue(std::move(obj));
    }

    JsonValue parse_array() {
        get();  // '['
        JsonValue::Array arr;
        skip_ws();
        if (peek() == ']') {
            get();
            return JsonValue(std::move(arr));
        }
        while (pos_ < src_.size()) {
            arr.push_back(parse_value());
            skip_ws();
            char sep = get();
            if (sep == ']') break;
            if (sep != ',') {
                throw std::runtime_error("Expected ',' or ']' in JSON array");
            }
        }
        return JsonValue(std::move(arr));
    }

    std::string parse_string() {
        get();  // '"'
        std::string res;
        while (pos_ < src_.size()) {
            char c = get();
            if (c == '"') return res;
            if (c == '\\') {
                char esc = get();
                switch (esc) {
                    case '"': res.push_back('"'); break;
                    case '\\': res.push_back('\\'); break;
                    case '/': res.push_back('/'); break;
                    case 'b': res.push_back('\b'); break;
                    case 'f': res.push_back('\f'); break;
                    case 'n': res.push_back('\n'); break;
                    case 'r': res.push_back('\r'); break;
                    case 't': res.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 <= src_.size()) {
                            std::string hex = src_.substr(pos_, 4);
                            pos_ += 4;
                            unsigned int code = static_cast<unsigned int>(std::strtoul(hex.c_str(), nullptr, 16));
                            if (code < 0x80) {
                                res.push_back(static_cast<char>(code));
                            } else if (code < 0x800) {
                                res.push_back(static_cast<char>(0xC0 | (code >> 6)));
                                res.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                            } else {
                                res.push_back(static_cast<char>(0xE0 | (code >> 12)));
                                res.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                                res.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                            }
                        }
                        break;
                    }
                    default:
                        res.push_back(esc);
                        break;
                }
            } else {
                res.push_back(c);
            }
        }
        throw std::runtime_error("Unterminated string in JSON");
    }

    JsonValue parse_bool() {
        if (src_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            return JsonValue(true);
        }
        if (src_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            return JsonValue(false);
        }
        throw std::runtime_error("Invalid boolean literal in JSON");
    }

    JsonValue parse_null() {
        if (src_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            return JsonValue(nullptr);
        }
        throw std::runtime_error("Invalid null literal in JSON");
    }

    JsonValue parse_number() {
        size_t start = pos_;
        bool is_float = false;
        if (peek() == '-') get();
        while ( std::isdigit(static_cast<unsigned char>(peek())) ) get();
        if (peek() == '.') {
            is_float = true;
            get();
            while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        }
        if (peek() == 'e' || peek() == 'E') {
            is_float = true;
            get();
            if (peek() == '+' || peek() == '-') get();
            while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        }
        std::string token = src_.substr(start, pos_ - start);
        if (is_float) {
            return JsonValue(std::strtod(token.c_str(), nullptr));
        }
        return JsonValue(static_cast<int64_t>(std::strtoll(token.c_str(), nullptr, 10)));
    }

    const std::string& src_;
    size_t pos_;
};

}  // namespace

std::string JsonValue::dump(int indent) const {
    std::string out;
    dump_impl(out, indent, 0);
    return out;
}

void JsonValue::dump_impl(std::string& out, int indent, int current_depth) const {
    if (is_null()) {
        out += "null";
    } else if (is_bool()) {
        out += std::get<bool>(value_) ? "true" : "false";
    } else if (is_int()) {
        out += std::to_string(std::get<int64_t>(value_));
    } else if (is_double()) {
        std::ostringstream oss;
        oss << std::get<double>(value_);
        out += oss.str();
    } else if (is_string()) {
        escape_json_string(std::get<std::string>(value_), out);
    } else if (is_array()) {
        const auto& arr = std::get<Array>(value_);
        if (arr.empty()) {
            out += "[]";
            return;
        }
        out += "[";
        if (indent > 0) out += "\n";
        for (size_t i = 0; i < arr.size(); ++i) {
            if (indent > 0) out.append((current_depth + 1) * indent, ' ');
            arr[i].dump_impl(out, indent, current_depth + 1);
            if (i + 1 < arr.size()) out += ",";
            if (indent > 0) out += "\n";
        }
        if (indent > 0) out.append(current_depth * indent, ' ');
        out += "]";
    } else if (is_object()) {
        const auto& obj = std::get<Object>(value_);
        if (obj.empty()) {
            out += "{}";
            return;
        }
        out += "{";
        if (indent > 0) out += "\n";
        size_t idx = 0;
        for (const auto& [k, v] : obj) {
            if (indent > 0) out.append((current_depth + 1) * indent, ' ');
            escape_json_string(k, out);
            out += (indent > 0) ? ": " : ":";
            v.dump_impl(out, indent, current_depth + 1);
            if (idx + 1 < obj.size()) out += ",";
            if (indent > 0) out += "\n";
            ++idx;
        }
        if (indent > 0) out.append(current_depth * indent, ' ');
        out += "}";
    }
}

JsonValue JsonValue::parse(const std::string& input) {
    JsonParser parser(input);
    return parser.parse_root();
}

}  // namespace gamers_recorder
