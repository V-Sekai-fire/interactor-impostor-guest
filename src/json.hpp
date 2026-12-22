#pragma once

#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace impostor {

struct Json {
	enum Type { Null, Bool, Number, String, List, Object };
	Type type = Null;
	bool flag = false;
	double number = 0;
	std::string text;
	std::vector<Json> items;
	std::vector<std::string> keys;
	// Where the value stands in the text, so that one member can be replaced and the rest kept to the byte.
	size_t begin = 0, end = 0;

	const Json *find(std::string_view key) const {
		for (size_t i = 0; i < keys.size(); ++i)
			if (keys[i] == key)
				return &items[i];
		return nullptr;
	}
};

class JsonReader {
	std::string_view s;
	size_t at = 0;

	[[noreturn]] static void bad() { throw std::runtime_error("Invalid capture metadata: not JSON"); }
	void space() {
		while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r'))
			++at;
	}
	char peek() {
		space();
		if (at >= s.size())
			bad();
		return s[at];
	}
	bool take(char c) {
		if (peek() != c)
			return false;
		++at;
		return true;
	}
	void word(std::string_view w) {
		if (s.substr(at, w.size()) != w)
			bad();
		at += w.size();
	}
	std::string string() {
		if (!take('"'))
			bad();
		std::string out;
		while (true) {
			if (at >= s.size() || (unsigned char)s[at] < 0x20)
				bad();
			char c = s[at++];
			if (c == '"')
				return out;
			if (c == '\\') {
				if (at >= s.size())
					bad();
				switch (c = s[at++]) {
					case '"': case '\\': case '/': break;
					case 'b': c = '\b'; break;
					case 'f': c = '\f'; break;
					case 'n': c = '\n'; break;
					case 'r': c = '\r'; break;
					case 't': c = '\t'; break;
					// No key or MIME type in the format needs \u, so it only has to be well formed.
					case 'u':
						for (int i = 0; i < 4; ++i, ++at)
							if (at >= s.size() || !std::isxdigit((unsigned char)s[at]))
								bad();
						c = '?';
						break;
					default: bad();
				}
			}
			out += c;
		}
	}
	double number() {
		const size_t from = at;
		auto digits = [&] {
			const size_t first = at;
			while (at < s.size() && s[at] >= '0' && s[at] <= '9')
				++at;
			if (at == first)
				bad();
		};
		if (s[at] == '-')
			++at;
		digits();
		if (at < s.size() && s[at] == '.') {
			++at;
			digits();
		}
		if (at < s.size() && (s[at] == 'e' || s[at] == 'E')) {
			++at;
			if (at < s.size() && (s[at] == '+' || s[at] == '-'))
				++at;
			digits();
		}
		return std::strtod(std::string(s.substr(from, at - from)).c_str(), nullptr);
	}
	Json value(int depth) {
		if (depth > 16)
			bad();
		Json v;
		const char c = peek();
		v.begin = at;
		if (c == '{') {
			v.type = Json::Object;
			++at;
			if (take('}')) {
				v.end = at;
				return v;
			}
			do {
				peek();
				v.keys.push_back(string());
				if (!take(':'))
					bad();
				v.items.push_back(value(depth + 1));
			} while (take(','));
			if (!take('}'))
				bad();
		} else if (c == '[') {
			v.type = Json::List;
			++at;
			if (take(']')) {
				v.end = at;
				return v;
			}
			do
				v.items.push_back(value(depth + 1));
			while (take(','));
			if (!take(']'))
				bad();
		} else if (c == '"') {
			v.type = Json::String;
			v.text = string();
		} else if (c == 't' || c == 'f') {
			v.type = Json::Bool;
			v.flag = c == 't';
			word(v.flag ? "true" : "false");
		} else if (c == 'n') {
			word("null");
		} else {
			v.type = Json::Number;
			v.number = number();
		}
		v.end = at;
		return v;
	}

public:
	explicit JsonReader(std::string_view text) : s(text) {}
	Json read() {
		Json v = value(0);
		space();
		if (at != s.size())
			bad();
		return v;
	}
};

} // namespace impostor
