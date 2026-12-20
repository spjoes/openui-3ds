#include "openui/value.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace openui {

const Value* Value::getField(const std::string& key) const {
    if (kind != ValueKind::Object || !objVal) return nullptr;
    for (const auto& kv : *objVal) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

void Value::setField(const std::string& key, Value val) {
    if (kind != ValueKind::Object) {
        kind = ValueKind::Object;
        objVal = std::make_shared<Object>();
    }
    for (auto& kv : *objVal) {
        if (kv.first == key) {
            kv.second = std::move(val);
            return;
        }
    }
    objVal->emplace_back(key, std::move(val));
}

const Value* Value::getProp(const std::string& key) const {
    if (kind != ValueKind::Component || !compVal) return nullptr;
    for (const auto& kv : compVal->props) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

const Array* Value::getPropArray(const std::string& key) const {
    const Value* v = getProp(key);
    return (v && v->isArray() && v->arrVal) ? v->arrVal.get() : nullptr;
}

std::string Value::getPropString(const std::string& key, const std::string& fallback) const {
    const Value* v = getProp(key);
    if (!v || v->isNull()) return fallback;
    if (v->isString()) return v->strVal;
    return v->toDisplayString();
}

double Value::getPropNumber(const std::string& key, double fallback) const {
    const Value* v = getProp(key);
    if (!v || v->isNull()) return fallback;
    return v->toNumber();
}

bool Value::getPropBool(const std::string& key, bool fallback) const {
    const Value* v = getProp(key);
    if (!v || v->isNull()) return fallback;
    return v->toBoolean();
}

static std::string trimAsciiWhitespace(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) start++;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) end--;
    return s.substr(start, end - start);
}

double jsStringToNumber(const std::string& s, bool* outIsNaN) {
    std::string t = trimAsciiWhitespace(s);
    if (t.empty()) {
        if (outIsNaN) *outIsNaN = false;
        return 0.0;
    }
    if (t == "Infinity" || t == "+Infinity" || t == "-Infinity") {
        if (outIsNaN) *outIsNaN = true;
        return 0.0;
    }
    // Hex integer support (0x...)
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        char* endPtr = nullptr;
        unsigned long long v = std::strtoull(t.c_str() + 2, &endPtr, 16);
        if (endPtr && *endPtr == '\0') {
            if (outIsNaN) *outIsNaN = false;
            return static_cast<double>(v);
        }
        if (outIsNaN) *outIsNaN = true;
        return 0.0;
    }
    char* endPtr = nullptr;
    double d = std::strtod(t.c_str(), &endPtr);
    if (!endPtr || *endPtr != '\0' || std::isnan(d) || std::isinf(d)) {
        if (outIsNaN) *outIsNaN = true;
        return 0.0;
    }
    if (outIsNaN) *outIsNaN = false;
    return (d == 0.0) ? 0.0 : d;
}

// ECMA-262 Number::toString(10): the shortest digits that read back as the same double,
// written out in full when the decimal point is within 21 places, else in exponent form.
std::string jsNumberToString(double n) {
    if (std::isnan(n) || std::isinf(n)) return "0";
    if (n == 0.0) return "0";  // -0 too
    double intPart = 0.0;
    if (std::modf(n, &intPart) == 0.0 && std::fabs(n) < 9007199254740992.0) {
        return std::to_string(static_cast<long long>(n));
    }

    // Shortest round-tripping mantissa: "d.ddde±x" at 1 to 17 significant digits.
    char buf[40];
    for (int prec = 0; prec <= 16; ++prec) {
        std::snprintf(buf, sizeof(buf), "%.*e", prec, n);
        if (std::strtod(buf, nullptr) == n) break;
    }
    const char* p = buf;
    std::string sign;
    if (*p == '-') { sign = "-"; ++p; }
    std::string digits;
    for (; *p && *p != 'e'; ++p) {
        if (*p != '.') digits += *p;
    }
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    int k = static_cast<int>(digits.size());
    int pointPos = std::atoi(p + 1) + 1;  // the spec's n: digits[0..n) come before the point

    std::string out;
    if (k <= pointPos && pointPos <= 21) {
        out = digits + std::string(pointPos - k, '0');
    } else if (0 < pointPos && pointPos <= 21) {
        out = digits.substr(0, pointPos) + "." + digits.substr(pointPos);
    } else if (-6 < pointPos && pointPos <= 0) {
        out = "0." + std::string(-pointPos, '0') + digits;
    } else {
        int e = pointPos - 1;
        out = digits.substr(0, 1);
        if (k > 1) out += "." + digits.substr(1);
        out += (e >= 0 ? "e+" : "e-") + std::to_string(e >= 0 ? e : -e);
    }
    return sign + out;
}

double Value::toNumber() const {
    switch (kind) {
        case ValueKind::Number:
            return (std::isnan(numVal) || std::isinf(numVal)) ? 0.0 : (numVal == 0.0 ? 0.0 : numVal);
        case ValueKind::Bool:
            return boolVal ? 1.0 : 0.0;
        case ValueKind::String: {
            bool isNaN = false;
            double d = jsStringToNumber(strVal, &isNaN);
            return isNaN ? 0.0 : d;
        }
        default:
            return 0.0;
    }
}

bool Value::toBoolean() const {
    switch (kind) {
        case ValueKind::Null:
        case ValueKind::Unresolved:
            return false;
        case ValueKind::Bool:
            return boolVal;
        case ValueKind::Number:
            return numVal != 0.0 && !std::isnan(numVal);
        case ValueKind::String:
            return !strVal.empty();
        case ValueKind::Array:
        case ValueKind::Object:
        case ValueKind::Component:
        case ValueKind::Action:
        case ValueKind::Binding:
            return true;
    }
    return false;
}

std::string Value::toDisplayString() const {
    switch (kind) {
        case ValueKind::Null:
        case ValueKind::Unresolved:
            return "";
        case ValueKind::Bool:
            return boolVal ? "true" : "false";
        case ValueKind::Number:
            return jsNumberToString(numVal);
        case ValueKind::String:
            return strVal;
        case ValueKind::Array: {
            std::string out;
            if (arrVal) {
                for (size_t i = 0; i < arrVal->size(); ++i) {
                    if (i > 0) out += ",";
                    out += (*arrVal)[i].toDisplayString();
                }
            }
            return out;
        }
        case ValueKind::Object:
        case ValueKind::Component:
        case ValueKind::Action:
        case ValueKind::Binding:
            return "[object Object]";
    }
    return "";
}

bool jsLooseEquals(const Value& a, const Value& b) {
    bool aNull = a.isNull();
    bool bNull = b.isNull();
    if (aNull && bNull) return true;
    if (aNull || bNull) return false;

    if (a.kind == b.kind) {
        switch (a.kind) {
            case ValueKind::Bool: return a.boolVal == b.boolVal;
            case ValueKind::Number: return a.numVal == b.numVal;
            case ValueKind::String: return a.strVal == b.strVal;
            case ValueKind::Array: return a.arrVal == b.arrVal;
            case ValueKind::Object: return a.objVal == b.objVal;
            case ValueKind::Component: return a.compVal == b.compVal;
            case ValueKind::Action: return a.actVal == b.actVal;
            case ValueKind::Binding: return a.bindVal && b.bindVal && a.bindVal->stateName == b.bindVal->stateName;
            default: return false;
        }
    }

    // Number vs String
    if (a.isNumber() && b.isString()) {
        bool isNaN = false;
        double bn = jsStringToNumber(b.strVal, &isNaN);
        return !isNaN && a.numVal == bn;
    }
    if (a.isString() && b.isNumber()) {
        bool isNaN = false;
        double an = jsStringToNumber(a.strVal, &isNaN);
        return !isNaN && an == b.numVal;
    }
    // Bool vs anything: convert bool to number and recurse
    if (a.isBool()) {
        return jsLooseEquals(Value::makeNumber(a.boolVal ? 1.0 : 0.0), b);
    }
    if (b.isBool()) {
        return jsLooseEquals(a, Value::makeNumber(b.boolVal ? 1.0 : 0.0));
    }
    return false;
}

static bool parseHex4(const std::string& s, size_t pos, unsigned int& out) {
    if (pos + 4 > s.size()) return false;
    out = 0;
    for (size_t i = pos; i < pos + 4; ++i) {
        char h = s[i];
        out <<= 4;
        if (h >= '0' && h <= '9') out |= static_cast<unsigned int>(h - '0');
        else if (h >= 'a' && h <= 'f') out |= static_cast<unsigned int>(h - 'a' + 10);
        else if (h >= 'A' && h <= 'F') out |= static_cast<unsigned int>(h - 'A' + 10);
        else return false;
    }
    return true;
}

size_t decodeUnicodeEscape(const std::string& s, size_t pos, std::string& out) {
    unsigned int cp = 0;
    if (!parseHex4(s, pos, cp)) return 0;
    size_t used = 4;
    if (cp >= 0xD800 && cp <= 0xDBFF) {
        unsigned int lo = 0;
        if (pos + 10 <= s.size() && s[pos + 4] == '\\' && s[pos + 5] == 'u' && parseHex4(s, pos + 6, lo) &&
            lo >= 0xDC00 && lo <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            used = 10;
        } else {
            cp = 0xFFFD;
        }
    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
        cp = 0xFFFD;
    }
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return used;
}

std::string escapeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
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
        }
    }
    out.push_back('"');
    return out;
}

// toJson and the conformance format are identical, for plain values and components alike.
std::string Value::toJson() const {
    return toConformanceJson();
}

std::string Value::toConformanceJson() const {
    switch (kind) {
        case ValueKind::Null:
        case ValueKind::Unresolved:
            return "null";
        case ValueKind::Bool:
            return boolVal ? "true" : "false";
        case ValueKind::Number:
            return jsNumberToString(numVal);
        case ValueKind::String:
            return escapeJsonString(strVal);
        case ValueKind::Array: {
            std::string out = "[";
            if (arrVal) {
                for (size_t i = 0; i < arrVal->size(); ++i) {
                    if (i > 0) out += ",";
                    out += (*arrVal)[i].toConformanceJson();
                }
            }
            out += "]";
            return out;
        }
        case ValueKind::Object: {
            std::string out = "{";
            if (objVal) {
                for (size_t i = 0; i < objVal->size(); ++i) {
                    if (i > 0) out += ",";
                    out += escapeJsonString((*objVal)[i].first) + ":" + (*objVal)[i].second.toConformanceJson();
                }
            }
            out += "}";
            return out;
        }
        case ValueKind::Component: {
            if (!compVal) return "null";
            std::string out = "{\"type\":" + escapeJsonString(compVal->type) + ",\"props\":{";
            bool first = true;
            for (const auto& kv : compVal->props) {
                if (kv.second.isNull()) continue; // Conformance rule: null or absent props are left out
                if (!first) out += ",";
                first = false;
                out += escapeJsonString(kv.first) + ":" + kv.second.toConformanceJson();
            }
            out += "}}";
            return out;
        }
        case ValueKind::Action: {
            if (!actVal) return "{\"actions\":[]}";
            std::string out = "{\"actions\":[";
            for (size_t i = 0; i < actVal->actions.size(); ++i) {
                if (i > 0) out += ",";
                const auto& a = actVal->actions[i];
                out += "{\"action\":" + escapeJsonString(a.name) + ",\"args\":[";
                for (size_t j = 0; j < a.args.size(); ++j) {
                    if (j > 0) out += ",";
                    out += a.args[j].toConformanceJson();
                }
                out += "]}";
            }
            out += "]}";
            return out;
        }
        case ValueKind::Binding: {
            if (!bindVal) return "null";
            return "{\"$binding\":" + escapeJsonString(bindVal->stateName) + "}";
        }
    }
    return "null";
}

// JSON parser
namespace {
class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src), pos_(0) {}

    bool parse(Value& out, std::string* err) {
        skipWs();
        if (!parseValue(out)) {
            if (err) *err = err_;
            return false;
        }
        skipWs();
        if (pos_ != s_.size()) {
            if (err) *err = "trailing characters in JSON";
            return false;
        }
        return true;
    }

private:
    const std::string& s_;
    size_t pos_;
    std::string err_;

    void skipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) {
            pos_++;
        }
    }

    bool parseValue(Value& out) {
        skipWs();
        if (pos_ >= s_.size()) {
            err_ = "unexpected end of JSON";
            return false;
        }
        char c = s_[pos_];
        if (c == '"') {
            std::string str;
            if (!parseString(str)) return false;
            out = Value::makeString(std::move(str));
            return true;
        }
        if (c == '{') return parseObject(out);
        if (c == '[') return parseArray(out);
        if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = Value::makeBool(true);
            return true;
        }
        if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = Value::makeBool(false);
            return true;
        }
        if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = Value::makeNull();
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNumber(out);
        }
        err_ = std::string("unexpected character: ") + c;
        return false;
    }

    bool parseString(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            err_ = "expected '\"'";
            return false;
        }
        pos_++;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    err_ = "unterminated escape";
                    return false;
                }
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) {
                            err_ = "incomplete unicode escape";
                            return false;
                        }
                        size_t used = decodeUnicodeEscape(s_, pos_, out);
                        if (used == 0) {
                            err_ = "invalid hex in unicode escape";
                            return false;
                        }
                        pos_ += used;
                        break;
                    }
                    default:
                        out.push_back(e);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        err_ = "unterminated string";
        return false;
    }

    bool parseNumber(Value& out) {
        size_t start = pos_;
        if (s_[pos_] == '-') pos_++;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) pos_++;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            pos_++;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) pos_++;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            pos_++;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) pos_++;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) pos_++;
        }
        std::string numStr = s_.substr(start, pos_ - start);
        out = Value::makeNumber(std::strtod(numStr.c_str(), nullptr));
        return true;
    }

    bool parseArray(Value& out) {
        pos_++; // '['
        Array arr;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            pos_++;
            out = Value::makeArray(std::move(arr));
            return true;
        }
        while (pos_ < s_.size()) {
            Value elem;
            if (!parseValue(elem)) return false;
            arr.push_back(std::move(elem));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                pos_++;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                pos_++;
                out = Value::makeArray(std::move(arr));
                return true;
            }
            err_ = "expected ',' or ']'";
            return false;
        }
        err_ = "unterminated array";
        return false;
    }

    bool parseObject(Value& out) {
        pos_++; // '{'
        Object obj;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            pos_++;
            out = Value::makeObject(std::move(obj));
            return true;
        }
        while (pos_ < s_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                err_ = "expected ':'";
                return false;
            }
            pos_++;
            Value val;
            if (!parseValue(val)) return false;
            obj.emplace_back(std::move(key), std::move(val));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                pos_++;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                pos_++;
                out = Value::makeObject(std::move(obj));
                return true;
            }
            err_ = "expected ',' or '}'";
            return false;
        }
        err_ = "unterminated object";
        return false;
    }
};
} // namespace

bool parseJson(const std::string& text, Value& out, std::string* errOut) {
    JsonParser p(text);
    return p.parse(out, errOut);
}

} // namespace openui
