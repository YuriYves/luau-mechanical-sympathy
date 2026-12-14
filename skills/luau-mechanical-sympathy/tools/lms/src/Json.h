//===--- Json.h - Minimal JSON value, parser and writer ---------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lms::json {
  struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object };

    Kind kind = Kind::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    std::vector<std::pair<std::string, Value>> object;

    static Value makeNumber(double N);
    static Value makeString(std::string S);
    static Value makeBool(bool B);
    static Value makeArray();
    static Value makeObject();

    /// Returns the member named \p Key, or nullptr.
    const Value *find(std::string_view Key) const;
    /// Returns the number member \p Key, or \p Fallback when absent.
    double numberOr(std::string_view Key, double Fallback) const;

    Value &push(Value V);
    Value &set(std::string Key, Value V);

    bool isObject() const { return kind == Kind::Object; }
    bool isArray() const { return kind == Kind::Array; }
    bool isNumber() const { return kind == Kind::Number; }
  };

  /// Parses \p Text. Throws std::runtime_error on malformed input.
  Value parse(std::string_view Text);

  /// Serializes \p V; \p Indent < 0 writes a single line.
  std::string dump(const Value &V, int Indent = -1);
} // namespace lms::json