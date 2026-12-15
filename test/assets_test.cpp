#include <gtest/gtest.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "engine/assets.hpp"
#include "engine/clx_sprite.hpp"
#include "utils/file_util.h"
#include "utils/paths.h"

using namespace devilution;

namespace {

class HasLooseLogicAssetsTest : public ::testing::Test {
protected:
	void SetUp() override
	{
		savedOverridePaths_ = OverridePaths;
		savedAssetsPath_ = paths::AssetsPath();
		OverridePaths.clear();

		const auto *testInfo = ::testing::UnitTest::GetInstance()->current_test_info();
		root_ = std::string("Test_") + testInfo->test_suite_name() + "_" + testInfo->name() + DIRECTORY_SEPARATOR_STR;
		assetsRoot_ = root_ + "fake_assets" DIRECTORY_SEPARATOR_STR;

		// A fake `/assets` directory providing the canonical assets that loose files can shadow.
		CreateFileAt(assetsRoot_ + "levels" DIRECTORY_SEPARATOR_STR "l1data" DIRECTORY_SEPARATOR_STR "l1.sol");
		CreateFileAt(assetsRoot_ + "txtdata" DIRECTORY_SEPARATOR_STR "towners" DIRECTORY_SEPARATOR_STR "towners.tsv");
		paths::SetAssetsPath(assetsRoot_);
	}

	void TearDown() override
	{
		for (const std::string &file : createdFiles_)
			RemoveFile(file.c_str());
		// The folders the files were created in go too, so no test leaves a `Test_...` tree in the working directory.
		std::error_code ignored;
		std::filesystem::remove_all(root_, ignored);
		OverridePaths = savedOverridePaths_;
		paths::SetAssetsPath(savedAssetsPath_);
	}

	// Creates an empty file in the override root, creating parent directories as needed.
	void CreateFile(const std::string &relativePath)
	{
		CreateFileAt(root_ + relativePath);
	}

	std::string root_;

private:
	void CreateFileAt(const std::string &path)
	{
		const std::string dir { Dirname(path) };
		RecursivelyCreateDir(dir.c_str());
		FILE *file = OpenFile(path.c_str(), "wb");
		ASSERT_NE(file, nullptr);
		std::fclose(file);
		createdFiles_.push_back(path);
	}

	std::string assetsRoot_;
	std::vector<std::string> savedOverridePaths_;
	std::string savedAssetsPath_;
	std::vector<std::string> createdFiles_;
};

TEST(ClxMalformedInputTest, RejectsTruncatedAndOverflowedTables)
{
	std::array<uint8_t, 8> truncated {};
	EXPECT_FALSE(IsValidClxSpriteList(truncated.data(), truncated.size()));

	std::array<uint8_t, 16> overflow {};
	overflow[0] = 0xFF;
	overflow[1] = 0xFF;
	overflow[2] = 0xFF;
	overflow[3] = 0x7F;
	EXPECT_FALSE(IsValidClxSpriteList(overflow.data(), overflow.size()));
	EXPECT_EQ(GetNumListsFromClxListOrSheetBuffer(overflow.data(), overflow.size()), 0);
}

TEST(ClxSpriteSheetTest, DetectsValidatedSpriteLists)
{
	std::array<uint8_t, 44> sheet {};
	auto write32 = [&sheet](size_t offset, uint32_t value) {
		sheet[offset] = static_cast<uint8_t>(value);
		sheet[offset + 1] = static_cast<uint8_t>(value >> 8);
		sheet[offset + 2] = static_cast<uint8_t>(value >> 16);
		sheet[offset + 3] = static_cast<uint8_t>(value >> 24);
	};
	auto writeList = [&write32, &sheet](size_t offset) {
		write32(offset, 1);
		write32(offset + 4, 12);
		write32(offset + 8, 18);
		sheet[offset + 12] = 6;
		sheet[offset + 14] = 1;
		sheet[offset + 16] = 1;
	};

	write32(0, 8);
	write32(4, 26);
	writeList(8);
	writeList(26);

	EXPECT_EQ(GetNumListsFromClxListOrSheetBuffer(sheet.data(), sheet.size()), 2);
}

TEST_F(HasLooseLogicAssetsTest, NoOverridePaths)
{
	EXPECT_FALSE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, OnlyNonLogicFiles)
{
	CreateFile("readme.txt");
	CreateFile("sub" DIRECTORY_SEPARATOR_STR "sprite.clx");
	CreateFile("tsv"); // Extension-less name shorter than the extensions being matched.
	OverridePaths.push_back(root_);
	EXPECT_FALSE(HasLooseLogicAssets());
}

#ifndef UNPACKED_MPQS
TEST_F(HasLooseLogicAssetsTest, LuaModEntryPoint)
{
	CreateFile("lua" DIRECTORY_SEPARATOR_STR "mods" DIRECTORY_SEPARATOR_STR "cheat" DIRECTORY_SEPARATOR_STR "init.lua");
	OverridePaths.push_back(root_);
	EXPECT_TRUE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, LuaOutsideLuaNamespaceIsInert)
{
	// The game only requests lua modules under `lua\`, so this file can never be loaded.
	CreateFile("cheat.lua");
	OverridePaths.push_back(root_);
	EXPECT_FALSE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, TsvShadowingExistingAsset)
{
	CreateFile("txtdata" DIRECTORY_SEPARATOR_STR "towners" DIRECTORY_SEPARATOR_STR "towners.tsv");
	OverridePaths.push_back(root_);
	EXPECT_TRUE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, SolShadowingExistingAsset)
{
	CreateFile("levels" DIRECTORY_SEPARATOR_STR "l1data" DIRECTORY_SEPARATOR_STR "l1.sol");
	OverridePaths.push_back(root_);
	EXPECT_TRUE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, BackupDirectoryIsInert)
{
	// A renamed directory does not shadow any asset the game requests.
	CreateFile("levels.bak" DIRECTORY_SEPARATOR_STR "l1data" DIRECTORY_SEPARATOR_STR "l1.sol");
	OverridePaths.push_back(root_);
	EXPECT_FALSE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, UppercaseLuaIsFlagged)
{
	CreateFile("LUA" DIRECTORY_SEPARATOR_STR "MODS" DIRECTORY_SEPARATOR_STR "CHEAT" DIRECTORY_SEPARATOR_STR "INIT.LUA");
	OverridePaths.push_back(root_);
	EXPECT_TRUE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, CaseCollisionWithCanonicalAssetIsFlagged)
{
	// Case-folding must detect an override even when the host filesystem is case-sensitive.
	CreateFile("TXTDATA" DIRECTORY_SEPARATOR_STR "TOWNERS" DIRECTORY_SEPARATOR_STR "TOWNERS.TSV");
	OverridePaths.push_back(root_);
	EXPECT_TRUE(HasLooseLogicAssets());
	// The rejected/overridden candidate does not remove the canonical asset.
	EXPECT_TRUE(FileExists((paths::AssetsPath() + "txtdata" DIRECTORY_SEPARATOR_STR "towners" DIRECTORY_SEPARATOR_STR "towners.tsv").c_str()));
}

TEST_F(HasLooseLogicAssetsTest, InactiveLooseModsAreInert)
{
	// Inactive loose mods under `mods/` are not override roots and their paths are never
	// requested relative to the pref path. Active loose mods get their own override root,
	// under which their lua files sit at `lua/mods/<name>/...` and are caught by the lua rule.
	CreateFile("mods" DIRECTORY_SEPARATOR_STR "inactive" DIRECTORY_SEPARATOR_STR "lua" DIRECTORY_SEPARATOR_STR "mods" DIRECTORY_SEPARATOR_STR "inactive" DIRECTORY_SEPARATOR_STR "init.lua");
	OverridePaths.push_back(root_);
	EXPECT_FALSE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, DeepExpansionLikeTreeIsBounded)
{
	// A hostile package can contain an arbitrarily deep directory tree. The integrity scan must
	// stop before recursive processing becomes unbounded, and must not turn an unrelated file into
	// a valid logic override.
	std::string path = "deep";
	for (unsigned depth = 0; depth != 20; ++depth)
		path += DIRECTORY_SEPARATOR_STR "x";
	path += DIRECTORY_SEPARATOR_STR "init.lua";
	CreateFile(path);
	OverridePaths.push_back(root_);
	EXPECT_FALSE(HasLooseLogicAssets());
}

TEST_F(HasLooseLogicAssetsTest, NonCanonicalAndTraversalLikeNamesAreInert)
{
	// Names that resemble traversal or package metadata are not requests made by the engine.
	// They must not replace the canonical asset supplied by the fake assets root.
	CreateFile("package" DIRECTORY_SEPARATOR_STR ".._evil.lua");
	CreateFile("txtdata" DIRECTORY_SEPARATOR_STR "towners" DIRECTORY_SEPARATOR_STR "towners.tsv.bak");
	OverridePaths.push_back(root_);
	EXPECT_FALSE(HasLooseLogicAssets());
	EXPECT_TRUE(FileExists((paths::AssetsPath() + "txtdata" DIRECTORY_SEPARATOR_STR "towners" DIRECTORY_SEPARATOR_STR "towners.tsv").c_str()));
}

#ifdef _WIN32
TEST(AssetsPathTest, ExtendedWindowsPathUsesNativeSeparators)
{
	const std::string previous = paths::AssetsPath();
	paths::SetAssetsPath(R"(\\?\C:\Game Folder/assets)");
	EXPECT_EQ(paths::AssetsPath(), R"(\\?\C:\Game Folder\assets\)");
	paths::SetAssetsPath(previous);
}
#endif

TEST(Diablo2HeroVoiceTest, OnlyHeroVoicesOfDiablo2SoundPacks)
{
	EXPECT_TRUE(IsDiablo2HeroVoiceOverride("/pref/mods/d2r-sounds-classic/", "sfx\\sorceror\\mage13.wav"));
	EXPECT_TRUE(IsDiablo2HeroVoiceOverride("/pref/mods/d2r-sounds-advanced/", "sfx/warrior/warior13.wav"));
	EXPECT_TRUE(IsDiablo2HeroVoiceOverride("C:\\pref\\mods\\d2sounds\\", "SFX\\Rogue\\rogue13.wav"));
	EXPECT_TRUE(IsDiablo2HeroVoiceOverride("/pref/mods/d2r-sounds-classic/", "sfx\\monk\\monk13.mp3"));
	// Other imported sounds keep coming from the pack.
	EXPECT_FALSE(IsDiablo2HeroVoiceOverride("/pref/mods/d2r-sounds-classic/", "sfx\\misc\\walk1.wav"));
	EXPECT_FALSE(IsDiablo2HeroVoiceOverride("/pref/mods/d2r-sounds-classic/", "sfx\\towners\\storytell1.wav"));
	EXPECT_FALSE(IsDiablo2HeroVoiceOverride("/pref/mods/d2r-sounds-classic/", "monsters\\zombie\\zombiea1.wav"));
	// Other mods and the pref folder itself may still replace hero voices.
	EXPECT_FALSE(IsDiablo2HeroVoiceOverride("/pref/mods/my-voices/", "sfx\\sorceror\\mage13.wav"));
	EXPECT_FALSE(IsDiablo2HeroVoiceOverride("/pref/", "sfx\\sorceror\\mage13.wav"));
}

using Diablo2HeroVoiceLookupTest = HasLooseLogicAssetsTest;

TEST_F(Diablo2HeroVoiceLookupTest, FindAssetSkipsPackVoicesUnlessEnabled)
{
	const std::string pack = "mods" DIRECTORY_SEPARATOR_STR "d2r-sounds-classic" DIRECTORY_SEPARATOR_STR;
	CreateFile(pack + "sfx" DIRECTORY_SEPARATOR_STR "sorceror" DIRECTORY_SEPARATOR_STR "mage13.wav");
	CreateFile(pack + "sfx" DIRECTORY_SEPARATOR_STR "misc" DIRECTORY_SEPARATOR_STR "walk1.wav");
	OverridePaths.push_back(root_ + pack);
	const bool saved = Diablo2HeroVoices();

	SetDiablo2HeroVoices(false);
	EXPECT_FALSE(FindAsset("sfx\\sorceror\\mage13.wav").ok());
	EXPECT_TRUE(FindAsset("sfx\\misc\\walk1.wav").ok());

	SetDiablo2HeroVoices(true);
	EXPECT_TRUE(FindAsset("sfx\\sorceror\\mage13.wav").ok());

	SetDiablo2HeroVoices(saved);
}

TEST(SoundPackNameTest, OnlyTheImportedDiablo2PacksAreSoundPacks)
{
	EXPECT_TRUE(IsSoundPackModName("d2sounds"));
	EXPECT_TRUE(IsSoundPackModName("d2r-sounds-classic"));
	EXPECT_TRUE(IsSoundPackModName("d2r-sounds-advanced"));
	EXPECT_FALSE(IsSoundPackModName("d2r-sounds"));
	EXPECT_FALSE(IsSoundPackModName("hf"));
}

/**
 * A chosen sound folder (`--sound-dir`) is where the imported sound packs are read from while there is one. The
 * managed mods folder (`<pref path>/mods/`) is not read for them then, and nothing is copied between the two.
 */
class ChosenSoundFolderTest : public HasLooseLogicAssetsTest {
protected:
	void SetUp() override
	{
		HasLooseLogicAssetsTest::SetUp();
		savedPrefPath_ = paths::PrefPath();
		savedSoundPackDirectory_ = GetSoundPackDirectory();
		paths::SetPrefPath(root_ + "pref" DIRECTORY_SEPARATOR_STR);
		SetSoundPackDirectory("");
	}

	void TearDown() override
	{
		SetSoundPackDirectory(savedSoundPackDirectory_);
		LoadModArchives({});
		paths::SetPrefPath(savedPrefPath_);
		HasLooseLogicAssetsTest::TearDown();
	}

	/** Writes `contents` to `root_ + relativePath`, creating the folders as needed. */
	void WriteFile(const std::string &relativePath, const std::string &contents)
	{
		CreateFile(relativePath);
		std::ofstream(root_ + relativePath, std::ios::binary) << contents;
	}

	std::string savedPrefPath_;
	std::string savedSoundPackDirectory_;
};

TEST_F(ChosenSoundFolderTest, KeepsOneTrailingSeparatorOnTheChosenFolder)
{
	SetSoundPackDirectory("sounds" DIRECTORY_SEPARATOR_STR "my packs");
	EXPECT_EQ(GetSoundPackDirectory(), "sounds" DIRECTORY_SEPARATOR_STR "my packs" DIRECTORY_SEPARATOR_STR);
	SetSoundPackDirectory("sounds" DIRECTORY_SEPARATOR_STR "my packs" DIRECTORY_SEPARATOR_STR);
	EXPECT_EQ(GetSoundPackDirectory(), "sounds" DIRECTORY_SEPARATOR_STR "my packs" DIRECTORY_SEPARATOR_STR);
	SetSoundPackDirectory("");
	EXPECT_TRUE(GetSoundPackDirectory().empty());
}

TEST_F(ChosenSoundFolderTest, WithoutAChosenFolderTheManagedPackIsUsed)
{
	const std::string sep = DIRECTORY_SEPARATOR_STR;
	WriteFile("pref" + sep + "mods" + sep + "d2r-sounds-classic" + sep + "manifest.ini", "[mod]\nname=Managed\n");
	WriteFile("pref" + sep + "mods" + sep + "d2r-sounds-classic" + sep + "sfx" + sep + "misc" + sep + "walk2.wav", "managed");

	LoadModArchives({ { "d2r-sounds-classic" } });
	EXPECT_TRUE(FindAsset("sfx\\misc\\walk2.wav").ok());
	EXPECT_EQ(ReadModManifestByName("d2r-sounds-classic").name, "Managed");
}

TEST_F(ChosenSoundFolderTest, PlaysThePackFromTheChosenFolderNotTheManagedCopy)
{
	const std::string sep = DIRECTORY_SEPARATOR_STR;
	WriteFile("chosen" + sep + "d2r-sounds-classic" + sep + "manifest.ini", "[mod]\nname=Chosen\n");
	WriteFile("chosen" + sep + "d2r-sounds-classic" + sep + "sfx" + sep + "misc" + sep + "walk1.wav", "chosen");
	WriteFile("pref" + sep + "mods" + sep + "d2r-sounds-classic" + sep + "manifest.ini", "[mod]\nname=Managed\n");
	WriteFile("pref" + sep + "mods" + sep + "d2r-sounds-classic" + sep + "sfx" + sep + "misc" + sep + "walk2.wav", "managed");

	SetSoundPackDirectory(root_ + "chosen" + sep);
	LoadModArchives({ { "d2r-sounds-classic" } });
	EXPECT_TRUE(FindAsset("sfx\\misc\\walk1.wav").ok());
	EXPECT_FALSE(FindAsset("sfx\\misc\\walk2.wav").ok());
	EXPECT_EQ(ReadModManifestByName("d2r-sounds-classic").name, "Chosen");
}

TEST_F(ChosenSoundFolderTest, PlaysTheDiablo2PackFromTheChosenFolderNotTheManagedCopy)
{
	const std::string sep = DIRECTORY_SEPARATOR_STR;
	WriteFile("chosen" + sep + "d2sounds" + sep + "manifest.ini", "[mod]\nname=Chosen\n");
	WriteFile("chosen" + sep + "d2sounds" + sep + "sfx" + sep + "misc" + sep + "walk1.wav", "chosen");
	WriteFile("pref" + sep + "mods" + sep + "d2sounds" + sep + "manifest.ini", "[mod]\nname=Managed\n");
	WriteFile("pref" + sep + "mods" + sep + "d2sounds" + sep + "sfx" + sep + "misc" + sep + "walk2.wav", "managed");

	SetSoundPackDirectory(root_ + "chosen" + sep);
	LoadModArchives({ { "d2sounds" } });
	EXPECT_TRUE(FindAsset("sfx\\misc\\walk1.wav").ok());
	EXPECT_FALSE(FindAsset("sfx\\misc\\walk2.wav").ok());
	EXPECT_EQ(ReadModManifestByName("d2sounds").name, "Chosen");
}

TEST_F(ChosenSoundFolderTest, ChosenFolderWithoutThePackDoesNotFallBackToTheManagedCopy)
{
	const std::string sep = DIRECTORY_SEPARATOR_STR;
	WriteFile("pref" + sep + "mods" + sep + "d2r-sounds-classic" + sep + "manifest.ini", "[mod]\nname=Managed\n");
	WriteFile("pref" + sep + "mods" + sep + "d2r-sounds-classic" + sep + "sfx" + sep + "misc" + sep + "walk2.wav", "managed");

	SetSoundPackDirectory(root_ + "missing" + sep);
	LoadModArchives({ { "d2r-sounds-classic" } });
	EXPECT_FALSE(FindAsset("sfx\\misc\\walk2.wav").ok());
	EXPECT_TRUE(ReadModManifestByName("d2r-sounds-classic").name.empty());
}
#endif // !UNPACKED_MPQS

} // namespace
