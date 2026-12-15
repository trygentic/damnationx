#include "engine/assets.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

#ifdef USE_SDL3
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#else
#include <SDL.h>
#endif

#include "appfat.h"
#include "d2sound/d2sound_core.hpp"
#include "game_mode.hpp"
#include "mods/mod_identity.h"
#include "utils/file_util.h"
#include "utils/format.hpp"
#include "utils/log.hpp"
#include "utils/paths.h"
#include "utils/sdl_compat.h"
#include "utils/str_case.hpp"
#include "utils/str_cat.hpp"
#include "utils/str_split.hpp"

#if defined(_WIN32) && !defined(__UWP__) && !defined(DEVILUTIONX_WINDOWS_NO_WCHAR)
#include <find_steam_game.h>
#endif

#ifndef UNPACKED_MPQS
#include "mpq/mpq_sdl_rwops.hpp"
#endif

namespace devilution {

std::vector<std::string> OverridePaths;
std::string HdAssetDirectory;
std::string SoundPackDirectory;
std::atomic<bool> UseDiablo2HeroVoices = false;
std::map<int, MpqArchiveT, std::greater<>> MpqArchives;
bool HasHellfireMpq;
bool IsAssetIntegrityViolated = false;

namespace {

#ifdef UNPACKED_MPQS
char *FindUnpackedMpqFile(char *relativePath)
{
	char *path = nullptr;
	for (const auto &[_, unpackedDir] : MpqArchives) {
		path = relativePath - unpackedDir.size();
		std::memcpy(path, unpackedDir.data(), unpackedDir.size());
		if (FileExists(path)) break;
		path = nullptr;
	}
	return path;
}
#else
bool IsDebugLogging()
{
	return IsLogLevel(LogCategory::Application, SDL_LOG_PRIORITY_DEBUG);
}

SDL_IOStream *OpenOptionalRWops(const std::string &path)
{
	// SDL always logs an error in Debug mode.
	// We check the file presence in Debug mode to avoid this.
	if (IsDebugLogging() && !FileExists(path.c_str()))
		return nullptr;
	return SDL_IOFromFile(path.c_str(), "rb");
};

bool FindMpqFile(std::string_view filename, MpqArchive **archive, uint32_t *hashIndex)
{
	for (auto &[_, mpqArchive] : MpqArchives) {
		uint32_t hash = mpqArchive.FindHash(filename);
		if (hash != UINT32_MAX) {
			*archive = &mpqArchive;
			*hashIndex = hash;
			return true;
		}
	}

	return false;
}

bool HasLogicAssetExtension(std::string_view filename)
{
	if (filename.size() < 4)
		return false;
	// Case-insensitive so that overrides on case-insensitive filesystems are caught.
	const std::string extension = AsciiStrToLower(filename.substr(filename.size() - 4));
	return extension == ".lua" || extension == ".tsv" || extension == ".sol";
}

/**
 * @brief Returns true if a logic-asset request could resolve to a loose file at `relativePath`.
 */
bool IsLoadableLogicAssetPath(std::string relativePath)
{
	// Asset requests use `\` as the separator.
	std::replace(relativePath.begin(), relativePath.end(), DirectorySeparator, '\\');
	AsciiStrToLower(relativePath);

	// Lua modules are requested by module name under `lua\` (see `LoadPackageData`), including
	// mod entry points such as `lua\mods\<name>\init.lua` that have no archive counterpart.
	if (relativePath.starts_with("lua\\") && relativePath.ends_with(".lua"))
		return true;

	// TSV and SOL requests use fixed canonical paths.
	MpqArchive *archive;
	uint32_t hashIndex;
	if (FindMpqFile(relativePath, &archive, &hashIndex))
		return true;

	std::string assetsDirPath = relativePath;
	std::replace(assetsDirPath.begin(), assetsDirPath.end(), '\\', DirectorySeparator);
	return FileExists((paths::AssetsPath() + assetsDirPath).c_str());
}

bool ContainsLogicAssets(const std::string &rootPath, const std::string &relativeDir, unsigned depth)
{
	constexpr unsigned MaxScanDepth = 16;
	if (depth > MaxScanDepth)
		return false;
	const std::string dirPath = rootPath + relativeDir;
	for (const std::string &filename : ListFiles(dirPath.c_str())) {
		if (HasLogicAssetExtension(filename) && IsLoadableLogicAssetPath(relativeDir + filename))
			return true;
	}
	for (const std::string &subdirName : ListDirectories(dirPath.c_str())) {
		if (ContainsLogicAssets(rootPath, StrCat(relativeDir, subdirName, DIRECTORY_SEPARATOR_STR), depth + 1))
			return true;
	}
	return false;
}

#endif

} // namespace

bool HdArtDirectoryHas2dArt(const std::string &directory)
{
	return FileExists(directory + "sprites.txt") || FileExists(directory + "ui.txt");
}

void SetHdAssetDirectory(std::string_view directory)
{
	HdAssetDirectory = directory;
}

const std::string &GetHdAssetDirectory()
{
	return HdAssetDirectory;
}

void SetSoundPackDirectory(std::string_view directory)
{
	SoundPackDirectory = directory;
	if (!SoundPackDirectory.empty() && SoundPackDirectory.back() != '/' && SoundPackDirectory.back() != '\\')
		SoundPackDirectory += DIRECTORY_SEPARATOR_STR;
}

const std::string &GetSoundPackDirectory()
{
	return SoundPackDirectory;
}

bool IsSoundPackModName(std::string_view name)
{
	return name == Diablo2SoundsModName || name == Diablo2ResurrectedClassicSoundsModName || name == Diablo2ResurrectedAdvancedSoundsModName;
}

void SetDiablo2HeroVoices(bool enabled)
{
	UseDiablo2HeroVoices = enabled;
}

bool Diablo2HeroVoices()
{
	return UseDiablo2HeroVoices;
}

bool IsDiablo2HeroVoiceOverride(std::string_view overridePath, std::string_view relativePath)
{
	// A loose mod's override path is `.../mods/<name>/`: its last folder names the mod.
	std::string_view mod = overridePath;
	while (!mod.empty() && (mod.back() == '/' || mod.back() == '\\'))
		mod.remove_suffix(1);
	if (const size_t slash = mod.find_last_of("/\\"); slash != std::string_view::npos)
		mod.remove_prefix(slash + 1);
	if (!IsSoundPackModName(mod))
		return false;
	std::string path = AsciiStrToLower(relativePath);
	std::replace(path.begin(), path.end(), '/', '\\');
	for (const std::string_view voices : { "sfx\\warrior\\", "sfx\\rogue\\", "sfx\\sorceror\\", "sfx\\monk\\" }) {
		if (path.starts_with(voices))
			return true;
	}
	return false;
}

#ifdef UNPACKED_MPQS
AssetRef FindAsset(std::string_view filename)
{
	AssetRef result;
	if (filename.empty() || filename.back() == '\\')
		return result;
	result.path[0] = '\0';

	char pathBuf[AssetRef::PathBufSize];
	char *const pathEnd = pathBuf + AssetRef::PathBufSize;
	char *const relativePath = &pathBuf[AssetRef::PathBufSize - filename.size() - 1];
	*BufCopy(relativePath, filename) = '\0';

#if !defined(_WIN32) && !defined(__DJGPP__)
	std::replace(relativePath, pathEnd, '\\', '/');
#endif
	// Absolute path:
	if (relativePath[0] == '/') {
		if (FileExists(relativePath)) {
			*BufCopy(result.path, std::string_view(relativePath, filename.size())) = '\0';
		}
		return result;
	}

	// Unpacked MPQ file:
	char *const unpackedMpqPath = FindUnpackedMpqFile(relativePath);
	if (unpackedMpqPath != nullptr) {
		*BufCopy(result.path, std::string_view(unpackedMpqPath, pathEnd - unpackedMpqPath)) = '\0';
		return result;
	}

	// The `/assets` directory next to the devilutionx binary.
	const std::string &assetsPathPrefix = paths::AssetsPath();
	char *assetsPath = relativePath - assetsPathPrefix.size();
	std::memcpy(assetsPath, assetsPathPrefix.data(), assetsPathPrefix.size());
	if (FileExists(assetsPath)) {
		*BufCopy(result.path, std::string_view(assetsPath, pathEnd - assetsPath)) = '\0';
	}
	return result;
}
#else
AssetRef FindAsset(std::string_view filename)
{
	AssetRef result;
	if (filename.empty() || filename.back() == '\\')
		return result;

	std::string relativePath { filename };
#ifndef _WIN32
	std::replace(relativePath.begin(), relativePath.end(), '\\', '/');
#endif

	if (relativePath[0] == '/') {
		result.directHandle = SDL_IOFromFile(relativePath.c_str(), "rb");
		if (result.directHandle != nullptr) {
			return result;
		}
	}

	// The desktop WebGPU client's HD art folder (`--hd-dir`): `hd/...` names a file in it.
	if (!HdAssetDirectory.empty() && (relativePath.starts_with("hd/") || relativePath.starts_with("hd\\"))) {
		result.directHandle = OpenOptionalRWops(HdAssetDirectory + relativePath.substr(3));
		if (result.directHandle != nullptr)
			return result;
	}

	// Files in the `PrefPath()` directory can override MPQ contents.
	{
		const bool d2HeroVoices = UseDiablo2HeroVoices;
		for (const auto &overridePath : OverridePaths) {
			if (!d2HeroVoices && IsDiablo2HeroVoiceOverride(overridePath, relativePath))
				continue;
			const std::string path = overridePath + relativePath;
			result.directHandle = OpenOptionalRWops(path);
			if (result.directHandle != nullptr) {
				LogVerbose("Loaded MPQ file override: {}", path);
				result.isOverridden = true;
				return result;
			}
		}
	}

	// Look for the file in all the MPQ archives:
	if (FindMpqFile(filename, &result.archive, &result.hashIndex)) {
		result.filename = filename;
		return result;
	}

	// Load from the `/assets` directory next to the devilutionx binary.
	result.directHandle = OpenOptionalRWops(paths::AssetsPath() + relativePath);
	if (result.directHandle != nullptr)
		return result;

#if (defined(__ANDROID__) && !defined(TERMUX)) || defined(__APPLE__)
	// Fall back to the bundled assets on supported systems.
	// This is handled by SDL when we pass a relative path.
	if (!paths::AssetsPath().empty()) {
		result.directHandle = SDL_IOFromFile(relativePath.c_str(), "rb");
		if (result.directHandle != nullptr)
			return result;
	}
#endif

	return result;
}
#endif

AssetHandle OpenAsset(AssetRef &&ref, bool threadsafe)
{
#ifdef UNPACKED_MPQS
	return AssetHandle { OpenFile(ref.path, "rb") };
#else
	if (ref.archive != nullptr)
		return AssetHandle { SDL_RWops_FromMpqFile(*ref.archive, ref.hashIndex, ref.filename, threadsafe) };
	if (ref.directHandle != nullptr) {
		// Transfer handle ownership:
		auto *handle = ref.directHandle;
		ref.directHandle = nullptr;
		return AssetHandle { handle };
	}
	return AssetHandle { nullptr };
#endif
}

AssetHandle OpenAsset(std::string_view filename, bool threadsafe)
{
	AssetRef ref = FindAsset(filename);
	if (!ref.ok())
		return AssetHandle {};
	return OpenAsset(std::move(ref), threadsafe);
}

AssetHandle OpenAsset(std::string_view filename, size_t &fileSize, bool threadsafe)
{
	AssetRef ref = FindAsset(filename);
	if (!ref.ok())
		return AssetHandle {};
	fileSize = ref.size();
	return OpenAsset(std::move(ref), threadsafe);
}

AssetHandle OpenIntegralAsset(AssetRef &&ref, bool threadsafe)
{
#ifndef UNPACKED_MPQS
	if (ref.isOverridden)
		IsAssetIntegrityViolated = true;
#endif
	return OpenAsset(std::move(ref), threadsafe);
}

AssetHandle OpenIntegralAsset(std::string_view filename, bool threadsafe)
{
	AssetRef ref = FindAsset(filename);
	if (!ref.ok())
		return AssetHandle {};
	return OpenIntegralAsset(std::move(ref), threadsafe);
}

AssetHandle OpenIntegralAsset(std::string_view filename, size_t &fileSize, bool threadsafe)
{
	AssetRef ref = FindAsset(filename);
	if (!ref.ok())
		return AssetHandle {};
	fileSize = ref.size();
	return OpenIntegralAsset(std::move(ref), threadsafe);
}

SDL_IOStream *OpenAssetAsSdlRwOps(std::string_view filename, bool threadsafe)
{
#ifdef UNPACKED_MPQS
	AssetRef ref = FindAsset(filename);
	if (!ref.ok())
		return nullptr;
	return SDL_IOFromFile(ref.path, "rb");
#else
	return OpenAsset(filename, threadsafe).release();
#endif
}

std::expected<AssetData, std::string> LoadAsset(std::string_view path)
{
	AssetRef ref = FindAsset(path);
	if (!ref.ok()) {
		return std::unexpected(StrCat("Asset not found: ", path));
	}

	const size_t size = ref.size();
	std::unique_ptr<char[]> data { new char[size] };

	AssetHandle handle = OpenAsset(std::move(ref));
	if (!handle.ok()) {
		return std::unexpected(StrCat("Failed to open asset: ", path, "\n", handle.error()));
	}

	if (size > 0 && !handle.read(data.get(), size)) {
		return std::unexpected(StrCat("Read failed: ", path, "\n", handle.error()));
	}

	return AssetData { std::move(data), size };
}

std::expected<AssetData, std::string> LoadIntegralAsset(std::string_view path)
{
	AssetRef ref = FindAsset(path);
	if (!ref.ok()) {
		return std::unexpected(StrCat("Asset not found: ", path));
	}

	const size_t size = ref.size();
	std::unique_ptr<char[]> data { new char[size] };

	AssetHandle handle = OpenIntegralAsset(std::move(ref));
	if (!handle.ok()) {
		return std::unexpected(StrCat("Failed to open asset: ", path, "\n", handle.error()));
	}

	if (size > 0 && !handle.read(data.get(), size)) {
		return std::unexpected(StrCat("Read failed: ", path, "\n", handle.error()));
	}

	return AssetData { std::move(data), size };
}

std::string FailedToOpenFileErrorMessage(std::string_view path, std::string_view error)
{
	return FormatRuntime(_("Failed to open file:\n{:s}\n\n{:s}\n\nThe MPQ file(s) might be damaged. Please check the file integrity."), path, error);
}

namespace {
#ifdef UNPACKED_MPQS
std::optional<std::string> FindUnpackedMpqData(std::span<const std::string> paths, std::string_view mpqName)
{
	std::string targetPath;
	for (const std::string &path : paths) {
		targetPath.clear();
		targetPath.reserve(path.size() + mpqName.size() + 1);
		targetPath.append(path).append(mpqName) += DirectorySeparator;
		if (FileExists(targetPath)) {
			LogVerbose("  Found unpacked MPQ directory: {}", targetPath);
			return targetPath;
		}
	}
	return std::nullopt;
}

bool FindMPQ(std::span<const std::string> paths, std::string_view mpqName)
{
	return FindUnpackedMpqData(paths, mpqName).has_value();
}

bool LoadMPQ(std::span<const std::string> paths, std::string_view mpqName, int priority)
{
	std::optional<std::string> mpqPath = FindUnpackedMpqData(paths, mpqName);
	if (!mpqPath.has_value()) {
		LogVerbose("Missing: {}", mpqName);
		return false;
	}
	MpqArchives[priority] = *std::move(mpqPath);
	return true;
}
#else
bool FindMPQ(std::span<const std::string> paths, std::string_view mpqName)
{
	std::string mpqAbsPath;
	for (const auto &path : paths) {
		mpqAbsPath = StrCat(path, mpqName, ".mpq");
		if (FileExists(mpqAbsPath)) {
			LogVerbose("  Found: {} in {}", mpqName, path);
			return true;
		}
	}

	return false;
}

bool LoadMPQ(std::span<const std::string> paths, std::string_view mpqName, int priority, std::string_view ext = ".mpq", std::string *loadedPath = nullptr)
{
	std::string mpqAbsPath;
	bool foundButFailed = false;
	for (const auto &path : paths) {
		mpqAbsPath = StrCat(path, mpqName, ext);
		if (!FileExists(mpqAbsPath))
			continue;
		std::expected<MpqArchive, std::string> archive = MpqArchive::Open(mpqAbsPath.c_str());
		if (!archive.has_value()) {
			foundButFailed = true;
			LogError("Error {}: {}", archive.error(), mpqAbsPath);
			continue;
		}
		LogVerbose("  Found: {} in {}", mpqName, path);
		auto [it, inserted] = MpqArchives.emplace(priority, *std::move(archive));
		if (!inserted) {
			LogError("MPQ with priority {} is already registered, skipping {}", priority, mpqName);
		}
		if (loadedPath != nullptr)
			*loadedPath = mpqAbsPath;
		return true;
	}
	if (!foundButFailed) {
		LogVerbose("Missing: {}", mpqName);
	}

	return false;
}
#endif

std::vector<std::string> GetMPQSearchPaths()
{
	std::vector<std::string> paths;
	paths.push_back(paths::BasePath());
	paths.push_back(paths::PrefPath());
	if (paths[0] == paths[1])
		paths.pop_back();
	paths.push_back(paths::ConfigPath());
	if (paths[0] == paths[1] || (paths.size() == 3 && (paths[0] == paths[2] || paths[1] == paths[2])))
		paths.pop_back();

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__) && !defined(__DJGPP__)
	// `XDG_DATA_HOME` is usually the root path of `paths::PrefPath()`, so we only
	// add `XDG_DATA_DIRS`.
	const char *xdgDataDirs = std::getenv("XDG_DATA_DIRS");
	if (xdgDataDirs != nullptr) {
		for (const std::string_view path : SplitByChar(xdgDataDirs, ':')) {
			std::string fullPath(path);
			if (!path.empty() && path.back() != '/')
				fullPath += '/';
			fullPath.append("diasurgical/devilutionx/");
			paths.push_back(std::move(fullPath));
		}
	} else {
		paths.emplace_back("/usr/local/share/diasurgical/devilutionx/");
		paths.emplace_back("/usr/share/diasurgical/devilutionx/");
	}
#elif defined(TERMUX)
#ifdef CMAKE_INSTALL_PREFIX
	paths.emplace_back(CMAKE_INSTALL_PREFIX "/share/diasurgical/devilutionx/");
#else
	paths.emplace_back("/usr/share/diasurgical/devilutionx/");
#endif
#elif defined(NXDK)
	paths.emplace_back("D:\\");
#elif defined(_WIN32) && !defined(__UWP__) && !defined(DEVILUTIONX_WINDOWS_NO_WCHAR)
	char gogpath[_FSG_PATH_MAX];
	fsg_get_gog_game_path(gogpath, "1412601690");
	if (strlen(gogpath) > 0) {
		paths.emplace_back(std::string(gogpath) + "/");
		paths.emplace_back(std::string(gogpath) + "/hellfire/");
	}
#endif

	if (paths.empty() || !paths.back().empty()) {
		paths.emplace_back(); // PWD
	}

	if (IsLogLevel(LogCategory::Application, SDL_LOG_PRIORITY_VERBOSE)) {
		LogVerbose("Paths:\n    base: {}\n    pref: {}\n  config: {}\n  assets: {}",
		    paths::BasePath(), paths::PrefPath(), paths::ConfigPath(), paths::AssetsPath());

		std::string message;
		for (std::size_t i = 0; i < paths.size(); ++i) {
			message.append(StrCat("\n", LeftPad(i + 1, 6, ' '), ". '", paths[i], "'"));
		}
		LogVerbose("MPQ search paths:{}", message);
	}

	return paths;
}

/**
 * `<parent>hd/` (or `HD/`, for case-sensitive file systems) when it holds an HD art index, or only a 3D pack (the FREE
 * 3D pack installs into `hd/3d/free/` without the HD art).
 */
std::string HdArtDirectoryIn(const std::string &parent)
{
	for (const char *name : { "hd", "HD" }) {
		std::string directory = StrCat(parent, name, DIRECTORY_SEPARATOR_STR);
		if (HdArtDirectoryHas2dArt(directory) || FileExists(StrCat(directory, "3d", DIRECTORY_SEPARATOR_STR, "free", DIRECTORY_SEPARATOR_STR, "manifest.json"))
		    || FileExists(StrCat(directory, "3d", DIRECTORY_SEPARATOR_STR, "hd", DIRECTORY_SEPARATOR_STR, "manifest.json")))
			return directory;
	}
	return {};
}

bool HasMainMpq(const std::string &directory)
{
	for (const char *name : { "DIABDAT.MPQ", "diabdat.mpq", "spawn.mpq" }) {
		if (FileExists(directory + name))
			return true;
	}
	return false;
}

} // namespace

std::string FindHdArtDirectory()
{
	std::vector<std::string> candidates;
	const std::vector<std::string> searchPaths = GetMPQSearchPaths();
	// The folder the game data comes from first, then the other data folders, then the executable's folder.
	for (const std::string &path : searchPaths) {
		if (HasMainMpq(path)) candidates.push_back(path);
	}
	candidates.insert(candidates.end(), searchPaths.begin(), searchPaths.end());
	const std::string &executableDirectory = paths::ExecutableDirectory();
	candidates.push_back(executableDirectory);
#ifdef __APPLE__
	// SDL's base path of a bundle is `<folder>/<name>.app/Contents/Resources/`: also look next to the .app.
	const size_t bundle = executableDirectory.rfind(".app/Contents/");
	if (bundle != std::string::npos) {
		const size_t slash = executableDirectory.rfind('/', bundle);
		if (slash != std::string::npos) candidates.push_back(executableDirectory.substr(0, slash + 1));
	}
#endif
	for (const std::string &candidate : candidates) {
		std::string directory = HdArtDirectoryIn(candidate);
		if (!directory.empty()) return directory;
	}
	return {};
}

void LoadCoreArchives()
{
	auto paths = GetMPQSearchPaths();

#if !(defined(__ANDROID__) && !defined(TERMUX)) && !defined(__APPLE__) && !defined(__3DS__) && !defined(__SWITCH__)
	// Load devilutionx.mpq first to get the font file for error messages
#ifdef __DJGPP__
	LoadMPQ(paths, "devx", DevilutionXMpqPriority);
#else
	LoadMPQ(paths, "devilutionx", DevilutionXMpqPriority);
#endif
#endif
	LoadMPQ(paths, "fonts", FontMpqPriority); // Extra fonts
	HasHellfireMpq = FindMPQ(paths, "hellfire");
}

void LoadLanguageArchive()
{
	MpqArchives.erase(LangMpqPriority);
	const std::string_view code = GetLanguageCode();
	if (code != "en") {
		LoadMPQ(GetMPQSearchPaths(), code, LangMpqPriority);
	}
}

void LoadGameArchives()
{
	const std::vector<std::string> paths = GetMPQSearchPaths();
	bool haveDiabdat = false;
	bool haveSpawn = false;

#ifndef UNPACKED_MPQS
	// DIABDAT.MPQ is uppercase on the original CD and the GOG version.
	haveDiabdat = LoadMPQ(paths, "DIABDAT", MainMpqPriority, ".MPQ");
#endif

	if (!haveDiabdat) {
		haveDiabdat = LoadMPQ(paths, "diabdat", MainMpqPriority);
		if (!haveDiabdat) {
			gbIsSpawn = haveSpawn = LoadMPQ(paths, "spawn", MainMpqPriority);
		}
	}

	if (!HeadlessMode) {
		if (!haveDiabdat && !haveSpawn) {
			LogError("{}", SDL_GetError());
			InsertCDDlg(_("diabdat.mpq or spawn.mpq"));
		}
	}

	if (forceHellfire && !HasHellfireMpq) {
#ifdef UNPACKED_MPQS
		InsertCDDlg("hellfire");
#else
		InsertCDDlg("hellfire.mpq");
#endif
	}

#ifndef UNPACKED_MPQS
	// In unpacked mode, all the hellfire data is in the hellfire directory.
	LoadMPQ(paths, "hfbard", 8110);
	LoadMPQ(paths, "hfbarb", 8120);
#endif
}

void LoadHellfireArchives()
{
	const std::vector<std::string> paths = GetMPQSearchPaths();
	LoadMPQ(paths, "hellfire", 8000);

#ifdef UNPACKED_MPQS
	const std::string &hellfireDataPath = MpqArchives.at(8000);
	const bool hasMonk = FileExists(hellfireDataPath + "plrgfx/monk/mha/mhaas.clx");
	const bool hasMusic = FileExists(hellfireDataPath + "music/dlvlf.wav")
	    || FileExists(hellfireDataPath + "music/dlvlf.mp3");
	const bool hasVoice = FileExists(hellfireDataPath + "sfx/hellfire/cowsut1.wav")
	    || FileExists(hellfireDataPath + "sfx/hellfire/cowsut1.mp3");
#else
	const bool hasMonk = LoadMPQ(paths, "hfmonk", 8100);
	const bool hasMusic = LoadMPQ(paths, "hfmusic", 8200);
	const bool hasVoice = LoadMPQ(paths, "hfvoice", 8500);
#endif

	if (!hasMonk || !hasMusic || !hasVoice)
		DisplayFatalErrorAndExit(_("Some Hellfire MPQs are missing"), _("Not all Hellfire MPQs were found.\nPlease copy all the hf*.mpq files."));
}

void UnloadModArchives()
{
	OverridePaths.clear();

#ifndef UNPACKED_MPQS
	for (auto it = MpqArchives.begin(); it != MpqArchives.end();) {
		if ((it->first >= 8000 && it->first < 9000) || it->first >= 10000) {
			it = MpqArchives.erase(it); // erase returns the next valid iterator
		} else {
			++it;
		}
	}
#endif
}

#ifndef UNPACKED_MPQS
namespace {

std::expected<ModManifest, int32_t> ReadPackedModManifestFrom(MpqArchive &archive)
{
	constexpr std::string_view ManifestName = "manifest.ini";
	if (!archive.HasFile(ManifestName))
		return std::unexpected(0);

	size_t fileSize = 0;
	int32_t error = 0;
	std::unique_ptr<std::byte[]> data = archive.ReadFile(ManifestName, fileSize, error);
	if (data == nullptr)
		return std::unexpected(error);

	return ParseModManifest(std::string_view(reinterpret_cast<const char *>(data.get()), fileSize));
}

std::expected<ModManifest, int32_t> ReadPackedModManifest(std::span<const std::string> paths, std::string_view modname)
{
	const std::string mpqName = StrCat("mods" DIRECTORY_SEPARATOR_STR, modname);
	std::string mpqAbsPath;
	for (const std::string &path : paths) {
		mpqAbsPath = StrCat(path, mpqName, ".mpq");
		if (!FileExists(mpqAbsPath))
			continue;
		std::expected<MpqArchive, std::string> archive = MpqArchive::Open(mpqAbsPath.c_str());
		if (!archive.has_value())
			return std::unexpected(0);
		return ReadPackedModManifestFrom(*archive);
	}
	return std::unexpected(0);
}

// Reads the mod's `manifest.ini` from its own archive (registered at `priority`) and
// attaches the parsed metadata. Deliberately bypasses the override-capable `FindAsset`
// pipeline so the manifest is exactly the one covered by the mod's identifying hash.
void ReadLoadedModManifest(ModIdentifier &mod, int priority)
{
	auto it = MpqArchives.find(priority);
	if (it == MpqArchives.end())
		return;
	MpqArchive &archive = it->second;
	std::expected<ModManifest, int32_t> manifest = ReadPackedModManifestFrom(archive);
	if (manifest.has_value())
		mod.manifest = std::move(*manifest);
	else if (manifest.error() != 0)
		LogError("Failed to read manifest from mod {}: error {}", mod.name, manifest.error());
}

// Reads the `requires` list from a packed mod's manifest without registering the archive, so
// it can inform load ordering before the real load pass assigns priorities. Returns empty if
// the mod has no packed archive, no manifest, or an unreadable one, and for a sound pack while
// a chosen sound folder replaces it (its managed archive is not read at all then).
std::vector<std::string> ReadPackedModRequiredMods(std::span<const std::string> paths, std::string_view modname)
{
	if (!SoundPackDirectory.empty() && IsSoundPackModName(modname))
		return {};
	std::expected<ModManifest, int32_t> manifest = ReadPackedModManifest(paths, modname);
	if (!manifest.has_value())
		return {};
	return std::move(manifest->requiredMods);
}

} // namespace
#endif

ModManifest ReadModManifestByName(std::string_view name)
{
	const std::vector<std::string> searchPaths = GetMPQSearchPaths();
	constexpr std::string_view ManifestName = "manifest.ini";

	// Loose mod directories (also how UNPACKED_MPQS builds ship their mods). A chosen sound folder is the only place
	// a sound pack is read from while there is one.
	const bool chosenSoundPack = !SoundPackDirectory.empty() && IsSoundPackModName(name);
	std::vector<std::string> modDirectories;
	if (chosenSoundPack) {
		modDirectories.push_back(StrCat(SoundPackDirectory, name, DIRECTORY_SEPARATOR_STR));
	} else {
		for (const std::string &path : searchPaths)
			modDirectories.push_back(StrCat(path, "mods" DIRECTORY_SEPARATOR_STR, name, DIRECTORY_SEPARATOR_STR));
	}
	for (const std::string &modDirectory : modDirectories) {
		const std::string manifestPath = StrCat(modDirectory, ManifestName);
		FILE *file = OpenFile(manifestPath.c_str(), "rb");
		if (file == nullptr)
			continue;
		uintmax_t size = 0;
		std::string contents;
		if (GetFileSize(manifestPath.c_str(), &size) && size > 0) {
			contents.resize(static_cast<size_t>(size));
			if (std::fread(contents.data(), 1, contents.size(), file) != contents.size())
				contents.clear();
		}
		std::fclose(file);
		if (!contents.empty())
			return ParseModManifest(contents);
	}

#ifndef UNPACKED_MPQS
	// Packed mod archive (a chosen sound folder replaces it for the sound packs).
	if (!chosenSoundPack) {
		std::expected<ModManifest, int32_t> manifest = ReadPackedModManifest(searchPaths, name);
		if (manifest.has_value())
			return std::move(*manifest);
	}
#endif

	return {};
}

void LoadModArchives(std::span<const std::string_view> modnames)
{
	ClearModIdentifiers();

#ifdef UNPACKED_MPQS
	const std::vector<std::string_view> activeMods(modnames.begin(), modnames.end());
#else
	// Order the active mods so every mod's declared requiredMods load first: a dependency gets a
	// lower priority (loaded earlier, forms the base) and its dependents get higher priorities
	// (loaded later, override it). `requires` is read from each packed mod's manifest in a
	// pre-pass, because the real load below fixes priorities in iteration order.
	const std::vector<std::string> searchPaths = GetMPQSearchPaths();
	std::vector<ModDependency> deps;
	deps.reserve(modnames.size());
	for (const std::string_view modname : modnames)
		deps.push_back(ModDependency { std::string(modname), ReadPackedModRequiredMods(searchPaths, modname) });
	const std::vector<std::string> orderedNames = OrderModsByDependencies(deps);
	const std::vector<std::string_view> activeMods(orderedNames.begin(), orderedNames.end());

	// Tracks, per active mod, whether a loose override directory was found. Such mods carry no
	// identifier (they are gated by the loose-asset integrity check) and are not built-in.
	std::vector<bool> hasLooseOverride(activeMods.size(), false);
#endif

	std::string targetPath;
	for (size_t i = 0; i < activeMods.size(); ++i) {
		const std::string_view modname = activeMods[i];
		// A chosen sound folder replaces the managed and the game's own mods folders for the sound packs.
		const bool chosenSoundPack = !SoundPackDirectory.empty() && IsSoundPackModName(modname);
		targetPath = chosenSoundPack
		    ? StrCat(SoundPackDirectory, modname, DIRECTORY_SEPARATOR_STR)
		    : StrCat(paths::PrefPath(), "mods" DIRECTORY_SEPARATOR_STR, modname, DIRECTORY_SEPARATOR_STR);
		if (DirectoryExists(targetPath)) {
			OverridePaths.emplace_back(targetPath);
#ifndef UNPACKED_MPQS
			hasLooseOverride[i] = true;
#endif
		}
		if (chosenSoundPack)
			continue;
		targetPath = StrCat(paths::BasePath(), "mods" DIRECTORY_SEPARATOR_STR, modname, DIRECTORY_SEPARATOR_STR);
		if (DirectoryExists(targetPath)) {
			OverridePaths.emplace_back(targetPath);
#ifndef UNPACKED_MPQS
			hasLooseOverride[i] = true;
#endif
		}
	}
	OverridePaths.emplace_back(paths::PrefPath());

	int priority = 10000;
	auto paths = GetMPQSearchPaths();
	for (size_t i = 0; i < activeMods.size(); ++i) {
		const std::string_view modname = activeMods[i];
		if (!SoundPackDirectory.empty() && IsSoundPackModName(modname)) {
			// A chosen sound folder replaces the packed sound packs too: their MPQs are not read.
#ifdef UNPACKED_MPQS
			// An unpacked build reads a mod as a folder, so the chosen folder of the pack is registered in its place.
			const std::string chosenDirectory = StrCat(SoundPackDirectory, modname, DIRECTORY_SEPARATOR_STR);
			if (DirectoryExists(chosenDirectory))
				MpqArchives[priority] = chosenDirectory;
#endif
			priority++;
			continue;
		}
		const std::string mpqName = StrCat("mods" DIRECTORY_SEPARATOR_STR, modname);
#ifdef UNPACKED_MPQS
		LoadMPQ(paths, mpqName, priority);
#else
		std::string loadedPath;
		if (LoadMPQ(paths, mpqName, priority, ".mpq", &loadedPath)) {
			// A packed mod: identify it by the hash of its MPQ bytes. A local packed mod
			// deliberately shadows any built-in of the same name, so it is treated as external.
			ModIdentifier &mod = RegisterPackedModIdentifier(modname, loadedPath.c_str());
			ReadLoadedModManifest(mod, priority);
		} else if (!hasLooseOverride[i]) {
			// Neither a packed MPQ nor a loose override directory: this mod resolves purely
			// from core archives (a built-in), so it is provenance-whitelisted.
			RegisterBuiltinModIdentifier(modname);
		}
#endif
		priority++;
	}
}

bool HasLooseLogicAssets()
{
#ifdef UNPACKED_MPQS
	// Unpacked builds do not consult `OverridePaths` and have no override integrity tracking.
	return false;
#else
	for (const std::string &overridePath : OverridePaths) {
		if (ContainsLogicAssets(overridePath, /*relativeDir=*/ {}, /*depth=*/0))
			return true;
	}
	return false;
#endif
}

} // namespace devilution
