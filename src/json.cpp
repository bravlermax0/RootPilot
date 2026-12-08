#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace json {
namespace {

void indent_str(std::string& out, int indent, int depth) {
    if (indent < 0) return;
    out.push_back('\n');
    out.append(static_cast<size_t>(indent) * depth, ' ');
}

void dump_string(const std::string& s, std::string& out) {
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
}

void dump_number(double v, std::string& out) {
    if (std::isfinite(v)) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.17g", v);
        out += buf;
    } else {
        out += "null";
    }
}

class Parser {
public:
    Parser(const std::string& in, std::string* err) : in_(in), err_(err) {}

    bool run(Value* out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        if (pos_ != in_.size()) return fail("trailing characters after JSON value");
        return true;
    }

private:
    bool fail(const std::string& msg) {
        if (err_) *err_ = msg + " (offset " + std::to_string(pos_) + ")";
        return false;
    }

    void skip_ws() {
        while (pos_ < in_.size()) {
            char c = in_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos_;
            else break;
        }
    }

    bool peek(char& c) {
        if (pos_ >= in_.size()) return false;
        c = in_[pos_];
        return true;
    }

    bool parse_value(Value* out, int depth) {
        if (depth > 128) return fail("nesting too deep");
        skip_ws();
        char c;
        if (!peek(c)) return fail("unexpected end of input");
        switch (c) {
        case '{': return parse_object(out, depth);
        case '[': return parse_array(out, depth);
        case '"': {
            std::string s;
            if (!parse_string(&s)) return false;
            *out = Value(std::move(s));
            return true;
        }
        case 't':
            if (in_.compare(pos_, 4, "true") == 0) { pos_ += 4; *out = Value(true); return true; }
            return fail("bad literal");
        case 'f':
            if (in_.compare(pos_, 5, "false") == 0) { pos_ += 5; *out = Value(false); return true; }
            return fail("bad literal");
        case 'n':
            if (in_.compare(pos_, 4, "null") == 0) { pos_ += 4; *out = Value(nullptr); return true; }
            return fail("bad literal");
        default:
            return parse_number(out);
        }
    }

    bool parse_object(Value* out, int depth) {
        ++pos_; // {
        Object o;
        skip_ws();
        char c;
        if (peek(c) && c == '}') { ++pos_; *out = Value(std::move(o)); return true; }
        for (;;) {
            skip_ws();
            if (!peek(c) || c != '"') return fail("expected object key");
            std::string key;
            if (!parse_string(&key)) return false;
            skip_ws();
            if (!peek(c) || c != ':') return fail("expected ':'");
            ++pos_;
            Value v;
            if (!parse_value(&v, depth + 1)) return false;
            o.emplace(std::move(key), std::move(v));
            skip_ws();
            if (!peek(c)) return fail("unterminated object");
            if (c == ',') { ++pos_; continue; }
            if (c == '}') { ++pos_; *out = Value(std::move(o)); return true; }
            return fail("expected ',' or '}'");
        }
    }

    bool parse_array(Value* out, int depth) {
        ++pos_; // [
        Array a;
        skip_ws();
        char c;
        if (peek(c) && c == ']') { ++pos_; *out = Value(std::move(a)); return true; }
        for (;;) {
            Value v;
            if (!parse_value(&v, depth + 1)) return false;
            a.push_back(std::move(v));
            skip_ws();
            if (!peek(c)) return fail("unterminated array");
            if (c == ',') { ++pos_; continue; }
            if (c == ']') { ++pos_; *out = Value(std::move(a)); return true; }
            return fail("expected ',' or ']'");
        }
    }

    bool parse_string(std::string* out) {
        ++pos_; // opening quote
        std::string s;
        for (;;) {
            if (pos_ >= in_.size()) return fail("unterminated string");
            char c = in_[pos_++];
            if (c == '"') { *out = std::move(s); return true; }
            if (c != '\\') {
                if (static_cast<unsigned char>(c) < 0x20) return fail("control character in string");
                s.push_back(c);
                continue;
            }
            if (pos_ >= in_.size()) return fail("unterminated escape");
            char e = in_[pos_++];
            switch (e) {
            case '"': s.push_back('"'); break;
            case '\\': s.push_back('\\'); break;
            case '/': s.push_back('/'); break;
            case 'b': s.push_back('\b'); break;
            case 'f': s.push_back('\f'); break;
            case 'n': s.push_back('\n'); break;
            case 'r': s.push_back('\r'); break;
            case 't': s.push_back('\t'); break;
            case 'u': {
                uint32_t cp = 0;
                if (!parse_hex4(&cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 1 < in_.size() &&
                    in_[pos_] == '\\' && in_[pos_ + 1] == 'u') {
                    pos_ += 2;
                    uint32_t lo = 0;
                    if (!parse_hex4(&lo)) return false;
                    if (lo >= 0xDC00 && lo <= 0xDFFF)
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    else
                        cp = 0xFFFD;
                } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                    cp = 0xFFFD;
                }
                append_utf8(s, cp);
                break;
            }
            default: return fail("bad escape character");
            }
        }
    }

    bool parse_hex4(uint32_t* out) {
        if (pos_ + 4 > in_.size()) return fail("truncated \\u escape");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = in_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        *out = v;
        return true;
    }

    static void append_utf8(std::string& s, uint32_t cp) {
        if (cp < 0x80) {
            s.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            s.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_number(Value* out) {
        size_t start = pos_;
        if (peek_char('-')) {}
        if (!consume_digits()) return fail("invalid number");
        if (peek_char('.')) { if (!consume_digits()) return fail("invalid number"); }
        char c;
        if (peek(c) && (c == 'e' || c == 'E')) {
            ++pos_;
            peek_char('+') || peek_char('-');
            if (!consume_digits()) return fail("invalid number");
        }
        std::string tok = in_.substr(start, pos_ - start);
        char* endp = nullptr;
        double v = std::strtod(tok.c_str(), &endp);
        if (endp != tok.c_str() + tok.size()) return fail("invalid number");
        *out = Value(v);
        return true;
    }

    bool peek_char(char c) {
        if (pos_ < in_.size() && in_[pos_] == c) { ++pos_; return true; }
        return false;
    }

    bool consume_digits() {
        size_t start = pos_;
        while (pos_ < in_.size() && in_[pos_] >= '0' && in_[pos_] <= '9') ++pos_;
        if (pos_ == start) return false;
        return true;
    }

    const std::string& in_;
    std::string* err_;
    size_t pos_ = 0;
};

void dump_impl(const Value& v, std::string& out, int indent, int depth) {
    switch (v.type()) {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += v.as_bool() ? "true" : "false"; break;
    case Value::Type::Number: dump_number(v.as_number(), out); break;
    case Value::Type::String: dump_string(v.as_string(), out); break;
    case Value::Type::Array: {
        out.push_back('[');
        const auto& a = v.as_array();
        for (size_t i = 0; i < a.size(); ++i) {
            if (i) out.push_back(',');
            indent_str(out, indent, depth + 1);
            dump_impl(a[i], out, indent, depth + 1);
        }
        if (!a.empty()) indent_str(out, indent, depth);
        out.push_back(']');
        break;
    }
    case Value::Type::Object: {
        out.push_back('{');
        const auto& o = v.as_object();
        bool first = true;
        for (const auto& kv : o) {
            if (!first) out.push_back(',');
            first = false;
            indent_str(out, indent, depth + 1);
            dump_string(kv.first, out);
            out.push_back(':');
            if (indent >= 0) out.push_back(' ');
            dump_impl(kv.second, out, indent, depth + 1);
        }
        if (!first) indent_str(out, indent, depth);
        out.push_back('}');
        break;
    }
    }
}

} // namespace

std::string Value::dump(int indent) const {
    std::string out;
    dump_impl(*this, out, indent, 0);
    return out;
}

bool Value::parse(const std::string& input, Value* out, std::string* err) {
    Parser p(input, err);
    return p.run(out);
}

} // namespace json
