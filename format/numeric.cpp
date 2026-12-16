#include "numeric.hpp"

#include <cmath>
#include <cstdlib>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace cl {

namespace {

const char kSpace[] = " \t\r\n";

std::string trimmed(const std::string &text) {
	const size_t first = text.find_first_not_of(kSpace);
	if (first == std::string::npos) return {};
	return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

// [+-]d[.d][(e|E)[+-]d] checked by hand, since libraries disagree on hex, nan, and inf.
bool isDecimal(const std::string &s, bool allowFraction) {
	size_t i = 0;
	auto sign = [&] { if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i; };
	auto digits = [&] {
		const size_t from = i;
		while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
		return i - from;
	};
	sign();
	size_t mantissa = digits();
	if (allowFraction && i < s.size() && s[i] == '.') {
		++i;
		mantissa += digits();
	}
	if (allowFraction && mantissa && i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
		++i;
		sign();
		if (!digits()) return false;
	}
	return mantissa && i == s.size();
}

// Classic locale because the writers always emit '.'.
template <class T> bool convert(const std::string &s, T &value) {
	std::istringstream in(s);
	in.imbue(std::locale::classic());
	return static_cast<bool>(in >> value);
}

[[noreturn]] void bad(const std::string &text, const std::string &what, const char *why) {
	throw std::runtime_error("circuit file: " + std::string(why) + " \"" + text +
	                         "\" in " + what);
}

} // namespace

void requireId(const std::string &text, const std::string &what, bool allowEmpty) {
	if (text.empty()) {
		if (allowEmpty) return;
		bad(text, what, "empty identifier");
	}
	for (char c : text)
		if (c < '0' || c > '9') bad(text, what, "identifier is not a decimal integer");
	if (std::strtoull(text.c_str(), nullptr, 10) > kMaxId) bad(text, what, "identifier out of range");
}

bool inRange(double v) {
	return std::isfinite(v) && (v == 0 || std::abs(v) >= std::numeric_limits<double>::min());
}

double parseDouble(const std::string &text, const std::string &what) {
	const std::string s = trimmed(text);
	if (!isDecimal(s, true)) bad(text, what, "malformed number");
	double v = 0;
	// Libraries disagree on reporting range errors, so the rule is ours, including underflow to 0.
	const bool nonzero = s.find_first_of("123456789") < s.find_first_of("eE");
	if (!convert(s, v) || !inRange(v) || (nonzero && v == 0))
		bad(text, what, "number out of range");
	return v;
}

long parseLong(const std::string &text, const std::string &what) {
	const std::string s = trimmed(text);
	if (!isDecimal(s, false)) bad(text, what, "malformed integer");
	long v = 0;
	if (!convert(s, v)) bad(text, what, "integer out of range");
	return v;
}

} // namespace cl
