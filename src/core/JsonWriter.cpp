#include "solar/core/JsonWriter.h"

#include <cmath>
#include <cstdio>

namespace solar::json_writer {

std::string quote(const std::string &value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(value.size() + 2);
    result.push_back('"');
    for (const unsigned char character : value) {
        switch (character) {
        case '"':
            result += "\\\"";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\r':
            result += "\\r";
            break;
        case '\t':
            result += "\\t";
            break;
        default:
            if (character < 0x20) {
                result += "\\u00";
                result.push_back(hex[character >> 4]);
                result.push_back(hex[character & 0x0f]);
            } else {
                result.push_back(static_cast<char>(character));
            }
            break;
        }
    }
    result.push_back('"');
    return result;
}

std::string number(double value) {
    if (std::isfinite(value) && value == std::floor(value) && std::fabs(value) < 9.007199254740992e15) {
        return std::to_string(static_cast<long long>(value));
    }
    if (!std::isfinite(value)) {
        return "0";
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

std::string boolean(bool value) {
    return value ? "true" : "false";
}

std::string stringArray(const std::vector<std::string> &values) {
    std::string result = "[";
    for (size_t index = 0; index < values.size(); ++index) {
        if (index != 0) {
            result += ",";
        }
        result += quote(values[index]);
    }
    return result + "]";
}

std::string write(const json::Value &value) {
    switch (value.mType) {
    case json::Value::Type::Null:
        return "null";
    case json::Value::Type::Boolean:
        return boolean(value.mBoolean);
    case json::Value::Type::Number:
        return number(value.mNumber);
    case json::Value::Type::String:
        return quote(value.mString);
    case json::Value::Type::Array: {
        std::string result = "[";
        for (size_t index = 0; index < value.mArray.size(); ++index) {
            if (index != 0) {
                result += ",";
            }
            result += write(*value.mArray[index]);
        }
        return result + "]";
    }
    case json::Value::Type::Object: {
        std::string result = "{";
        bool first = true;
        for (const auto &key : value.mKeys) {
            const auto *member = value.get(key);
            if (member == nullptr) {
                continue;
            }
            if (!first) {
                result += ",";
            }
            result += quote(key) + ":" + write(*member);
            first = false;
        }
        return result + "}";
    }
    }
    return "null";
}

Object &Object::raw(const std::string &key, const std::string &encoded) {
    if (!body_.empty()) {
        body_ += ",";
    }
    body_ += quote(key) + ":" + encoded;
    return *this;
}

Object &Object::string(const std::string &key, const std::string &value) {
    return raw(key, quote(value));
}

Object &Object::number(const std::string &key, double value) {
    return raw(key, json_writer::number(value));
}

Object &Object::boolean(const std::string &key, bool value) {
    return raw(key, json_writer::boolean(value));
}

std::string Object::str() const {
    return "{" + body_ + "}";
}

}
