// Minimal JSON parser/serializer (RFC 8259 subset) — no external dependencies.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace json {

class Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Value() : type_(Type::Null) {}
    Value(std::nullptr_t) : type_(Type::Null) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(int64_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(size_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(double v) : type_(Type::Number), num_(v) {}
    Value(const char* s) : type_(Type::String), str_(s ? s : "") {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}
    Value(Array a) : type_(Type::Array), arr_(std::move(a)) {}
    Value(Object o) : type_(Type::Object), obj_(std::move(o)) {}

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool def = false) const { return type_ == Type::Bool ? bool_ : def; }
    double as_number(double def = 0.0) const { return type_ == Type::Number ? num_ : def; }
    int64_t as_int(int64_t def = 0) const { return type_ == Type::Number ? static_cast<int64_t>(num_) : def; }
    const std::string& as_string() const { static const std::string empty; return type_ == Type::String ? str_ : empty; }
    std::string as_string(const std::string& def) const { return type_ == Type::String ? str_ : def; }
    const Array& as_array() const { static const Array empty; return type_ == Type::Array ? arr_ : empty; }
    const Object& as_object() const { static const Object empty; return type_ == Type::Object ? obj_ : empty; }

    Array& arr() { type_ = Type::Array; return arr_; }
    Object& obj() { type_ = Type::Object; return obj_; }
    std::string& str() { type_ = Type::String; return str_; }

    bool has(const std::string& key) const { return type_ == Type::Object && obj_.count(key) != 0; }
    const Value* find(const std::string& key) const {
        if (type_ != Type::Object) return nullptr;
        auto it = obj_.find(key);
        return it == obj_.end() ? nullptr : &it->second;
    }
    void set(const std::string& key, Value v) { obj()[key] = std::move(v); }
    void push_back(Value v) { arr().push_back(std::move(v)); }

    std::string dump(int indent = -1) const;

    // Returns false on malformed input; *err (optional) gets a human-readable message.
    static bool parse(const std::string& input, Value* out, std::string* err = nullptr);

private:
    Type type_;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    Array arr_;
    Object obj_;
};

} // namespace json
