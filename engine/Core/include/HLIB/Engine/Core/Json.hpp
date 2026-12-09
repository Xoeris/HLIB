// HEngine serialization: a small JSON value with a strict parser and a deterministic writer (sorted keys), used for
// versioned engine assets such as .hscene (ARCHITECTURE §6, Rule 8).
#pragma once

#include "HLIB/Engine/Core/Core.hpp"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace HLIB::Engine::Serialization {
using Core::Result;


class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;  // null
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(double n) : type_(Type::Number), num_(n) {}
    Json(int n) : type_(Type::Number), num_(n) {}
    Json(uint32_t n) : type_(Type::Number), num_(n) {}
    Json(const char* s) : type_(Type::String), str_(s) {}
    Json(std::string s) : type_(Type::String), str_(std::move(s)) {}
    static Json Array() { Json j; j.type_ = Type::Array; return j; }
    static Json Object() { Json j; j.type_ = Type::Object; return j; }

    Type GetType() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsNumber() const { return type_ == Type::Number; }
    bool IsString() const { return type_ == Type::String; }
    bool IsArray() const { return type_ == Type::Array; }
    bool IsObject() const { return type_ == Type::Object; }

    // typed reads with a fallback when the value has another type
    double Num(double fallback = 0) const { return type_ == Type::Number ? num_ : fallback; }
    bool Bool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    const std::string& Str() const { static const std::string empty; return type_ == Type::String ? str_ : empty; }

    // arrays
    size_t Size() const { return type_ == Type::Array ? arr_.size() : type_ == Type::Object ? obj_.size() : 0; }
    const Json& operator[](size_t i) const;
    void Push(Json v);
    // objects
    bool Has(const std::string& key) const { return type_ == Type::Object && obj_.count(key); }
    const Json& operator[](const std::string& key) const;  // null when missing
    Json& Set(const std::string& key, Json v);             // returns the stored value
    const std::map<std::string, Json>& Members() const { return obj_; }

    std::string Dump(int indent = 2) const;
    static Result<Json> Parse(const std::string& text);  // errors carry line:column

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0;
    std::string str_;
    std::vector<Json> arr_;
    std::map<std::string, Json> obj_;
    void DumpTo(std::string& out, int indent, int depth) const;
};

}  // namespace HLIB::Engine::Serialization
