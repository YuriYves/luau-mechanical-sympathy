//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "Json.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms::json {
	//===----------------------------------------------------------------------===//
	// Value
	//===----------------------------------------------------------------------===//

	Value Value::makeNumber(double N) {
		Value V;
		V.kind = Kind::Number;
		V.number = N;
		return V;
	}
	
	Value Value::makeString(std::string S) {
		Value V;
		V.kind = Kind::String;
		V.string = std::move(S);
		return V;
	}
	
	Value Value::makeBool(bool B) {
		Value V;
		V.kind = Kind::Bool;
		V.boolean = B;
		return V;
	}

	Value Value::makeArray() {
		Value V;
		V.kind = Kind::Array;
		return V;
	}

	Value Value::makeObject() {
		Value V;
		V.kind = Kind::Object;
		return V;
	}

	const Value *Value::find(std::string_view Key) const {
		for (const auto &[K, V] : object)
			if (K == Key) return &V;
		return nullptr;
	}

	double Value::numberOr(std::string_view Key, double Fallback) const {
		const Value *V = find(Key);
		return V && V->isNumber() ? V->number : Fallback;
	}

	Value &Value::push(Value V) {
		array.push_back(std::move(V));
		return array.back();
	}

	Value &Value::set(std::string Key, Value V) {
		object.emplace_back(std::move(Key), std::move(V));
		return object.back().second;
	}

	//===----------------------------------------------------------------------===//
	// Parser
	//===----------------------------------------------------------------------===//

	namespace {

	class Parser {
	public:
		explicit Parser(std::string_view Text) : Text(Text) {}
		
		Value parseDocument() {
			Value V = parseValue();
			skipSpace();
			if (Pos != Text.size()) fail("trailing characters");
			return V;
		}

	private:
		std::string_view Text;
		size_t Pos = 0;
		
		[[noreturn]] void fail(const char *What) const { throw std::runtime_error(std::string("json: ") + What + " at offset " + std::to_string(Pos)); }
		
		void skipSpace() { while (Pos < Text.size() && (Text[Pos] == ' ' || Text[Pos] == '\n' || Text[Pos] == '\r' || Text[Pos] == '\t')) ++Pos; }

		bool consume(char C) {
			skipSpace();
			if (Pos < Text.size() && Text[Pos] == C) {
				++Pos;
				return true;
			}
			return false;
		}
		
		void expect(char C) { if (!consume(C)) fail("unexpected character"); }

		bool consumeWord(std::string_view W) {
			if (Text.substr(Pos, W.size()) != W) return false;
			Pos += W.size();
			return true;
		}

		std::string parseString() {
			expect('"');
			std::string Out;
			while (Pos < Text.size() && Text[Pos] != '"') {
				char C = Text[Pos++];
				if (C != '\\') {
					Out += C;
					continue;
				}
				if (Pos >= Text.size())
					fail("bad escape");
				char E = Text[Pos++];
				switch (E) {
				case 'n': Out += '\n'; break;
				case 't': Out += '\t'; break;
				case 'r': Out += '\r'; break;
				case 'b': Out += '\b'; break;
				case 'f': Out += '\f'; break;
				case 'u': {
					if (Pos + 4 > Text.size()) fail("bad unicode escape");
					unsigned Code = std::strtoul(std::string(Text.substr(Pos, 4)).c_str(), nullptr, 16);
					Pos += 4;
					
					if (Code >= 0xD800 && Code < 0xDC00 && Pos + 6 <= Text.size() && Text.substr(Pos, 2) == "\\u") {
						unsigned Low = std::strtoul(std::string(Text.substr(Pos + 2, 4)).c_str(), nullptr, 16);
						Pos += 6;
						Code = 0x10000 + ((Code - 0xD800) << 10) + ((Low - 0xDC00) & 0x3FF);
						Out += char(0xF0 | (Code >> 18));
						Out += char(0x80 | ((Code >> 12) & 0x3F));
						Out += char(0x80 | ((Code >> 6) & 0x3F));
						Out += char(0x80 | (Code & 0x3F));
						break;
					}
					if (Code < 0x80) {
						Out += char(Code);
					} else if (Code < 0x800) {
						Out += char(0xC0 | (Code >> 6));
						Out += char(0x80 | (Code & 0x3F));
					} else {
						Out += char(0xE0 | (Code >> 12));
						Out += char(0x80 | ((Code >> 6) & 0x3F));
						Out += char(0x80 | (Code & 0x3F));
					}
					break;
				}
				default: Out += E; break;
				}
			}
			expect('"');
			return Out;
		}
		
		Value parseValue() {
			skipSpace();
			if (Pos >= Text.size())
				fail("unexpected end");
			char C = Text[Pos];
			if (C == '{') {
				++Pos;
				Value V = Value::makeObject();
				if (consume('}'))
					return V;
				do {
					skipSpace();
					std::string Key = parseString();
					expect(':');
					V.set(std::move(Key), parseValue());
				} while (consume(','));
				expect('}');
				return V;
			}
			if (C == '[') {
				++Pos;
				Value V = Value::makeArray();
				if (consume(']'))
					return V;
				do
					V.push(parseValue());
				while (consume(','));
				expect(']');
				return V;
			}
			if (C == '"') return Value::makeString(parseString());
			if (consumeWord("true")) return Value::makeBool(true);
			if (consumeWord("false")) return Value::makeBool(false);
			if (consumeWord("null")) return Value();
			
			const char *Begin = Text.data() + Pos;
			char *End = nullptr;
			double N = std::strtod(Begin, &End);
			
			if (End == Begin) fail("bad value");
			Pos += size_t(End - Begin);
			return Value::makeNumber(N);
		}
	};

	//===----------------------------------------------------------------------===//
	// Writer
	//===----------------------------------------------------------------------===//

	void writeString(std::string &Out, const std::string &S) {
		Out += '"';
		for (unsigned char C : S) {
			if (C == '"' || C == '\\') {
				Out += '\\';
				Out += char(C);
			} else if (C == '\n') {
				Out += "\\n";
			} else if (C == '\t') {
				Out += "\\t";
			} else if (C >= 32) {
				Out += char(C);
			} else {
				char Buf[8];
				std::snprintf(Buf, sizeof(Buf), "\\u%04x", unsigned(C));
				Out += Buf;
			}
		}
		Out += '"';
	}

	void writeNumber(std::string &Out, double N) {
		if (!std::isfinite(N)) {
			Out += "null";
			return;
		}
		char Buf[32];
		if (N == std::floor(N) && std::fabs(N) < 1e15)
			std::snprintf(Buf, sizeof(Buf), "%.0f", N);
		else std::snprintf(Buf, sizeof(Buf), "%.6g", N);
		Out += Buf;
	}

	void write(std::string &Out, const Value &V, int Indent, int Depth) {
		auto newline = [&](int D) {
			if (Indent < 0)
				return;
			Out += '\n';
			Out.append(size_t(Indent * D), ' ');
		};
		switch (V.kind) {
		case Value::Kind::Null: Out += "null"; break;
		case Value::Kind::Bool: Out += V.boolean ? "true" : "false"; break;
		case Value::Kind::Number: writeNumber(Out, V.number); break;
		case Value::Kind::String: writeString(Out, V.string); break;
		case Value::Kind::Array:
			Out += '[';
			for (size_t I = 0; I < V.array.size(); ++I) {
				if (I)
					Out += ',';
				newline(Depth + 1);
				write(Out, V.array[I], Indent, Depth + 1);
			}
			if (!V.array.empty())
				newline(Depth);
			Out += ']';
			break;
		case Value::Kind::Object:
			Out += '{';
			for (size_t I = 0; I < V.object.size(); ++I) {
				if (I) Out += ',';
				newline(Depth + 1);
				writeString(Out, V.object[I].first);
				Out += Indent < 0 ? ":" : ": ";
				write(Out, V.object[I].second, Indent, Depth + 1);
			}
			if (!V.object.empty())
				newline(Depth);
			Out += '}';
			break;
		}
	}

	} // namespace

	Value parse(std::string_view Text) { return Parser(Text).parseDocument(); }

	std::string dump(const Value &V, int Indent) {
		std::string Out;
		write(Out, V, Indent, 0);
		return Out;
	}
} // namespace lms::json