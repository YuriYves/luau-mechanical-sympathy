#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>
#include <string_view>
#include <utility>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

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

		const Value *find(std::string_view Key) const;
		double numberOr(std::string_view Key, double Fallback) const;

		Value &push(Value V);
		Value &set(std::string Key, Value V);

		bool isObject() const { return kind == Kind::Object; }
		bool isArray() const { return kind == Kind::Array; }
		bool isNumber() const { return kind == Kind::Number; }
	};
	
	Value parse(std::string_view Text);
	std::string dump(const Value &V, int Indent = -1);
}