#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "usage_terms.hpp"

namespace devilution::usage_metrics {
namespace {

constexpr const char *Id = "0123456789abcdef0123456789abcdef";

TEST(UnrestTermsTest, AcceptsBothValidVariables)
{
	const std::optional<UnrestTerms> terms = ParseUnrestTerms("1", Id);
	ASSERT_TRUE(terms.has_value());
	EXPECT_EQ(terms->version, 1);
	EXPECT_EQ(terms->installId, Id);

	const std::optional<UnrestTerms> later = ParseUnrestTerms("12", "ffffffffffffffffffffffffffffffff");
	ASSERT_TRUE(later.has_value());
	EXPECT_EQ(later->version, 12);
	EXPECT_EQ(later->installId, "ffffffffffffffffffffffffffffffff");

	EXPECT_EQ(ParseUnrestTerms("999999999", Id)->version, 999999999);
}

TEST(UnrestTermsTest, UnsetVariables)
{
	EXPECT_FALSE(ParseUnrestTerms(nullptr, nullptr).has_value());
	EXPECT_FALSE(ParseUnrestTerms("1", nullptr).has_value());
	EXPECT_FALSE(ParseUnrestTerms(nullptr, Id).has_value());
}

TEST(UnrestTermsTest, EmptyVariables)
{
	EXPECT_FALSE(ParseUnrestTerms("", "").has_value());
	EXPECT_FALSE(ParseUnrestTerms("", Id).has_value());
	EXPECT_FALSE(ParseUnrestTerms("1", "").has_value());
}

TEST(UnrestTermsTest, RejectsBadTermsVersions)
{
	for (const char *version : { "0", "00", "01", "-1", "+1", " 1", "1 ", "1\n", "1.0", "1e3", "0x1", "one", "1a",
	         "1000000000", "2147483648", "99999999999999999999" }) {
		EXPECT_FALSE(ParseUnrestTerms(version, Id).has_value()) << '"' << version << '"';
	}
}

TEST(UnrestTermsTest, RejectsBadInstallIds)
{
	for (const char *id : {
	         "0123456789ABCDEF0123456789ABCDEF",     // uppercase
	         "0123456789abcdef0123456789abcdeF",     // one uppercase digit
	         "0123456789abcdef0123456789abcde",      // 31
	         "0123456789abcdef0123456789abcdef0",    // 33
	         "0123456789abcdef0123456789abcdeg",     // not hex
	         "01234567-89ab-4def-8123-456789abcdef", // a UUID with dashes
	         " 0123456789abcdef0123456789abcdef",
	         "0123456789abcdef0123456789abcdef ",
	     }) {
		EXPECT_FALSE(ParseUnrestTerms("1", id).has_value()) << '"' << id << '"';
	}
}

TEST(UnrestTermsTest, OneValidVariableIsNotEnough)
{
	EXPECT_FALSE(ParseUnrestTerms("0", Id).has_value());
	EXPECT_FALSE(ParseUnrestTerms("1", "0123456789ABCDEF0123456789ABCDEF").has_value());
}

TEST(UsageDecisionTest, ExclusionsComeFirst)
{
	// A bot, headless companion, demo, the playtest or DAMNATIONX_USAGE_STATS=0: never sent or asked, even with
	// Unrest's terms accepted or the player's yes in diablo.ini.
	for (const bool unrest : { false, true }) {
		for (const bool answered : { false, true }) {
			for (const bool shares : { false, true }) {
				const UsageDecision decision = DecideUsage(/*excluded=*/true, unrest, answered, shares);
				EXPECT_EQ(decision.source, UsageSource::Excluded);
				EXPECT_FALSE(decision.send);
				EXPECT_FALSE(decision.ask);
				EXPECT_FALSE(decision.locked);
			}
		}
	}
}

TEST(UsageDecisionTest, UnrestTermsComeBeforeThePlayersChoice)
{
	// Sent and locked on whatever the player answered before, and never asked.
	for (const bool answered : { false, true }) {
		for (const bool shares : { false, true }) {
			const UsageDecision decision = DecideUsage(/*excluded=*/false, /*unrestTerms=*/true, answered, shares);
			EXPECT_EQ(decision.source, UsageSource::UnrestTerms);
			EXPECT_TRUE(decision.send);
			EXPECT_FALSE(decision.ask);
			EXPECT_TRUE(decision.locked);
		}
	}
}

TEST(UsageDecisionTest, WithoutUnrestThePlayerDecides)
{
	const UsageDecision yes = DecideUsage(false, false, /*answered=*/true, /*shares=*/true);
	EXPECT_EQ(yes.source, UsageSource::Player);
	EXPECT_TRUE(yes.send);
	EXPECT_FALSE(yes.ask);
	EXPECT_FALSE(yes.locked);

	const UsageDecision no = DecideUsage(false, false, /*answered=*/true, /*shares=*/false);
	EXPECT_EQ(no.source, UsageSource::Player);
	EXPECT_FALSE(no.send);
	EXPECT_FALSE(no.ask);
	EXPECT_FALSE(no.locked);

	// Not answered yet, or an older version of the question: asked, and nothing sent until then, even with the
	// toggle on in diablo.ini.
	for (const bool shares : { false, true }) {
		const UsageDecision unanswered = DecideUsage(false, false, /*answered=*/false, shares);
		EXPECT_EQ(unanswered.source, UsageSource::Player);
		EXPECT_FALSE(unanswered.send);
		EXPECT_TRUE(unanswered.ask);
		EXPECT_FALSE(unanswered.locked);
	}
}

} // namespace
} // namespace devilution::usage_metrics
