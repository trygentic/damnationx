#include <gtest/gtest.h>

#include <cstdio>
#include <string>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "utils/file_util.h"
#include "utils/unrest_launch.hpp"

using namespace devilution;

namespace {

constexpr int64_t Now = 1'765'000'000'000;

std::string Token(std::string_view v, std::string_view product, int64_t createdAtMs)
{
	return std::string(R"({"v":)") + std::string(v) + R"(,"productId":")" + std::string(product)
	    + R"(","nonce":"0123456789abcdef0123456789abcdef","createdAtMs":)" + std::to_string(createdAtMs) + "}";
}

std::string TempPath(const char *name)
{
	return std::string("Test_unrest_launch_") + name + ".json";
}

void Write(const std::string &path, const std::string &text)
{
	FILE *file = std::fopen(path.c_str(), "wb");
	ASSERT_NE(file, nullptr);
	std::fwrite(text.data(), 1, text.size(), file);
	std::fclose(file);
}

TEST(UnrestLaunch, AcceptsAFreshTokenUpTo120SecondsAnd5SecondsAhead)
{
	for (const int64_t age : { 0, 1, 60'000, 120'000, -1, -5'000 })
		EXPECT_EQ(CheckUnrestLaunchToken(Token("1", "damnationx", Now - age), Now), UnrestLaunchToken::Accepted) << age;
	// The DamnationX launcher writes exactly this layout (tools/launcher/src/unrest_launch.rs).
	EXPECT_EQ(CheckUnrestLaunchToken(R"({"v":1,"productId":"damnationx","nonce":"9f86d081884c7d659a2feaa0c55ad015","createdAtMs":1765000000000})", Now),
	    UnrestLaunchToken::Accepted);
	EXPECT_EQ(CheckUnrestLaunchToken(" {\n \"createdAtMs\" : 1765000000000 , \"nonce\":\"0123456789abcdef0123456789abcdef\", \"productId\":\"damnation\\u0078\", \"v\":1, \"extra\":{\"a\":[1,-2.5e3,true,null,\"\\\"\"]}}\r\n", Now),
	    UnrestLaunchToken::Accepted);
}

TEST(UnrestLaunch, RefusesOldFutureForeignAndMalformedTokens)
{
	EXPECT_EQ(CheckUnrestLaunchToken(Token("1", "damnationx", Now - 120'001), Now), UnrestLaunchToken::Expired);
	EXPECT_EQ(CheckUnrestLaunchToken(Token("1", "damnationx", Now + 5'001), Now), UnrestLaunchToken::Expired);
	EXPECT_EQ(CheckUnrestLaunchToken(Token("1", "damnationx", INT64_MIN), Now), UnrestLaunchToken::Expired);
	EXPECT_EQ(CheckUnrestLaunchToken(Token("2", "damnationx", Now), Now), UnrestLaunchToken::WrongVersion);
	EXPECT_EQ(CheckUnrestLaunchToken(Token("1", "gamegen", Now), Now), UnrestLaunchToken::WrongProduct);
	for (const char *v : { "\"1\"", "1.5", "1.0", "1e0", "-1", "01", "true" })
		EXPECT_EQ(CheckUnrestLaunchToken(Token(v, "damnationx", Now), Now), UnrestLaunchToken::Malformed) << v;
	for (const char *text : {
	         "",
	         "{}",
	         "[]",
	         "not json",
	         R"({"v":1,"productId":"damnationx","createdAtMs":1765000000000})",
	         R"({"v":1,"productId":"damnationx","nonce":"a","createdAtMs":1765000000000.5})",
	         R"({"v":1,"productId":"damnationx","nonce":"a","createdAtMs":1765000000000}x)",
	         R"({"v":1,"v":1,"productId":"damnationx","nonce":"a","createdAtMs":1765000000000})",
	         R"({"v":1,"productId":"damnationx","nonce":"a","createdAtMs":1765000000000,})",
	         R"({"v":1,"productId":"damnationx","nonce":"\ud800","createdAtMs":1765000000000})",
	         R"({"v":1,"productId":"damnationx","nonce":"a","createdAtMs":1765000000000,"x":[)",
	     })
		EXPECT_EQ(CheckUnrestLaunchToken(text, Now), UnrestLaunchToken::Malformed) << text;
}

TEST(UnrestLaunch, RefusesANonceThatIsNot32LowercaseHexDigits)
{
	for (const char *nonce : {
	         "",
	         "ab",
	         "0123456789abcdef0123456789abcde",
	         "0123456789abcdef0123456789abcdef0",
	         "0123456789ABCDEF0123456789abcdef",
	         "0123456789abcdef0123456789abcdeg",
	         "0123456789abcdef 123456789abcdef",
	     }) {
		const std::string text = std::string(R"({"v":1,"productId":"damnationx","nonce":")") + nonce + R"(","createdAtMs":1765000000000})";
		EXPECT_EQ(CheckUnrestLaunchToken(text, Now), UnrestLaunchToken::Malformed) << nonce;
	}
}

TEST(UnrestLaunch, RefusesInvalidUtf8)
{
	const std::string valid = Token("1", "damnationx", Now);
	// Valid UTF-8 outside the known members is fine, as in Rust.
	EXPECT_EQ(CheckUnrestLaunchToken(valid.substr(0, valid.size() - 1) + ",\"x\":\"\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\"}", Now), UnrestLaunchToken::Accepted);
	for (const char *bytes : { "\xFF", "\xC0\xAF", "\xE0\x80\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xC3", "\x80" }) {
		EXPECT_EQ(CheckUnrestLaunchToken(valid.substr(0, valid.size() - 1) + ",\"x\":\"" + bytes + "\"}", Now), UnrestLaunchToken::Malformed);
		EXPECT_EQ(CheckUnrestLaunchToken(valid + " " + bytes, Now), UnrestLaunchToken::Malformed);
	}
}

TEST(UnrestLaunch, AcceptingDeletesTheFileAndRefusingKeepsIt)
{
	const std::string good = TempPath("good");
	Write(good, Token("1", "damnationx", Now));
	EXPECT_EQ(AcceptUnrestLaunchToken(good, Now + 1'000), UnrestLaunchToken::Accepted);
	EXPECT_FALSE(FileExists(good));
	EXPECT_EQ(AcceptUnrestLaunchToken(good, Now), UnrestLaunchToken::Unreadable);
	EXPECT_EQ(AcceptUnrestLaunchToken("", Now), UnrestLaunchToken::Unreadable);

	const std::string old = TempPath("old");
	Write(old, Token("1", "damnationx", Now - 200'000));
	EXPECT_EQ(AcceptUnrestLaunchToken(old, Now), UnrestLaunchToken::Expired);
	EXPECT_TRUE(FileExists(old));
	RemoveFile(old.c_str());

	// At most 64 KiB, as in the launcher: a valid token padded past it is refused and kept.
	const std::string big = TempPath("big");
	std::string text = Token("1", "damnationx", Now);
	text.append(64 * 1024 + 1 - text.size(), ' ');
	Write(big, text);
	EXPECT_EQ(AcceptUnrestLaunchToken(big, Now), UnrestLaunchToken::Malformed);
	EXPECT_TRUE(FileExists(big));
	text.resize(64 * 1024);
	Write(big, text);
	EXPECT_EQ(AcceptUnrestLaunchToken(big, Now), UnrestLaunchToken::Accepted);
	EXPECT_FALSE(FileExists(big));
}

#ifndef _WIN32
TEST(UnrestLaunch, AReadOnlyTokenIsStillDeletedOnceAccepted)
{
	const std::string path = TempPath("read_only");
	Write(path, Token("1", "damnationx", Now));
	ASSERT_EQ(chmod(path.c_str(), 0444), 0);
	EXPECT_EQ(AcceptUnrestLaunchToken(path, Now), UnrestLaunchToken::Accepted);
	EXPECT_FALSE(FileExists(path));
	EXPECT_EQ(AcceptUnrestLaunchToken(path, Now), UnrestLaunchToken::Unreadable);
}
#endif

TEST(UnrestLaunch, FindsTheTokenArgumentAndExemptRuns)
{
	char program[] = "damnationx_host";
	char token[] = "--unrest-launch=/tmp/a b.json";
	char diablo[] = "--diablo";
	char headless[] = "--headless";
	char bot[] = "--bot-rendered";
	char import[] = "--import-d2-sounds";
	char *launched[] = { program, diablo, token };
	EXPECT_EQ(UnrestLaunchTokenPath(3, launched), "/tmp/a b.json");
	EXPECT_FALSE(IsUnattendedRun(3, launched));
	char *direct[] = { program, diablo };
	EXPECT_EQ(UnrestLaunchTokenPath(2, direct), "");
	for (char *flag : { headless, bot, import }) {
		char *run[] = { program, flag };
		EXPECT_TRUE(IsUnattendedRun(2, run)) << flag;
	}
}

} // namespace
