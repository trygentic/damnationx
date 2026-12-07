#include "utils/unrest_launch.hpp"

#include <chrono>
#include <cstdio>
#include <optional>

#include "utils/file_util.h"
#include "utils/parse_int.hpp"

namespace devilution {

namespace {

constexpr int64_t MaxAgeMs = 120'000;
constexpr int64_t ClockSkewMs = 5'000;
constexpr int MaxDepth = 64;
constexpr size_t MaxTokenBytes = 64 * 1024;

bool IsDigit(char c)
{
	return c >= '0' && c <= '9';
}

/** Well-formed UTF-8 (no overlong forms, surrogates or code points past U+10FFFF), as Rust's `str` requires. */
bool IsUtf8(std::string_view text)
{
	for (size_t i = 0; i < text.size();) {
		const auto lead = static_cast<unsigned char>(text[i]);
		if (lead < 0x80) {
			++i;
			continue;
		}
		size_t length;
		unsigned char low = 0x80, high = 0xBF; // allowed range of the first continuation byte
		if (lead >= 0xC2 && lead <= 0xDF) {
			length = 2;
		} else if (lead >= 0xE0 && lead <= 0xEF) {
			length = 3;
			if (lead == 0xE0) low = 0xA0;
			if (lead == 0xED) high = 0x9F;
		} else if (lead >= 0xF0 && lead <= 0xF4) {
			length = 4;
			if (lead == 0xF0) low = 0x90;
			if (lead == 0xF4) high = 0x8F;
		} else {
			return false;
		}
		if (text.size() - i < length) return false;
		for (size_t n = 1; n < length; ++n) {
			const auto c = static_cast<unsigned char>(text[i + n]);
			if (c < (n == 1 ? low : 0x80) || c > (n == 1 ? high : 0xBF)) return false;
		}
		i += length;
	}
	return true;
}

bool IsNonce(std::string_view nonce)
{
	if (nonce.size() != 32) return false;
	for (const char c : nonce) {
		if (!IsDigit(c) && !(c >= 'a' && c <= 'f')) return false;
	}
	return true;
}

void AppendUtf8(std::string &out, uint32_t cp)
{
	if (cp < 0x80) {
		out += static_cast<char>(cp);
	} else if (cp < 0x800) {
		out += static_cast<char>(0xC0 | (cp >> 6));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		out += static_cast<char>(0xE0 | (cp >> 12));
		out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	} else {
		out += static_cast<char>(0xF0 | (cp >> 18));
		out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
		out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (cp & 0x3F));
	}
}

/** Strict JSON, as much as the token needs: every value is validated, the known members are kept. */
struct JsonCursor {
	std::string_view s;
	size_t i = 0;

	void Space()
	{
		while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
			++i;
	}

	bool Eat(char c)
	{
		Space();
		if (i >= s.size() || s[i] != c) return false;
		++i;
		return true;
	}

	bool Word(std::string_view word)
	{
		if (s.substr(i, word.size()) != word) return false;
		i += word.size();
		return true;
	}

	bool Digits()
	{
		const size_t start = i;
		while (i < s.size() && IsDigit(s[i]))
			++i;
		return i > start;
	}

	bool Hex4(uint32_t &out)
	{
		if (s.size() - i < 4) return false;
		out = 0;
		for (int n = 0; n < 4; ++n) {
			const char c = s[i++];
			out <<= 4;
			if (IsDigit(c)) out |= c - '0';
			else if (c >= 'a' && c <= 'f') out |= c - 'a' + 10;
			else if (c >= 'A' && c <= 'F') out |= c - 'A' + 10;
			else return false;
		}
		return true;
	}

	bool String(std::string &out)
	{
		if (!Eat('"')) return false;
		while (i < s.size()) {
			const auto c = static_cast<unsigned char>(s[i++]);
			if (c == '"') return true;
			if (c < 0x20) return false;
			if (c != '\\') {
				out += static_cast<char>(c);
				continue;
			}
			if (i >= s.size()) return false;
			switch (const char escaped = s[i++]) {
			case '"':
			case '\\':
			case '/': out += escaped; break;
			case 'b': out += '\b'; break;
			case 'f': out += '\f'; break;
			case 'n': out += '\n'; break;
			case 'r': out += '\r'; break;
			case 't': out += '\t'; break;
			case 'u': {
				uint32_t cp;
				if (!Hex4(cp)) return false;
				if (cp >= 0xD800 && cp <= 0xDBFF) {
					uint32_t low;
					if (!Word("\\u") || !Hex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
					cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
				} else if (cp >= 0xDC00 && cp <= 0xDFFF) {
					return false;
				}
				AppendUtf8(out, cp);
				break;
			}
			default: return false;
			}
		}
		return false;
	}

	bool Number(std::string_view &out)
	{
		Space();
		const size_t start = i;
		if (i < s.size() && s[i] == '-') ++i;
		if (i >= s.size()) return false;
		if (s[i] == '0') {
			++i;
		} else if (!Digits()) {
			return false;
		}
		if (i < s.size() && s[i] == '.') {
			++i;
			if (!Digits()) return false;
		}
		if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
			++i;
			if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
			if (!Digits()) return false;
		}
		out = s.substr(start, i - start);
		return true;
	}

	bool Value(int depth)
	{
		if (depth > MaxDepth) return false;
		Space();
		if (i >= s.size()) return false;
		switch (s[i]) {
		case '"': {
			std::string ignored;
			return String(ignored);
		}
		case '{':
			++i;
			if (Eat('}')) return true;
			do {
				std::string key;
				if (!String(key) || !Eat(':') || !Value(depth + 1)) return false;
			} while (Eat(','));
			return Eat('}');
		case '[':
			++i;
			if (Eat(']')) return true;
			do {
				if (!Value(depth + 1)) return false;
			} while (Eat(','));
			return Eat(']');
		case 't': return Word("true");
		case 'f': return Word("false");
		case 'n': return Word("null");
		default: {
			std::string_view ignored;
			return Number(ignored);
		}
		}
	}
};

struct TokenFields {
	std::optional<std::string_view> v;
	std::optional<std::string_view> createdAtMs;
	std::optional<std::string> productId;
	std::optional<std::string> nonce;
};

/** One JSON object holding all four members (each once, of the right JSON type), and nothing after it. */
bool ReadToken(std::string_view text, TokenFields &token)
{
	JsonCursor in { text };
	if (!in.Eat('{')) return false;
	if (!in.Eat('}')) {
		do {
			std::string key;
			if (!in.String(key) || !in.Eat(':')) return false;
			if (key == "v" || key == "createdAtMs") {
				std::optional<std::string_view> &field = key == "v" ? token.v : token.createdAtMs;
				std::string_view number;
				if (field || !in.Number(number)) return false;
				field = number;
			} else if (key == "productId" || key == "nonce") {
				std::optional<std::string> &field = key == "productId" ? token.productId : token.nonce;
				std::string value;
				if (field || !in.String(value)) return false;
				field = std::move(value);
			} else if (!in.Value(1)) {
				return false;
			}
		} while (in.Eat(','));
		if (!in.Eat('}')) return false;
	}
	in.Space();
	return in.i == text.size() && token.v && token.createdAtMs && token.productId && token.nonce;
}

/** A JSON integer (no fraction or exponent) that fits T. */
template <typename T>
std::optional<T> Integer(std::string_view number)
{
	T value;
	const auto [end, error] = ParseDecimal(number.data(), number.data() + number.size(), value);
	if (error != std::errc() || end != number.data() + number.size()) return std::nullopt;
	return value;
}

} // namespace

UnrestLaunchToken CheckUnrestLaunchToken(std::string_view json, int64_t nowMs)
{
	TokenFields token;
	if (!IsUtf8(json) || !ReadToken(json, token)) return UnrestLaunchToken::Malformed;
	const std::optional<uint64_t> version = Integer<uint64_t>(*token.v);
	const std::optional<int64_t> createdAtMs = Integer<int64_t>(*token.createdAtMs);
	if (!version || !createdAtMs) return UnrestLaunchToken::Malformed;
	if (*version != 1) return UnrestLaunchToken::WrongVersion;
	if (*token.productId != "damnationx") return UnrestLaunchToken::WrongProduct;
	if (!IsNonce(*token.nonce)) return UnrestLaunchToken::Malformed;
	if (*createdAtMs < nowMs - MaxAgeMs || *createdAtMs > nowMs + ClockSkewMs) return UnrestLaunchToken::Expired;
	return UnrestLaunchToken::Accepted;
}

UnrestLaunchToken AcceptUnrestLaunchToken(const std::string &path, int64_t nowMs)
{
	FILE *file = path.empty() ? nullptr : OpenFile(path.c_str(), "rb");
	if (file == nullptr) return UnrestLaunchToken::Unreadable;
	std::string text;
	char buffer[1024];
	for (size_t read; text.size() <= MaxTokenBytes && (read = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
		text.append(buffer, read);
	const bool failed = std::ferror(file) != 0;
	std::fclose(file);
	if (failed) return UnrestLaunchToken::Unreadable;
	if (text.size() > MaxTokenBytes) return UnrestLaunchToken::Malformed;
	const UnrestLaunchToken result = CheckUnrestLaunchToken(text, nowMs);
	if (result == UnrestLaunchToken::Accepted) {
#ifdef _WIN32
		RemoveFile(path.c_str());
#else
		// Not RemoveFile: on POSIX it deletes only a file it can open for writing, and a read-only
		// token left in place would start the game again for the rest of its 120 seconds.
		std::remove(path.c_str());
#endif
	}
	return result;
}

int64_t UnixTimeMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string_view UnrestLaunchTokenPath(int argc, char **argv)
{
	std::string_view path;
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg.starts_with(UnrestLaunchArgument)) path = arg.substr(UnrestLaunchArgument.size());
	}
	return path;
}

bool IsUnattendedRun(int argc, char **argv)
{
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--headless" || arg.starts_with("--bot-") || arg == "--import-d2-sounds") return true;
	}
	return false;
}

} // namespace devilution
