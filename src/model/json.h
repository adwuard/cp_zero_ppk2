/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace model::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool boolean(bool fallback = false) const {
        return type_ == Type::Bool ? bool_ : fallback;
    }
    double number(double fallback = 0.0) const {
        return type_ == Type::Number ? number_ : fallback;
    }
    int64_t integer(int64_t fallback = 0) const {
        return type_ == Type::Number ? static_cast<int64_t>(number_) : fallback;
    }
    const std::string& string() const;
    std::string str(const std::string& fallback = {}) const {
        return type_ == Type::String ? string_ : fallback;
    }
    const std::vector<Value>& array() const;
    const std::vector<std::pair<std::string, Value>>& object() const { return object_; }

    const Value* find(const std::string& key) const;
    const Value& at(const std::string& key) const;
    std::string get_str(const char* key, const std::string& fallback = {}) const;
    int64_t get_int(const char* key, int64_t fallback = 0) const;
    bool get_bool(const char* key, bool fallback = false) const;

private:
    friend class Parser;

    Type type_{Type::Null};
    bool bool_{false};
    double number_{0.0};
    std::string string_;
    std::vector<Value> array_;
    std::vector<std::pair<std::string, Value>> object_;
};

bool parse(const std::string& text, Value& out, std::string* error = nullptr);
std::string escape(const std::string& text);

} // namespace model::json
