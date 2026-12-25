#include "app_plugins.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <kasumi/platform/ksm_host_services.h>

namespace {

using Json = nlohmann::json;

int InstallGta6MenuAssets(const std::filesystem::path& game_root);

constexpr char kInspectCommand[] = "app.xbase.inspectGta6";
constexpr char kLaunchCommand[] = "app.xbase.launchGta6";
constexpr char kLaunchGameCommand[] = "app.xbase.launchGame";
constexpr char kDetectPathsCommand[] = "app.xbase.detectPaths";
constexpr char kDetectGameCommand[] = "app.xbase.detectGame";
constexpr char kReadImageCommand[] = "app.xbase.readImage";
constexpr char kPickFileCommand[] = "app.xbase.pickFile";
constexpr char kPickFolderCommand[] = "app.xbase.pickFolder";
constexpr char kLoadMenuCommand[] = "app.xbase.loadMenu";
constexpr char kToggleMaximizeCommand[] = "app.xbase.toggleMaximize";
constexpr char kListModsCommand[] = "app.xbase.listMods";
constexpr char kSetPluginEnabledCommand[] = "app.xbase.setPluginEnabled";
constexpr char kRevealPathCommand[] = "app.xbase.revealPath";
constexpr char kPickModArchiveCommand[] = "app.xbase.pickModArchive";
constexpr char kPickModFileCommand[] = "app.xbase.pickModFile";
constexpr char kImportModCommand[] = "app.xbase.importMod";
constexpr char kRemoveModCommand[] = "app.xbase.removeMod";
constexpr char kInstallPrereqCommand[] = "app.xbase.installPrerequisites";
constexpr char kScanModSourceCommand[] = "app.xbase.scanModSource";
constexpr char kWriteModManifestCommand[] = "app.xbase.writeModManifest";
constexpr char kPackageModCommand[] = "app.xbase.packageMod";
constexpr char kGameProcessInfoCommand[] = "app.xbase.gameProcessInfo";
constexpr char kTerminateGameCommand[] = "app.xbase.terminateGame";
constexpr char kCollectCrashLogCommand[] = "app.xbase.collectCrashLog";
constexpr char kEnsureDirectoryCommand[] = "app.xbase.ensureDirectory";
constexpr char kReadRuntimeConfigCommand[] = "app.xbase.readRuntimeConfig";
constexpr char kWriteRuntimeConfigCommand[] = "app.xbase.writeRuntimeConfig";
constexpr char kPermission[] = "app.xbase";

std::filesystem::path LauncherDirectory();
std::filesystem::path BuiltinVictoryPath();
std::filesystem::path BuiltinDarnerPath();
std::filesystem::path BuiltinFoxhoundPath();
std::filesystem::path BuiltinMandyScriptPath();
std::filesystem::path BuiltinMandyRuntimePath(
    const std::filesystem::path& script
);
std::filesystem::path BuiltinLarpPath();

enum class LauncherKind {
    Victory,
    Darner,
    Foxhound,
    Mandy,
    Larp,
    Custom
};

std::string LowerAscii(std::string value) {
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        }
    );
    return value;
}

std::wstring LowerWide(std::wstring value) {
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](wchar_t character) {
            return static_cast<wchar_t>(std::towlower(character));
        }
    );
    return value;
}

std::wstring ToWide(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0
    );
    if (size <= 0) {
        throw KSMHostException(
            "INVALID_ARGS",
            "A launch path is not valid UTF-8."
        );
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        size
    );
    return result;
}

std::filesystem::path PathFromString(const std::string& value) {
    return std::filesystem::path(ToWide(value));
}

std::string StringField(const Json& args, const char* name) {
    if (!args.is_object() || !args.contains(name) || !args.at(name).is_string()) {
        throw KSMHostException(
            "INVALID_ARGS",
            std::string(name) + " must be a string."
        );
    }
    const std::string value = args.at(name).get<std::string>();
    if (value.empty()) {
        throw KSMHostException(
            "INVALID_ARGS",
            std::string(name) + " is required."
        );
    }
    return value;
}

std::string OptionalStringField(const Json& args, const char* name) {
    if (!args.is_object() || !args.contains(name) || args.at(name).is_null()) {
        return {};
    }
    if (!args.at(name).is_string()) {
        throw KSMHostException(
            "INVALID_ARGS",
            std::string(name) + " must be a string."
        );
    }
    return args.at(name).get<std::string>();
}

int OptionalIntField(const Json& args, const char* name, int fallback) {
    if (!args.is_object() || !args.contains(name) || args.at(name).is_null()) {
        return fallback;
    }
    if (!args.at(name).is_number_integer()) {
        throw KSMHostException(
            "INVALID_ARGS",
            std::string(name) + " must be an integer."
        );
    }
    return args.at(name).get<int>();
}

bool OptionalBoolField(const Json& args, const char* name, bool fallback) {
    if (!args.is_object() || !args.contains(name) || args.at(name).is_null()) {
        return fallback;
    }
    if (!args.at(name).is_boolean()) {
        throw KSMHostException(
            "INVALID_ARGS",
            std::string(name) + " must be a boolean."
        );
    }
    return args.at(name).get<bool>();
}

bool IsVictoryExecutable(const std::filesystem::path& path) {
    return LowerWide(path.filename().wstring()) == L"victory.exe";
}

bool IsDarnerExecutable(const std::filesystem::path& path) {
    const std::wstring name = LowerWide(path.filename().wstring());
    return name == L"darner.exe" ||
        (name.rfind(L"darner_", 0) == 0 &&
         LowerWide(path.extension().wstring()) == L".exe");
}

bool IsLauncherExecutable(const std::filesystem::path& path) {
    return LowerWide(path.extension().wstring()) == L".exe";
}

bool IsFoxhoundExecutable(const std::filesystem::path& path) {
    return LowerWide(path.filename().wstring()) == L"foxhound.exe";
}

bool IsMandyScript(const std::filesystem::path& path) {
    return LowerWide(path.extension().wstring()) == L".ps1";
}

bool IsLarpExecutable(const std::filesystem::path& path) {
    return LowerWide(path.filename().wstring()) == L"larp.exe";
}

const char* LauncherKindValue(LauncherKind kind) {
    switch (kind) {
    case LauncherKind::Darner:
        return "darner";
    case LauncherKind::Foxhound:
        return "foxhound";
    case LauncherKind::Mandy:
        return "mandy";
    case LauncherKind::Larp:
        return "larp";
    case LauncherKind::Custom:
        return "custom";
    default:
        return "victory";
    }
}

bool IsGta6Executable(const std::filesystem::path& path) {
    return LowerWide(path.filename().wstring()) == L"game_scarlett_master.exe";
}

struct LauncherSelection {
    std::filesystem::path path;
    bool builtin = true;
    LauncherKind kind = LauncherKind::Victory;
};

LauncherSelection ResolveVictory(const Json& args) {
    const std::string source = LowerAscii(
        OptionalStringField(args, "victorySource")
    );
    const std::string custom = OptionalStringField(args, "victoryPath");
    const bool use_custom =
        source == "custom" || (source.empty() && !custom.empty());
    if (use_custom) {
        return LauncherSelection{
            PathFromString(custom), false, LauncherKind::Custom
        };
    }
    if (source == "darner") {
        return LauncherSelection{
            BuiltinDarnerPath(), true, LauncherKind::Darner
        };
    }
    if (source == "foxhound") {
        return LauncherSelection{
            BuiltinFoxhoundPath(), true, LauncherKind::Foxhound
        };
    }
    if (source == "mandy") {
        return LauncherSelection{
            BuiltinMandyScriptPath(), true, LauncherKind::Mandy
        };
    }
    if (source == "larp") {
        return LauncherSelection{
            BuiltinLarpPath(), true, LauncherKind::Larp
        };
    }
    return LauncherSelection{
        BuiltinVictoryPath(), true, LauncherKind::Victory
    };
}

bool IsExistingDirectory(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

bool IsExistingFile(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
}

bool FoxhoundBundleValid(const std::filesystem::path& foxhound) {
    if (!IsExistingFile(foxhound) || !IsFoxhoundExecutable(foxhound)) {
        return false;
    }
    const auto directory = foxhound.parent_path();
    return IsExistingFile(directory / L"victory.exe") &&
        IsExistingFile(directory / L"D3D12" / L"D3D12Core.dll");
}

void EnsureDirectory(const std::filesystem::path& path) {
    std::error_code error;
    if (std::filesystem::is_directory(path, error)) {
        return;
    }
    std::filesystem::create_directories(path, error);
    if (error || !std::filesystem::is_directory(path, error)) {
        throw KSMHostException(
            "IO_ERROR",
            "Could not create the launch directory: " + path.string()
        );
    }
}

std::filesystem::path ResolveWorkingDirectory(
    const Json& args,
    const LauncherSelection& selection,
    const std::filesystem::path& game
) {
    if (selection.builtin) {
        if (selection.kind == LauncherKind::Larp) {
            // larp's launch.ps1 runs with the working directory at the package
            // root (parent of bin), where options.ini/game-dir.txt/logs live.
            const auto exe_dir = selection.path.parent_path();
            if (LowerWide(exe_dir.filename().wstring()) == L"bin") {
                return exe_dir.parent_path();
            }
            return exe_dir;
        }
        return selection.path.parent_path();
    }
    const auto custom = PathFromString(
        OptionalStringField(args, "workingDirectory")
    );
    if (!custom.empty()) {
        return custom;
    }
    if (!selection.path.empty()) {
        return selection.path.parent_path();
    }
    return game.parent_path();
}

std::filesystem::path ResolveDataDirectory(
    const Json& args,
    const std::filesystem::path& game
) {
    const auto default_directory = [&]() {
        if (!game.empty()) {
            return game.parent_path() / L"data";
        }
        return std::filesystem::path(L"data");
    };

    const std::string value = OptionalStringField(args, "dataDirectory");
    if (value.empty()) {
        return default_directory();
    }
    auto directory = PathFromString(value);
    if (directory.empty()) {
        return default_directory();
    }

    const std::wstring name = LowerWide(directory.filename().wstring());
    if (name != L"data") {
        const auto nested = directory / L"data";
        if (IsExistingDirectory(nested)) {
            directory = nested;
        }
    }

    std::error_code error;
    const auto absolute = std::filesystem::absolute(directory, error);
    if (!error) {
        return absolute;
    }
    return directory;
}

std::filesystem::path ResolveCacheDirectory(
    const Json& args,
    const std::filesystem::path& game
) {
    const auto default_directory = [&]() {
        if (!game.empty()) {
            return game.parent_path() / L"cache";
        }
        return std::filesystem::path(L"cache");
    };

    const std::string value = OptionalStringField(args, "cacheDirectory");
    if (value.empty()) {
        return default_directory();
    }

    auto directory = PathFromString(value);
    if (directory.empty()) {
        return default_directory();
    }

    const std::wstring name = LowerWide(directory.filename().wstring());
    if (name != L"cache") {
        const auto nested = directory / L"cache";
        if (IsExistingDirectory(nested)) {
            directory = nested;
        }
    }

    std::error_code error;
    const auto absolute = std::filesystem::absolute(directory, error);
    if (!error) {
        return absolute;
    }
    return directory;
}

std::filesystem::path LocalAppDataDirectory() {
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(
        L"LOCALAPPDATA",
        buffer,
        static_cast<DWORD>(std::size(buffer))
    );
    if (length == 0 || length >= std::size(buffer)) {
        return {};
    }
    return std::filesystem::path(buffer);
}

std::filesystem::path PowerShellPath() {
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(
        L"SystemRoot",
        buffer,
        static_cast<DWORD>(std::size(buffer))
    );
    if (length > 0 && length < std::size(buffer)) {
        const auto powershell = std::filesystem::path(buffer) /
            L"System32" / L"WindowsPowerShell" / L"v1.0" / L"powershell.exe";
        if (IsExistingFile(powershell)) {
            return powershell;
        }
    }
    return std::filesystem::path(L"powershell.exe");
}

void PrepareVictoryMenuSettings() {
    const auto local = LocalAppDataDirectory();
    if (local.empty()) {
        return;
    }

    const auto settings = local / L"victory" / L"victory-settings.txt";
    if (!IsExistingFile(settings)) {
        return;
    }

    const auto backup = local / L"victory" /
        L"victory-settings.txt.last-f1";
    std::error_code copy_error;
    std::filesystem::copy_file(
        settings,
        backup,
        std::filesystem::copy_options::overwrite_existing,
        copy_error
    );
    std::error_code remove_error;
    std::filesystem::remove(settings, remove_error);
}

std::filesystem::path DefaultStreamlineDirectory() {
    const auto local = LocalAppDataDirectory();
    if (local.empty()) {
        return {};
    }
    return local / L"victory" / L"nvidia-sdk" / L"Streamline" / L"bin" / L"x64";
}

std::filesystem::path DefaultFidelityFxDirectory() {
    const auto local = LocalAppDataDirectory();
    if (local.empty()) {
        return {};
    }
    return local / L"victory" / L"amd-fidelityfx";
}

struct WideCaseInsensitiveLess {
    bool operator()(
        const std::wstring& left,
        const std::wstring& right
    ) const {
        return _wcsicmp(left.c_str(), right.c_str()) < 0;
    }
};

using Environment = std::map<std::wstring, std::wstring, WideCaseInsensitiveLess>;

Environment CurrentEnvironment() {
    Environment environment;
    LPWCH block = GetEnvironmentStringsW();
    if (!block) {
        return environment;
    }
    for (LPWCH entry = block; *entry != L'\0';) {
        const std::wstring value(entry);
        entry += value.size() + 1;
        if (value.empty() || value[0] == L'=') {
            continue;
        }
        const auto separator = value.find(L'=');
        if (separator == std::wstring::npos) {
            continue;
        }
        environment[value.substr(0, separator)] =
            value.substr(separator + 1);
    }
    FreeEnvironmentStringsW(block);
    return environment;
}

void SetEnvironmentValue(
    Environment& environment,
    const wchar_t* name,
    const std::filesystem::path& value
) {
    if (!value.empty()) {
        environment[name] = value.wstring();
    }
}

std::vector<wchar_t> EnvironmentBlock(const Environment& environment) {
    std::vector<wchar_t> block;
    for (const auto& [name, value] : environment) {
        block.insert(block.end(), name.begin(), name.end());
        block.push_back(L'=');
        block.insert(block.end(), value.begin(), value.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

std::wstring QuoteArgument(const std::wstring& argument) {
    if (argument.empty()) {
        return L"\"\"";
    }
    if (argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return argument;
    }

    std::wstring quoted;
    quoted.push_back(L'"');
    std::size_t backslashes = 0;
    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashes;
            continue;
        }
        if (character == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            backslashes = 0;
            continue;
        }
        quoted.append(backslashes, L'\\');
        backslashes = 0;
        quoted.push_back(character);
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

std::wstring BuildCommandLine(
    const std::filesystem::path& executable,
    const std::vector<std::wstring>& arguments
) {
    std::wstring command_line = QuoteArgument(executable.wstring());
    for (const auto& argument : arguments) {
        command_line.push_back(L' ');
        command_line += QuoteArgument(argument);
    }
    return command_line;
}

std::string WindowsErrorMessage(DWORD error) {
    return std::system_category().message(static_cast<int>(error));
}

bool IsExecutablePath(const std::filesystem::path& path) {
    return LowerWide(path.extension().wstring()) == L".exe";
}

std::vector<unsigned char> ReadBinaryFile(
    const std::filesystem::path& path,
    std::size_t max_bytes
) {
    HANDLE handle = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr
    );
    if (handle == INVALID_HANDLE_VALUE) {
        throw KSMHostException(
            "IO_ERROR",
            "读取文件失败：" + path.string()
        );
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0) {
        CloseHandle(handle);
        throw KSMHostException("IO_ERROR", "无法读取文件大小。");
    }
    if (static_cast<std::uint64_t>(size.QuadPart) > max_bytes) {
        CloseHandle(handle);
        throw KSMHostException(
            "RESOURCE_LIMIT",
            "图片文件过大，请选择 8 MB 以内的图片。"
        );
    }

    std::vector<unsigned char> content(
        static_cast<std::size_t>(size.QuadPart)
    );
    std::size_t offset = 0;
    while (offset < content.size()) {
        DWORD read = 0;
        const DWORD chunk = static_cast<DWORD>(
            std::min<std::size_t>(content.size() - offset, 1 << 20)
        );
        if (!ReadFile(handle, content.data() + offset, chunk, &read, nullptr)) {
            CloseHandle(handle);
            throw KSMHostException("IO_ERROR", "读取图片文件失败。");
        }
        if (read == 0) {
            break;
        }
        offset += read;
    }
    CloseHandle(handle);
    content.resize(offset);
    return content;
}

std::string Base64Encode(const std::vector<unsigned char>& data) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    encoded.reserve(((data.size() + 2) / 3) * 4);
    for (std::size_t index = 0; index < data.size(); index += 3) {
        const std::uint32_t first = data[index];
        const std::uint32_t second =
            index + 1 < data.size() ? data[index + 1] : 0;
        const std::uint32_t third =
            index + 2 < data.size() ? data[index + 2] : 0;
        const std::uint32_t combined =
            (first << 16) | (second << 8) | third;
        encoded.push_back(kAlphabet[(combined >> 18) & 0x3F]);
        encoded.push_back(kAlphabet[(combined >> 12) & 0x3F]);
        encoded.push_back(
            index + 1 < data.size()
                ? kAlphabet[(combined >> 6) & 0x3F]
                : '='
        );
        encoded.push_back(
            index + 2 < data.size()
                ? kAlphabet[combined & 0x3F]
                : '='
        );
    }
    return encoded;
}

std::string ToUtf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr
    );
    if (size <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        size,
        nullptr,
        nullptr
    );
    return result;
}

std::string ImageMimeType(const std::filesystem::path& path) {
    const std::wstring extension = LowerWide(path.extension().wstring());
    if (extension == L".png") {
        return "image/png";
    }
    if (extension == L".jpg" || extension == L".jpeg") {
        return "image/jpeg";
    }
    if (extension == L".webp") {
        return "image/webp";
    }
    if (extension == L".gif") {
        return "image/gif";
    }
    return {};
}

std::string FriendlyGameName(
    const std::filesystem::path& directory,
    const std::filesystem::path& executable
) {
    const std::wstring executable_name =
        LowerWide(executable.filename().wstring());
    if (executable_name == L"game_scarlett_master.exe") {
        return "GTA6";
    }
    if (executable_name == L"gta3.exe") {
        return "GTA III";
    }
    if (
        executable_name == L"gtavc.exe" ||
        executable_name == L"gta-vc.exe" ||
        executable_name == L"gta_vc.exe"
    ) {
        return "GTA Vice City";
    }
    if (
        executable_name == L"gtasa.exe" ||
        executable_name == L"gta-sa.exe" ||
        executable_name == L"gta_sa.exe"
    ) {
        return "GTA San Andreas";
    }
    if (
        executable_name == L"gta4.exe" ||
        executable_name == L"gtaiv.exe" ||
        executable_name == L"eflc.exe"
    ) {
        return "GTA IV";
    }
    if (executable_name == L"gta5_enhanced.exe") {
        return "GTA V Enhanced";
    }
    if (executable_name == L"gta5.exe") {
        return "GTA V";
    }
    if (executable_name == L"gta-lcs.exe" || executable_name == L"gtalcs.exe") {
        return "GTA Liberty City Stories";
    }
    const std::wstring folder = directory.filename().wstring();
    if (!folder.empty()) {
        return ToUtf8(folder);
    }
    return ToUtf8(executable.stem().wstring());
}

std::string GameTypeForExecutable(const std::wstring& executable_name) {
    if (executable_name == L"game_scarlett_master.exe") {
        return "gtavi_pc_for_xbox";
    }
    if (executable_name == L"gta3.exe") {
        return "gtaiii";
    }
    if (
        executable_name == L"gtavc.exe" ||
        executable_name == L"gta-vc.exe" ||
        executable_name == L"gta_vc.exe"
    ) {
        return "gtavc";
    }
    if (
        executable_name == L"gtasa.exe" ||
        executable_name == L"gta-sa.exe" ||
        executable_name == L"gta_sa.exe"
    ) {
        return "gtasa";
    }
    if (
        executable_name == L"gta4.exe" ||
        executable_name == L"gtaiv.exe" ||
        executable_name == L"eflc.exe"
    ) {
        return "gtaiv";
    }
    if (executable_name == L"gta5_enhanced.exe" || executable_name == L"gta5.exe") {
        return "gtav";
    }
    if (executable_name == L"gta-lcs.exe" || executable_name == L"gtalcs.exe") {
        return "gtalcs";
    }
    return "custom";
}

int ExecutablePriority(const std::wstring& executable_name) {
    if (executable_name == L"game_scarlett_master.exe") {
        return 100;
    }
    if (executable_name == L"gta3.exe") {
        return 90;
    }
    if (
        executable_name == L"gtavc.exe" ||
        executable_name == L"gta-vc.exe" ||
        executable_name == L"gta_vc.exe"
    ) {
        return 90;
    }
    if (
        executable_name == L"gtasa.exe" ||
        executable_name == L"gta-sa.exe" ||
        executable_name == L"gta_sa.exe"
    ) {
        return 90;
    }
    if (
        executable_name == L"gta4.exe" ||
        executable_name == L"gtaiv.exe" ||
        executable_name == L"eflc.exe"
    ) {
        return 90;
    }
    if (executable_name == L"gta5_enhanced.exe" || executable_name == L"gta5.exe") {
        return 90;
    }
    if (executable_name == L"gta-lcs.exe" || executable_name == L"gtalcs.exe") {
        return 85;
    }
    return 0;
}

Json InspectGame(const Json& args) {
    const auto game = PathFromString(StringField(args, "gamePath"));
    const std::string working_value =
        OptionalStringField(args, "workingDirectory");
    const auto working = working_value.empty()
        ? game.parent_path()
        : PathFromString(working_value);

    const bool game_exists = IsExistingFile(game);
    const bool working_exists = IsExistingDirectory(working);
    const bool executable_valid = IsExecutablePath(game);

    Json missing = Json::array();
    if (!game_exists) {
        missing.push_back("game executable");
    }
    if (!working_exists) {
        missing.push_back("working directory");
    }
    if (!executable_valid) {
        missing.push_back("executable filename");
    }

    return Json{
        {"ready", missing.empty()},
        {"victoryExists", false},
        {"gameExists", game_exists},
        {"workingDirectoryExists", working_exists},
        {"executableNameValid", executable_valid},
        {"gameNameValid", true},
        {"missing", std::move(missing)}
    };
}

std::vector<std::wstring> SplitArguments(const std::string& value) {
    std::vector<std::wstring> arguments;
    if (value.find_first_not_of(" \t\r\n") == std::string::npos) {
        return arguments;
    }
    const std::wstring command_line = L"\"xbase\" " + ToWide(value);
    int count = 0;
    LPWSTR* parsed = CommandLineToArgvW(command_line.c_str(), &count);
    if (!parsed) {
        throw KSMHostException(
            "INVALID_ARGS",
            "无法解析启动参数，请检查引号是否配对。"
        );
    }
    for (int index = 1; index < count; ++index) {
        arguments.emplace_back(parsed[index]);
    }
    LocalFree(parsed);
    return arguments;
}

Json LaunchGame(const Json& args) {
    const auto game = PathFromString(StringField(args, "gamePath"));
    if (!game.is_absolute()) {
        throw KSMHostException(
            "INVALID_ARGS",
            "游戏主程序必须使用绝对路径。"
        );
    }
    if (!IsExistingFile(game) || !IsExecutablePath(game)) {
        throw KSMHostException(
            "NOT_FOUND",
            "未找到可执行的游戏主程序。"
        );
    }

    const std::string working_value =
        OptionalStringField(args, "workingDirectory");
    const auto working = working_value.empty()
        ? game.parent_path()
        : PathFromString(working_value);
    if (!IsExistingDirectory(working)) {
        throw KSMHostException(
            "NOT_FOUND",
            "游戏工作目录不存在。"
        );
    }

    const std::string argument_value =
        OptionalStringField(args, "arguments");
    const std::vector<std::wstring> arguments =
        SplitArguments(argument_value);
    std::wstring command_line = BuildCommandLine(game, arguments);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNORMAL;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        game.wstring().c_str(),
        command_line.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_UNICODE_ENVIRONMENT,
        nullptr,
        working.wstring().c_str(),
        &startup,
        &process
    );
    if (!created) {
        throw KSMHostException(
            "IO_ERROR",
            "CreateProcessW failed: " +
                WindowsErrorMessage(GetLastError())
        );
    }

    const std::uint32_t pid = process.dwProcessId;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return Json{{"launched", true}, {"pid", pid}};
}

Json DetectGame(const Json& args) {
    const auto directory = PathFromString(
        StringField(args, "directory")
    );
    if (!IsExistingDirectory(directory)) {
        throw KSMHostException(
            "NOT_FOUND",
            "所选游戏目录不存在。"
        );
    }

    std::vector<std::filesystem::path> executables;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(
        directory,
        std::filesystem::directory_options::skip_permission_denied,
        error
    );
    if (error) {
        throw KSMHostException(
            "IO_ERROR",
            "无法读取游戏目录：" + error.message()
        );
    }
    std::size_t visited = 0;
    for (; iterator != std::filesystem::recursive_directory_iterator();
         iterator.increment(error)) {
        if (++visited > 6000) {
            break;
        }
        if (error) {
            error.clear();
            continue;
        }
        const auto path = iterator->path();
        std::error_code status_error;
        if (std::filesystem::is_directory(path, status_error)) {
            if (iterator.depth() >= 3) {
                iterator.disable_recursion_pending();
                continue;
            }
            const std::wstring folder = LowerWide(path.filename().wstring());
            if (
                folder == L"node_modules" ||
                folder == L".git" ||
                folder == L"redist" ||
                folder == L"_commonredist" ||
                folder == L"directx" ||
                folder == L"vcredist" ||
                folder == L"xbase" ||
                folder == L"backup"
            ) {
                iterator.disable_recursion_pending();
            }
            continue;
        }
        if (!std::filesystem::is_regular_file(path, status_error)) {
            continue;
        }
        if (!IsExecutablePath(path)) {
            continue;
        }
        const std::wstring name = LowerWide(path.filename().wstring());
        if (
            name == L"unins000.exe" ||
            name == L"uninstall.exe" ||
            name == L"setup.exe" ||
            name == L"vc_redist.x64.exe" ||
            name == L"vc_redist.x86.exe" ||
            name == L"dxsetup.exe"
        ) {
            continue;
        }
        executables.push_back(path);
    }
    if (executables.empty()) {
        throw KSMHostException(
            "NOT_FOUND",
            "该目录中没有找到 .exe 主程序。"
        );
    }

    std::sort(
        executables.begin(),
        executables.end(),
        [](const std::filesystem::path& left,
           const std::filesystem::path& right) {
            const int left_priority =
                ExecutablePriority(LowerWide(left.filename().wstring()));
            const int right_priority =
                ExecutablePriority(LowerWide(right.filename().wstring()));
            if (left_priority != right_priority) {
                return left_priority > right_priority;
            }
            std::error_code left_error;
            std::error_code right_error;
            const auto left_size =
                std::filesystem::file_size(left, left_error);
            const auto right_size =
                std::filesystem::file_size(right, right_error);
            if (left_error || right_error) {
                return left.wstring() < right.wstring();
            }
            return left_size > right_size;
        }
    );

    const auto selected = executables.front();
    Json candidates = Json::array();
    for (const auto& executable : executables) {
        candidates.push_back(ToUtf8(executable.wstring()));
    }
    const std::wstring selected_name =
        LowerWide(selected.filename().wstring());
    return Json{
        {"path", ToUtf8(directory.wstring())},
        {"executable", ToUtf8(selected.wstring())},
        {"executables", std::move(candidates)},
        {"name", FriendlyGameName(directory, selected)},
        {"workingDirectory", ToUtf8(directory.wstring())},
        {"suggestedType", GameTypeForExecutable(selected_name)},
        {"suggestedKind",
         selected_name == L"game_scarlett_master.exe"
             ? "gta6"
             : "custom"}
    };
}

Json ReadImageData(const Json& args) {
    const auto path = PathFromString(StringField(args, "path"));
    const std::string mime = ImageMimeType(path);
    if (mime.empty()) {
        throw KSMHostException(
            "INVALID_ARGS",
            "仅支持 PNG、JPEG、WebP 或 GIF 图片。"
        );
    }
    if (!IsExistingFile(path)) {
        throw KSMHostException("NOT_FOUND", "图片文件不存在。");
    }
    const auto data = ReadBinaryFile(path, 8 * 1024 * 1024);
    return Json{
        {"dataUrl", "data:" + mime + ";base64," + Base64Encode(data)}
    };
}

Json InspectGta6(const Json& args) {
    const auto game = PathFromString(StringField(args, "gamePath"));
    const auto selection = ResolveVictory(args);
    const auto victory = selection.path;
    const auto working = ResolveWorkingDirectory(args, selection, game);
    const auto data = ResolveDataDirectory(args, game);
    const auto cache = ResolveCacheDirectory(args, game);

    const bool victory_exists = IsExistingFile(victory);
    const bool game_exists = IsExistingFile(game);
    const bool working_exists = IsExistingDirectory(working);
    const bool data_is_file = IsExistingFile(data);
    const bool cache_is_file = IsExistingFile(cache);
    bool launcher_valid = false;
    switch (selection.kind) {
    case LauncherKind::Darner:
        launcher_valid = victory_exists && IsDarnerExecutable(victory);
        break;
    case LauncherKind::Foxhound:
        launcher_valid = victory_exists && FoxhoundBundleValid(victory);
        break;
    case LauncherKind::Mandy:
        launcher_valid =
            victory_exists &&
            IsMandyScript(victory) &&
            IsExistingFile(BuiltinMandyRuntimePath(victory));
        break;
    case LauncherKind::Larp:
        launcher_valid = victory_exists && IsLarpExecutable(victory);
        break;
    case LauncherKind::Custom:
        launcher_valid = victory_exists && IsLauncherExecutable(victory);
        break;
    default:
        launcher_valid = victory_exists && IsVictoryExecutable(victory);
        break;
    }
    const bool game_name_valid = IsGta6Executable(game);

    Json missing = Json::array();
    if (!victory_exists) {
        missing.push_back(
            selection.kind == LauncherKind::Darner
                ? "builtin darner.exe"
                : selection.kind == LauncherKind::Foxhound
                    ? "builtin Foxhound.exe"
                    : selection.kind == LauncherKind::Mandy
                        ? "mandy launcher script"
                        : selection.kind == LauncherKind::Larp
                            ? "builtin larp.exe"
                            : selection.builtin
                                ? "builtin victory.exe"
                                : "launcher executable"
        );
    }
    if (
        selection.kind == LauncherKind::Mandy &&
        victory_exists &&
        !IsExistingFile(BuiltinMandyRuntimePath(victory))
    ) {
        missing.push_back("mandy runtime leonida.exe");
    }
    if (!game_exists) {
        missing.push_back("game_scarlett_master.exe");
    }
    if (!working_exists) {
        missing.push_back("working directory");
    }
    if (data_is_file) {
        missing.push_back("data directory");
    }
    if (cache_is_file) {
        missing.push_back("cache directory");
    }
    if (!launcher_valid) {
        missing.push_back(
            selection.kind == LauncherKind::Darner
                ? "darner.exe filename"
                : selection.kind == LauncherKind::Foxhound
                    ? "Foxhound.exe filename"
                    : selection.kind == LauncherKind::Mandy
                        ? "mandy launcher script filename"
                        : selection.kind == LauncherKind::Larp
                            ? "larp.exe filename"
                            : selection.kind == LauncherKind::Custom
                                ? "launcher executable filename"
                                : "builtin victory.exe filename"
        );
    }
    if (!game_name_valid) {
        missing.push_back("game_scarlett_master.exe filename");
    }

    return Json{
        {"ready", missing.empty()},
        {"victoryExists", victory_exists},
        {"gameExists", game_exists},
        {"workingDirectoryExists", working_exists},
        {"executableNameValid", launcher_valid},
        {"gameNameValid", game_name_valid},
        {"victoryPath", victory.empty() ? "" : ToUtf8(victory.wstring())},
        {"workingDirectory",
         working.empty() ? "" : ToUtf8(working.wstring())},
        {"dataDirectory",
         data.empty() ? "" : ToUtf8(data.wstring())},
        {"dataDirectoryExists", IsExistingDirectory(data)},
        {"cacheDirectory",
         cache.empty() ? "" : ToUtf8(cache.wstring())},
        {"cacheDirectoryExists", IsExistingDirectory(cache)},
        {"builtinVictory", selection.builtin},
        {"launcherKind", LauncherKindValue(selection.kind)},
        {"missing", std::move(missing)}
    };
}

Json DetectPaths(const Json& args) {
    const auto root = PathFromString(StringField(args, "directory"));
    if (!IsExistingDirectory(root)) {
        throw KSMHostException(
            "NOT_FOUND",
            "所选目录不存在。"
        );
    }

    std::filesystem::path game;
    std::size_t visited = 0;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(
        root,
        std::filesystem::directory_options::skip_permission_denied,
        error
    );
    const std::filesystem::recursive_directory_iterator end;
    while (iterator != end) {
        if (error) {
            error.clear();
            iterator.increment(error);
            continue;
        }
        if (iterator.depth() >= 5) {
            iterator.disable_recursion_pending();
        }
        ++visited;

        const auto path = iterator->path();
        std::error_code status_error;
        if (std::filesystem::is_regular_file(path, status_error)) {
            const std::wstring name = LowerWide(path.filename().wstring());
            if (name == L"game_scarlett_master.exe") {
                game = path;
                break;
            }
        }

        if (visited >= 20000) {
            break;
        }
        iterator.increment(error);
    }

    const auto working = game.empty()
        ? std::filesystem::path()
        : game.parent_path();

    Json missing = Json::array();
    if (game.empty()) {
        missing.push_back("game_scarlett_master.exe");
    }

    return Json{
        {"found", missing.empty()},
        {"root", ToUtf8(root.wstring())},
        {"gamePath", game.empty() ? "" : ToUtf8(game.wstring())},
        {"workingDirectory",
         working.empty() ? "" : ToUtf8(working.wstring())},
        {"missing", std::move(missing)}
    };
}

Json LaunchGta6(const Json& args) {
    const auto game = PathFromString(StringField(args, "gamePath"));
    const auto selection = ResolveVictory(args);
    const auto victory = selection.path;
    const auto working = ResolveWorkingDirectory(args, selection, game);
    const auto data = ResolveDataDirectory(args, game);
    const auto cache = ResolveCacheDirectory(args, game);

    bool launcher_valid = false;
    switch (selection.kind) {
    case LauncherKind::Darner:
        launcher_valid =
            IsExistingFile(victory) && IsDarnerExecutable(victory);
        break;
    case LauncherKind::Foxhound:
        launcher_valid =
            FoxhoundBundleValid(victory);
        break;
    case LauncherKind::Mandy:
        launcher_valid =
            IsExistingFile(victory) &&
            IsMandyScript(victory) &&
            IsExistingFile(BuiltinMandyRuntimePath(victory));
        break;
    case LauncherKind::Larp:
        launcher_valid =
            IsExistingFile(victory) && IsLarpExecutable(victory);
        break;
    case LauncherKind::Custom:
        launcher_valid =
            IsExistingFile(victory) && IsLauncherExecutable(victory);
        break;
    default:
        launcher_valid =
            IsExistingFile(victory) && IsVictoryExecutable(victory);
        break;
    }
    if (!launcher_valid) {
        throw KSMHostException(
            "NOT_FOUND",
            selection.kind == LauncherKind::Darner
                ? "启动器 runtime\\GTAVI_Launcher 中缺少内置的 darner 启动器。"
                : selection.kind == LauncherKind::Foxhound
                    ? "启动器 runtime\\GTAVI_Launcher 中缺少 Foxhound 启动器。"
                    : selection.kind == LauncherKind::Mandy
                        ? "启动器 runtime\\GTAVI_Launcher\\mandy 中缺少终端启动脚本或 leonida.exe。"
                        : selection.kind == LauncherKind::Larp
                            ? "启动器 runtime\\GTAVI_Launcher\\larp\\bin 中缺少 larp.exe。"
                            : selection.kind == LauncherKind::Custom
                                ? "自定义启动器不存在或不是 .exe 文件。"
                                : "启动器 runtime\\GTAVI_Launcher 中缺少内置的 victory.exe。"
        );
    }
    if (!IsExistingFile(game) || !IsGta6Executable(game)) {
        throw KSMHostException(
            "NOT_FOUND",
            "所选目录中没有找到 game_scarlett_master.exe。"
        );
    }
    if (!IsExistingDirectory(working)) {
        throw KSMHostException(
            "NOT_FOUND",
            "游戏工作目录不存在。"
        );
    }

    InstallGta6MenuAssets(game.parent_path());

    const std::string profile_value = OptionalStringField(args, "profile");
    const std::string profile = LowerAscii(
        profile_value.empty() ? "fsr" : profile_value
    );
    if (profile != "fsr" && profile != "dlss") {
        throw KSMHostException(
            "INVALID_ARGS",
            "profile must be fsr or dlss."
        );
    }

    const std::string dlss_value = OptionalStringField(args, "dlssMode");
    const std::string dlss_mode = LowerAscii(
        dlss_value.empty() ? "balanced" : dlss_value
    );
    static const std::vector<std::string> dlss_modes = {
        "off", "dlaa", "quality", "balanced", "performance"
    };
    if (
        std::find(dlss_modes.begin(), dlss_modes.end(), dlss_mode) ==
        dlss_modes.end()
    ) {
        throw KSMHostException(
            "INVALID_ARGS",
            "dlssMode must be off, dlaa, quality, balanced, or performance."
        );
    }

    const int frame_gen = OptionalIntField(args, "frameGen", 2);
    if (profile == "fsr" && frame_gen != 2) {
        throw KSMHostException(
            "INVALID_ARGS",
            "FSR frame generation supports 2x only."
        );
    }
    if (profile == "dlss" && (frame_gen < 2 || frame_gen > 6)) {
        throw KSMHostException(
            "INVALID_ARGS",
            "DLSS frame generation supports 2x through 6x."
        );
    }

    EnsureDirectory(cache);
    EnsureDirectory(data);

    Environment environment = CurrentEnvironment();
    // XBase 的 WebView 与菜单资源查找在注入进程内以 VICTORY_GAME_DIR 作为游戏根
    // 回退（见 VIWebView::LoadRuntime 与 Menu::ResolvePageDirectory）。darner / mandy /
    // larp 等“进程内加载游戏镜像”的启动器，其进程模块目录是加载器自身目录而非游戏根，
    // 这里统一注入，避免去 <loader>\XBase 找 WebView2Loader64.dll 与菜单页面而失败。
    SetEnvironmentValue(environment, L"VICTORY_GAME_DIR", game.parent_path());
    if (selection.kind == LauncherKind::Darner) {
        SetEnvironmentValue(
            environment,
            L"DARNER_GAME_DIR",
            game.parent_path()
        );
        SetEnvironmentValue(environment, L"DARNER_CACHE_DIR", cache);
        SetEnvironmentValue(environment, L"DARNER_DATA_DIR", data);
    } else if (selection.kind == LauncherKind::Mandy) {
        // Mandy/D3D12 uses its own pipeline and shader cache format; pointing it at
        // Victory's cache makes the D3D12 pipeline cache "not fit its pipelines" and
        // crash right after the loading screen. Keep dedicated cache-2/data folders.
        const auto mandy_cache = data / L"cache-2";
        const auto mandy_data = data / L"data";
        EnsureDirectory(mandy_cache);
        EnsureDirectory(mandy_data);
        SetEnvironmentValue(
            environment,
            L"LEONIDA_GAME_DIR",
            game.parent_path()
        );
        SetEnvironmentValue(environment, L"LEONIDA_CACHE_DIR", mandy_cache);
        SetEnvironmentValue(environment, L"LEONIDA_DATA_DIR", mandy_data);
    } else if (selection.kind == LauncherKind::Larp) {
        // larp is the Rust reimplementation with its own cache/data layout.
        // Keep dedicated folders so it never reuses VIctory's D3D12 pipeline
        // cache, which would mismatch its pipeline format and crash.
        const auto larp_cache = data / L"larp" / L"cache";
        const auto larp_data = data / L"larp" / L"data";
        EnsureDirectory(larp_cache);
        EnsureDirectory(larp_data);
        SetEnvironmentValue(
            environment,
            L"LARP_GAME_DIR",
            game.parent_path()
        );
        SetEnvironmentValue(environment, L"LARP_CACHE_DIR", larp_cache);
        SetEnvironmentValue(environment, L"LARP_DATA_DIR", larp_data);
        const auto larp_bin = victory.parent_path();
        const auto larp_dlss = larp_bin / L"dlss";
        const auto larp_fsr = larp_bin / L"fsr";
        if (IsExistingDirectory(larp_dlss)) {
            SetEnvironmentValue(environment, L"LARP_DLSS_PATH", larp_dlss);
        }
        if (IsExistingDirectory(larp_fsr)) {
            SetEnvironmentValue(environment, L"LARP_FSR_PATH", larp_fsr);
        }
    } else {
        SetEnvironmentValue(
            environment,
            L"VICTORY_GAME_DIR",
            game.parent_path()
        );
        SetEnvironmentValue(environment, L"VICTORY_CACHE_DIR", cache);
        SetEnvironmentValue(environment, L"VICTORY_DATA_DIR", data);
        if (
            selection.kind == LauncherKind::Victory ||
            selection.kind == LauncherKind::Custom
        ) {
            auto streamline = DefaultStreamlineDirectory();
            auto fidelityfx = DefaultFidelityFxDirectory();
            SetEnvironmentValue(
                environment,
                L"VICTORY_STREAMLINE_DIR",
                streamline
            );
            SetEnvironmentValue(
                environment,
                L"VICTORY_FIDELITYFX_DIR",
                fidelityfx
            );
            environment[L"VICTORY_LOG"] = L"warn";
        }
    }

    const bool series_s = OptionalBoolField(args, "seriesS", true);
    std::filesystem::path executable = victory;
    std::vector<std::wstring> arguments;
    if (selection.kind == LauncherKind::Mandy) {
        executable = PowerShellPath();
        arguments = {
            L"-NoProfile",
            L"-ExecutionPolicy",
            L"Bypass",
            L"-File",
            victory.wstring(),
            L"-Game",
            game.parent_path().wstring(),
            L"-NoSmoothMotion"
        };
        arguments.push_back(series_s ? L"-SeriesS" : L"-SeriesX");
        if (profile == "fsr") {
            arguments.push_back(L"-FsrFrameGen");
        } else {
            if (dlss_mode == "off") {
                arguments.push_back(L"-NoDlss");
            } else {
                // play-d3d12's -Dlss accepts quality/balanced/performance/ultra;
                // DLAA is mapped to quality so the switch stays valid.
                const std::wstring mandy_mode =
                    dlss_mode == "dlaa" ? L"quality" : ToWide(dlss_mode);
                arguments.push_back(L"-Dlss");
                arguments.push_back(mandy_mode);
                arguments.push_back(L"-FrameGen");
                arguments.push_back(std::to_wstring(frame_gen));
            }
        }
    } else if (selection.kind == LauncherKind::Larp) {
        arguments = {
            L"run",
            game.wstring(),
            L"--execute",
            L"--console",
            series_s ? L"series-s" : L"series-x",
            L"--",
            L"-skipToIIS"
        };
    } else if (selection.kind != LauncherKind::Foxhound) {
        arguments = {
            L"play",
            game.wstring(),
            L"--dlss",
            ToWide(dlss_mode),
            L"--fg-type",
            ToWide(profile),
            L"--framegen",
            std::to_wstring(frame_gen)
        };
        if (series_s) {
            arguments.push_back(L"--series-s");
        }
    }

    if (selection.kind == LauncherKind::Victory) {
        PrepareVictoryMenuSettings();
    }

    std::wstring command_line = BuildCommandLine(executable, arguments);
    auto environment_block = EnvironmentBlock(environment);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNORMAL;
    PROCESS_INFORMATION process{};

    const BOOL created = CreateProcessW(
        executable.wstring().c_str(),
        command_line.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_UNICODE_ENVIRONMENT,
        environment_block.data(),
        working.wstring().c_str(),
        &startup,
        &process
    );
    if (!created) {
        const DWORD error = GetLastError();
        throw KSMHostException(
            "IO_ERROR",
            "CreateProcessW failed: " + WindowsErrorMessage(error)
        );
    }

    const std::uint32_t pid = process.dwProcessId;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return Json{{"launched", true}, {"pid", pid}};
}

bool ProcessAlive(DWORD pid) {
    if (pid == 0) {
        return false;
    }
    HANDLE process = OpenProcess(
        SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        pid
    );
    if (!process) {
        return false;
    }
    DWORD exit_code = 0;
    const bool alive =
        GetExitCodeProcess(process, &exit_code) && exit_code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
}

std::filesystem::path ProcessImagePath(DWORD pid) {
    HANDLE process = OpenProcess(
        PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        pid
    );
    if (!process) {
        return {};
    }
    wchar_t buffer[32768]{};
    DWORD size = static_cast<DWORD>(std::size(buffer));
    const BOOL ok = QueryFullProcessImageNameW(process, 0, buffer, &size);
    CloseHandle(process);
    if (!ok || size == 0) {
        return {};
    }
    return std::filesystem::path(std::wstring(buffer, size));
}

bool SamePath(
    const std::filesystem::path& left,
    const std::filesystem::path& right
) {
    std::error_code left_error;
    std::error_code right_error;
    const auto left_normalized =
        std::filesystem::weakly_canonical(left, left_error);
    const auto right_normalized =
        std::filesystem::weakly_canonical(right, right_error);
    const auto& left_value = left_error ? left : left_normalized;
    const auto& right_value = right_error ? right : right_normalized;
    return _wcsicmp(left_value.c_str(), right_value.c_str()) == 0;
}

void AddSearchDirectory(
    std::vector<std::filesystem::path>& directories,
    const std::filesystem::path& directory
) {
    if (directory.empty() || !IsExistingDirectory(directory)) {
        return;
    }
    std::error_code error;
    const auto normalized = std::filesystem::weakly_canonical(
        directory,
        error
    );
    const auto& value = error ? directory : normalized;
    for (const auto& existing : directories) {
        if (_wcsicmp(existing.c_str(), value.c_str()) == 0) {
            return;
        }
    }
    directories.push_back(value);
}

std::filesystem::path LauncherDirectory() {
    wchar_t buffer[32768]{};
    const DWORD length = GetModuleFileNameW(
        nullptr,
        buffer,
        static_cast<DWORD>(std::size(buffer))
    );
    if (length == 0 || length >= std::size(buffer)) {
        return {};
    }
    return std::filesystem::path(std::wstring(buffer, length)).parent_path();
}

std::filesystem::path LauncherRuntimeDirectory() {
    const auto directory = LauncherDirectory();
    if (directory.empty()) {
        return {};
    }
    return directory / L"runtime";
}

std::filesystem::path LauncherGta6RuntimeDirectory() {
    const auto runtime = LauncherRuntimeDirectory();
    if (runtime.empty()) {
        return {};
    }
    return runtime / L"GTAVI_Launcher";
}

// 启动器内置的 GTA6 game-side XBase 载荷根目录：与游戏根目录下的 XBase 完全
// 对应，包含 Library（WebView2 加载器）与 Mods（XMenuVI.dll + XMenu 资源）。
std::filesystem::path LauncherMenuRuntimeDirectory() {
    const auto runtime = LauncherRuntimeDirectory();
    if (runtime.empty()) {
        return {};
    }
    return runtime / L"XBase";
}

// game-side 布局中 XMenuVI.dll 位于 XBase\Mods。
std::filesystem::path LauncherMenuBinaryDirectory() {
    const auto runtime = LauncherMenuRuntimeDirectory();
    if (runtime.empty()) {
        return {};
    }
    return runtime / L"Mods";
}

std::filesystem::path LauncherMenuDirectory() {
    const auto directory = LauncherDirectory();
    if (directory.empty()) {
        return {};
    }
    return directory / L"XBase" / L"Mods" / L"XMenu";
}

// GTA6 的 XMenu React 构建资源位于 runtime\XBase\Mods\XMenu，与 XMenuVI.dll
// 同在 game-side 的 XBase 载荷内。优先读取新布局；旧的 runtime\XMenu 与启动器
// 自身的 XBase\Mods\XMenu 作为兼容回退。
std::filesystem::path LauncherMenuResourceDirectory() {
    const auto runtime_root = LauncherMenuRuntimeDirectory();
    if (!runtime_root.empty()) {
        const auto runtime_menu = runtime_root / L"Mods" / L"XMenu";
        if (IsExistingFile(runtime_menu / L"ui.html")) {
            return runtime_menu;
        }
    }
    const auto runtime = LauncherRuntimeDirectory();
    if (!runtime.empty()) {
        const auto legacy_runtime_menu = runtime / L"XMenu";
        if (IsExistingFile(legacy_runtime_menu / L"ui.html")) {
            return legacy_runtime_menu;
        }
    }
    const auto legacy = LauncherMenuDirectory();
    if (!legacy.empty() && IsExistingFile(legacy / L"ui.html")) {
        return legacy;
    }
    return runtime_root.empty()
        ? std::filesystem::path{}
        : runtime_root / L"Mods" / L"XMenu";
}

// 将 source 目录树镜像到 destination，返回复制的文件数。
// include_binaries 为 true 时连 .dll/.exe 一起同步。
int CopyMenuTree(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    bool include_binaries
) {
    int copied = 0;
    std::error_code iterator_error;
    std::filesystem::recursive_directory_iterator iterator(
        source,
        std::filesystem::directory_options::skip_permission_denied,
        iterator_error
    );
    const std::filesystem::recursive_directory_iterator end;
    while (!iterator_error && iterator != end) {
        const auto relative = std::filesystem::relative(
            iterator->path(),
            source,
            iterator_error
        );
        if (iterator_error) {
            break;
        }
        const auto target = destination / relative;
        std::error_code status_error;
        if (iterator->is_directory(status_error)) {
            EnsureDirectory(target);
        } else if (iterator->is_regular_file(status_error)) {
            if (!include_binaries) {
                const auto extension =
                    LowerWide(iterator->path().extension().wstring());
                if (extension == L".dll" || extension == L".exe") {
                    iterator.increment(iterator_error);
                    continue;
                }
            }
            EnsureDirectory(target.parent_path());
            std::error_code copy_error;
            std::filesystem::copy_file(
                iterator->path(),
                target,
                std::filesystem::copy_options::overwrite_existing,
                copy_error
            );
            if (copy_error) {
                throw KSMHostException(
                    "IO_ERROR",
                    "无法更新 GTA6 XMenu 资源：" +
                        ToUtf8(target.wstring()) + " (" +
                        copy_error.message() + ")"
                );
            }
            ++copied;
        }
        iterator.increment(iterator_error);
    }
    if (iterator_error) {
        throw KSMHostException(
            "IO_ERROR",
            "无法读取启动器内置的 GTA6 XMenu 资源："
            + ToUtf8(source.wstring())
        );
    }
    return copied;
}

int InstallGta6MenuAssets(const std::filesystem::path& game_root) {
    if (game_root.empty() || !IsExistingDirectory(game_root)) {
        return 0;
    }

    // 新布局：runtime\XBase 是 game-side 的完整 XBase 载荷
    // （Library\WebView2Loader64.dll + Mods\XMenuVI.dll + Mods\XMenu\React），
    // 启动时整体镜像到游戏根目录的 XBase，保证 DLL、WebView2 加载器与菜单页面
    // 始终来自同一版本，避免游戏根目录残留旧的 XMenuVI.dll 被优先注入。
    const auto payload = LauncherMenuRuntimeDirectory();
    if (!payload.empty() && IsExistingDirectory(payload)) {
        const auto destination = game_root / L"XBase";
        if (SamePath(payload, destination)) {
            return 0;
        }
        EnsureDirectory(destination);
        return CopyMenuTree(payload, destination, true);
    }

    // 兼容旧布局：仅把 React 资源同步到 XBase\Mods\XMenu，跳过二进制。
    const auto source = LauncherMenuResourceDirectory();
    if (source.empty() || !IsExistingFile(source / L"ui.html")) {
        return 0;
    }
    const auto destination = game_root / L"XBase" / L"Mods" / L"XMenu";
    if (SamePath(source, destination)) {
        return 0;
    }
    EnsureDirectory(destination);
    return CopyMenuTree(source, destination, false);
}

std::filesystem::path BuiltinVictoryPath() {
    for (const auto& directory : {
             LauncherGta6RuntimeDirectory(),
             LauncherRuntimeDirectory()}) {
        if (directory.empty()) {
            continue;
        }
        const auto candidate = directory / L"victory.exe";
        if (IsExistingFile(candidate)) {
            return candidate;
        }
    }
    const auto launcher = LauncherDirectory();
    if (launcher.empty()) {
        return {};
    }
    return launcher / L"victory.exe";
}

std::filesystem::path BuiltinDarnerPath() {
    for (const auto& directory : {
             LauncherGta6RuntimeDirectory(),
             LauncherRuntimeDirectory()}) {
        if (directory.empty() || !IsExistingDirectory(directory)) {
            continue;
        }
        const auto exact = directory / L"darner.exe";
        if (IsExistingFile(exact)) {
            return exact;
        }
        std::filesystem::path newest;
        std::error_code error;
        std::filesystem::directory_iterator iterator(
            directory,
            std::filesystem::directory_options::skip_permission_denied,
            error
        );
        const std::filesystem::directory_iterator end;
        while (!error && iterator != end) {
            std::error_code status_error;
            if (iterator->is_regular_file(status_error) &&
                IsDarnerExecutable(iterator->path()) &&
                (newest.empty() ||
                 LowerWide(iterator->path().filename().wstring()) >
                     LowerWide(newest.filename().wstring()))) {
                newest = iterator->path();
            }
            iterator.increment(error);
        }
        if (!newest.empty()) {
            return newest;
        }
    }
    return {};
}

std::filesystem::path BuiltinFoxhoundPath() {
    for (const auto& directory : {
             LauncherGta6RuntimeDirectory(),
             LauncherRuntimeDirectory()}) {
        if (directory.empty() || !IsExistingDirectory(directory)) {
            continue;
        }
        const auto exact = directory / L"Foxhound.exe";
        if (IsExistingFile(exact)) {
            return exact;
        }
        std::filesystem::path newest_directory;
        std::error_code error;
        std::filesystem::directory_iterator iterator(
            directory,
            std::filesystem::directory_options::skip_permission_denied,
            error
        );
        const std::filesystem::directory_iterator end;
        while (!error && iterator != end) {
            std::error_code status_error;
            const std::wstring name =
                LowerWide(iterator->path().filename().wstring());
            if (iterator->is_directory(status_error) &&
                (name == L"foxhound" || name.rfind(L"foxhound-", 0) == 0) &&
                (newest_directory.empty() || name >
                    LowerWide(newest_directory.filename().wstring()))) {
                newest_directory = iterator->path();
            }
            iterator.increment(error);
        }
        if (!newest_directory.empty()) {
            const auto candidate = newest_directory / L"Foxhound.exe";
            if (IsExistingFile(candidate)) {
                return candidate;
            }
        }
    }
    return {};
}

std::filesystem::path BuiltinLarpPath() {
    for (const auto& directory : {
             LauncherGta6RuntimeDirectory(),
             LauncherRuntimeDirectory()}) {
        if (directory.empty() || !IsExistingDirectory(directory)) {
            continue;
        }
        for (const auto& candidate : {
                 directory / L"larp" / L"bin" / L"larp.exe",
                 directory / L"larp" / L"larp.exe",
                 directory / L"bin" / L"larp.exe",
                 directory / L"larp.exe"}) {
            if (IsExistingFile(candidate)) {
                return candidate;
            }
        }
    }
    return {};
}

std::filesystem::path BuiltinMandyScriptPath() {
    for (const auto& directory : {
             LauncherGta6RuntimeDirectory(),
             LauncherRuntimeDirectory()}) {
        if (directory.empty()) {
            continue;
        }
        const auto candidate =
            directory / L"mandy" / L"scripts" / L"play-d3d12.ps1";
        if (IsExistingFile(candidate)) {
            return candidate;
        }
    }
    return {};
}

std::filesystem::path BuiltinMandyRuntimePath(
    const std::filesystem::path& script
) {
    if (script.empty()) {
        return {};
    }
    const auto mandy = script.parent_path().parent_path();
    return mandy / L"d3d12" / L"target" / L"diag" / L"leonida.exe";
}

std::vector<std::filesystem::path> MenuSearchDirectories(const Json& args) {
    std::vector<std::filesystem::path> directories;
    // 启动器内置的 XMenuVI.dll 优先（runtime\XBase\Mods），确保注入的是与
    // 菜单资源同版本的内置 DLL，而不是游戏根目录残留的旧副本。
    AddSearchDirectory(directories, LauncherMenuBinaryDirectory());

    const auto add = [&](const char* name, bool parent) {
        const std::string value = OptionalStringField(args, name);
        if (value.empty()) {
            return;
        }
        const auto path = PathFromString(value);
        const auto root = parent ? path.parent_path() : path;
        // game-side 布局：XMenuVI.dll 位于 <root>\XBase\Mods，先于根目录查找，
        // 兼容根目录残留的旧版 XMenuVI.dll。
        AddSearchDirectory(directories, root / L"XBase" / L"Mods");
        AddSearchDirectory(directories, root);
    };
    add("gamePath", true);
    add("victoryPath", true);
    add("workingDirectory", false);

    AddSearchDirectory(directories, LauncherMenuRuntimeDirectory());
    AddSearchDirectory(directories, LauncherGta6RuntimeDirectory());
    AddSearchDirectory(directories, LauncherRuntimeDirectory());
    AddSearchDirectory(directories, LauncherDirectory());

    std::error_code error;
    const auto current = std::filesystem::current_path(error);
    if (!error) {
        AddSearchDirectory(directories, current);
    }
    return directories;
}

std::filesystem::path ResolveMenuGameRoot(const Json& args) {
    const std::string game_value = OptionalStringField(args, "gamePath");
    if (!game_value.empty()) {
        return PathFromString(game_value).parent_path();
    }
    const std::string working_value =
        OptionalStringField(args, "workingDirectory");
    if (!working_value.empty()) {
        return PathFromString(working_value);
    }
    return {};
}

std::filesystem::path ResolveMenuFile(
    const Json& args,
    const char* field,
    const wchar_t* filename,
    const wchar_t* missing_message,
    const std::vector<std::filesystem::path>& directories
) {
    const std::string explicit_value = OptionalStringField(args, field);
    if (!explicit_value.empty()) {
        const auto explicit_path = PathFromString(explicit_value);
        if (!IsExistingFile(explicit_path)) {
            throw KSMHostException(
                "NOT_FOUND",
                std::string(field) + " does not exist: " + explicit_value
            );
        }
        return explicit_path;
    }

    for (const auto& directory : directories) {
        const auto candidate = directory / filename;
        if (IsExistingFile(candidate)) {
            return candidate;
        }
    }
    throw KSMHostException("NOT_FOUND", ToUtf8(missing_message));
}

struct GameWindowCandidate {
    DWORD pid = 0;
    std::filesystem::path image;
    std::wstring title;
    std::int64_t area = 0;
    bool victory = false;
    bool path_match = false;
    bool title_match = false;
};

struct GameWindowSearch {
    DWORD preferred_pid = 0;
    const std::vector<std::filesystem::path>* directories = nullptr;
    std::vector<GameWindowCandidate>* candidates = nullptr;
};

bool ContainsWideText(
    const std::wstring& text,
    const std::wstring& needle
) {
    return LowerWide(text).find(LowerWide(needle)) != std::wstring::npos;
}

BOOL CALLBACK EnumGameWindows(HWND window, LPARAM parameter) {
    auto* search = reinterpret_cast<GameWindowSearch*>(parameter);
    if (!IsWindowVisible(window) || IsIconic(window)) {
        return TRUE;
    }

    wchar_t title[512]{};
    const int title_length = GetWindowTextW(
        window,
        title,
        static_cast<int>(std::size(title))
    );
    if (title_length <= 0) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) {
        return TRUE;
    }

    RECT bounds{};
    if (!GetWindowRect(window, &bounds)) {
        return TRUE;
    }
    const std::int64_t area =
        static_cast<std::int64_t>(bounds.right - bounds.left) *
        static_cast<std::int64_t>(bounds.bottom - bounds.top);
    if (area <= 0) {
        return TRUE;
    }

    const auto image = ProcessImagePath(pid);
    if (image.empty()) {
        return TRUE;
    }
    const std::wstring name = LowerWide(image.filename().wstring());
    const bool victory =
        name == L"victory.exe" ||
        name == L"leonida.exe" ||
        name == L"larp.exe" ||
        name.rfind(L"darner", 0) == 0;
    if (!victory && name != L"game_scarlett_master.exe") {
        return TRUE;
    }

    const std::wstring title_text(title, title_length);
    bool path_match = false;
    if (search->directories) {
        for (const auto& directory : *search->directories) {
            if (SamePath(image.parent_path(), directory)) {
                path_match = true;
                break;
            }
        }
    }
    const bool title_match =
        ContainsWideText(title_text, L"Grand Theft Auto") ||
        ContainsWideText(title_text, L"GTA") ||
        ContainsWideText(title_text, L"Vice") ||
        ContainsWideText(title_text, L"Leonida");

    search->candidates->push_back({
        pid,
        image,
        title_text,
        area,
        victory,
        path_match,
        title_match
    });
    return TRUE;
}

bool BetterGameWindow(
    const GameWindowCandidate& left,
    const GameWindowCandidate& right,
    DWORD preferred_pid
) {
    const bool left_preferred = left.pid == preferred_pid;
    const bool right_preferred = right.pid == preferred_pid;
    if (left_preferred != right_preferred) {
        return left_preferred;
    }
    if (left.victory != right.victory) {
        return left.victory;
    }
    if (left.path_match != right.path_match) {
        return left.path_match;
    }
    if (left.area != right.area) {
        return left.area > right.area;
    }
    if (left.title_match != right.title_match) {
        return left.title_match;
    }
    return left.pid < right.pid;
}

std::optional<GameWindowCandidate> FindBestGameWindow(
    DWORD preferred_pid,
    const std::vector<std::filesystem::path>& directories
) {
    std::vector<GameWindowCandidate> candidates;
    GameWindowSearch search{preferred_pid, &directories, &candidates};
    EnumWindows(
        &EnumGameWindows,
        reinterpret_cast<LPARAM>(&search)
    );
    if (candidates.empty()) {
        return std::nullopt;
    }
    auto best = candidates.front();
    for (std::size_t index = 1; index < candidates.size(); ++index) {
        if (BetterGameWindow(candidates[index], best, preferred_pid)) {
            best = candidates[index];
        }
    }
    return best;
}

DWORD ResolveGamePid(
    std::optional<DWORD> preferred,
    const std::vector<std::filesystem::path>& directories,
    bool& discovered
) {
    constexpr ULONGLONG kDiscoveryTimeoutMs = 15000;
    const ULONGLONG deadline = GetTickCount64() + kDiscoveryTimeoutMs;
    bool preferred_alive = preferred && ProcessAlive(*preferred);

    for (;;) {
        const auto candidate = FindBestGameWindow(
            preferred.value_or(0),
            directories
        );
        if (candidate) {
            discovered = !preferred || candidate->pid != *preferred;
            return candidate->pid;
        }

        if (preferred && preferred_alive && GetTickCount64() >= deadline) {
            discovered = false;
            return *preferred;
        }
        if (GetTickCount64() >= deadline) {
            break;
        }
        Sleep(500);
        if (preferred) {
            preferred_alive = ProcessAlive(*preferred);
        }
    }

    throw KSMHostException(
        "NO_GAME_PROCESS",
        ToUtf8(
            L"未找到正在运行的 GTA6 进程。请先启动游戏并进入主界面后再加载修改器。"
        )
    );
}

constexpr wchar_t kMenuClass[] = L"XMenuVI.MenuWindow";

bool IsX64Executable(const std::filesystem::path& path) {
    HANDLE file = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    IMAGE_DOS_HEADER dos{};
    DWORD read = 0;
    bool ok =
        ReadFile(file, &dos, sizeof(dos), &read, nullptr) &&
        read == sizeof(dos) &&
        dos.e_magic == IMAGE_DOS_SIGNATURE;
    if (ok) {
        SetFilePointer(file, dos.e_lfanew, nullptr, FILE_BEGIN);
        IMAGE_NT_HEADERS64 nt{};
        ok =
            ReadFile(file, &nt, sizeof(nt), &read, nullptr) &&
            read >= sizeof(DWORD) &&
            nt.Signature == IMAGE_NT_SIGNATURE &&
            nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    }
    CloseHandle(file);
    return ok;
}

HWND FindMenuWindow(DWORD pid) {
    struct Search {
        DWORD pid;
        HWND window;
    } search{pid, nullptr};
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL {
            auto* search = reinterpret_cast<Search*>(parameter);
            DWORD owner = 0;
            GetWindowThreadProcessId(window, &owner);
            if (owner != search->pid) {
                return TRUE;
            }
            wchar_t class_name[128]{};
            GetClassNameW(window, class_name, 128);
            if (wcscmp(class_name, kMenuClass) == 0) {
                search->window = window;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search)
    );
    return search.window;
}

HWND FindLargestProcessWindow(DWORD pid) {
    struct Search {
        DWORD pid;
        HWND window;
        std::int64_t area;
    } search{pid, nullptr, 0};
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL {
            auto* search = reinterpret_cast<Search*>(parameter);
            DWORD owner = 0;
            GetWindowThreadProcessId(window, &owner);
            if (owner != search->pid || !IsWindowVisible(window)) {
                return TRUE;
            }
            wchar_t class_name[128]{};
            GetClassNameW(window, class_name, 128);
            if (wcscmp(class_name, kMenuClass) == 0) {
                return TRUE;
            }
            RECT bounds{};
            if (!GetWindowRect(window, &bounds)) {
                return TRUE;
            }
            const std::int64_t area =
                static_cast<std::int64_t>(bounds.right - bounds.left) *
                static_cast<std::int64_t>(bounds.bottom - bounds.top);
            if (area > search->area) {
                search->area = area;
                search->window = window;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search)
    );
    return search.window;
}

enum class MenuStartup : LONG {
    Starting = 0,
    Ready = 1,
    InvalidWindow = 2,
    GraphicsError = 3,
    NativeUnavailable = 4,
};

struct MenuSession {
    ULONG_PTR gameWindow = 0;
    volatile LONG startup = static_cast<LONG>(MenuStartup::Starting);
    volatile LONG menuVisible = 0;
    volatile LONG nativeReady = 0;
    volatile LONG nativeHandlers = 0;
    wchar_t profile[64]{};
    wchar_t message[192]{};
};

std::wstring MenuMappingName(DWORD pid) {
    return L"Local\\XMenuVI.v1." + std::to_wstring(pid) + L".state";
}

bool InjectMenuDll(
    DWORD pid,
    const std::filesystem::path& dll,
    std::string& output
) {
    HANDLE process = OpenProcess(
        PROCESS_CREATE_THREAD |
            PROCESS_QUERY_LIMITED_INFORMATION |
            PROCESS_VM_OPERATION |
            PROCESS_VM_WRITE,
        FALSE,
        pid
    );
    if (!process) {
        output = "OpenProcess failed: " + WindowsErrorMessage(GetLastError());
        return false;
    }

    const SIZE_T bytes = (dll.wstring().size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(
        process,
        nullptr,
        bytes,
        MEM_COMMIT | MEM_RESERVE,
        PAGE_READWRITE
    );
    if (!remote) {
        output =
            "VirtualAllocEx failed: " + WindowsErrorMessage(GetLastError());
        CloseHandle(process);
        return false;
    }

    const std::wstring dll_path = dll.wstring();
    bool ok =
        WriteProcessMemory(
            process,
            remote,
            dll_path.c_str(),
            bytes,
            nullptr
        ) != FALSE;
    if (!ok) {
        output =
            "WriteProcessMemory failed: " +
            WindowsErrorMessage(GetLastError());
    }

    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    const auto load_library = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(kernel, "LoadLibraryW")
    );
    HANDLE thread = ok
        ? CreateRemoteThread(
            process,
            nullptr,
            0,
            load_library,
            remote,
            0,
            nullptr
        )
        : nullptr;
    if (!thread) {
        output =
            "CreateRemoteThread failed: " +
            WindowsErrorMessage(GetLastError());
        ok = false;
    } else {
        const DWORD wait = WaitForSingleObject(thread, 15000);
        DWORD module = 0;
        if (wait == WAIT_OBJECT_0) {
            GetExitCodeThread(thread, &module);
        }
        if (wait != WAIT_OBJECT_0 || module == 0) {
            output = "LoadLibraryW in target failed.";
            ok = false;
        } else {
            output =
                "DLL loaded at 0x" + std::to_string(module) +
                " in target process.";
        }
        CloseHandle(thread);
    }

    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);
    return ok;
}

LONG WaitForMenuStartup(MenuSession* session, int timeout_ms) {
    const LONG starting = static_cast<LONG>(MenuStartup::Starting);
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (GetTickCount64() < deadline) {
        const LONG startup = InterlockedCompareExchange(
            &session->startup,
            starting,
            starting
        );
        if (startup != starting) {
            return startup;
        }
        Sleep(50);
    }
    return -1;
}

Json RunMenuInjection(
    const std::filesystem::path& dll,
    DWORD pid,
    int timeout_ms
) {
    const HWND existing = FindMenuWindow(pid);
    if (existing) {
        return Json{
            {"loaded", true},
            {"pid", pid},
            {"dllPath", ToUtf8(dll.wstring())},
            {"output",
             "XMenu VI is already loaded in PID " + std::to_string(pid) + "."},
            {"alreadyLoaded", true}
        };
    }

    const HWND game = FindLargestProcessWindow(pid);
    if (!game) {
        throw KSMHostException(
            "INJECTION_FAILED",
            "No visible window belongs to PID " + std::to_string(pid) + "."
        );
    }
    if (!IsX64Executable(dll)) {
        throw KSMHostException(
            "INJECTION_FAILED",
            "XMenuVI.dll is missing or is not an x64 PE: " +
                ToUtf8(dll.wstring())
        );
    }

    const std::wstring mapping_name = MenuMappingName(pid);
    HANDLE mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        sizeof(MenuSession),
        mapping_name.c_str()
    );
    if (!mapping) {
        throw KSMHostException(
            "INJECTION_FAILED",
            "CreateFileMapping failed: " +
                WindowsErrorMessage(GetLastError())
        );
    }
    auto* session = static_cast<MenuSession*>(
        MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(MenuSession))
    );
    if (!session) {
        const DWORD error = GetLastError();
        CloseHandle(mapping);
        throw KSMHostException(
            "INJECTION_FAILED",
            "MapViewOfFile failed: " + WindowsErrorMessage(error)
        );
    }
    session->gameWindow = reinterpret_cast<ULONG_PTR>(game);
    session->startup = static_cast<LONG>(MenuStartup::Starting);

    std::string output;
    if (!InjectMenuDll(pid, dll, output)) {
        UnmapViewOfFile(session);
        CloseHandle(mapping);
        throw KSMHostException("INJECTION_FAILED", output);
    }

    const LONG startup = WaitForMenuStartup(session, timeout_ms);
    std::string message;
    bool success = false;
    if (startup == static_cast<LONG>(MenuStartup::Ready)) {
        success = true;
        message = "XMenu VI is ready. Press M in the game.";
    } else if (startup < 0) {
        message = "Injection returned, but the menu did not report readiness.";
    } else {
        message =
            "Menu startup failed (" + std::to_string(startup) + "): " +
            ToUtf8(std::wstring(session->message));
    }
    UnmapViewOfFile(session);
    CloseHandle(mapping);

    if (!success) {
        throw KSMHostException(
            "INJECTION_FAILED",
            output.empty() ? message : output + "\n" + message
        );
    }
    return Json{
        {"loaded", true},
        {"pid", pid},
        {"dllPath", ToUtf8(dll.wstring())},
        {"output", output.empty() ? message : output + "\n" + message},
        {"alreadyLoaded", false}
    };
}

Json LoadMenu(const Json& args) {
    int timeout_ms = OptionalIntField(args, "timeoutMs", 35000);
    timeout_ms = std::clamp(timeout_ms, 5000, 120000);

    const auto directories = MenuSearchDirectories(args);
    const auto dll = ResolveMenuFile(
        args,
        "dllPath",
        L"XMenuVI.dll",
        L"未找到 XMenuVI.dll。请确认它位于启动器 runtime\\XBase\\Mods 或游戏 XBase\\Mods 目录。",
        directories
    );

    std::optional<DWORD> preferred;
    if (args.contains("pid") && !args.at("pid").is_null()) {
        const int raw_pid = OptionalIntField(args, "pid", 0);
        if (raw_pid < 0) {
            throw KSMHostException("INVALID_ARGS", "pid must be positive.");
        }
        if (raw_pid > 0) {
            const auto image = ProcessImagePath(
                static_cast<DWORD>(raw_pid)
            );
            const std::wstring name =
                LowerWide(image.filename().wstring());
            if (
                name == L"victory.exe" ||
                name == L"leonida.exe" ||
                name == L"game_scarlett_master.exe" ||
                name == L"larp.exe" ||
                name.rfind(L"darner", 0) == 0
            ) {
                preferred = static_cast<DWORD>(raw_pid);
            }
        }
    }

    const auto game_root = ResolveMenuGameRoot(args);
    if (!game_root.empty()) {
        const auto bundled_ui =
            LauncherMenuResourceDirectory() / L"ui.html";
        const auto installed_ui =
            game_root / L"XBase" / L"Mods" / L"XMenu" / L"ui.html";
        if (IsExistingFile(bundled_ui)) {
            InstallGta6MenuAssets(game_root);
        } else if (!IsExistingFile(installed_ui)) {
            throw KSMHostException(
                "NOT_FOUND",
                "启动器缺少 GTA6 的 XMenu React 资源（runtime\\XBase\\Mods\\XMenu），"
                "游戏目录中也没有 XBase\\Mods\\XMenu\\ui.html。"
            );
        }
    }
    bool discovered = false;
    const DWORD pid = ResolveGamePid(preferred, directories, discovered);

    // 把 XBase 载荷补充部署到被注入进程的真实模块目录：larp / victory / darner /
    // mandy 等进程内加载游戏镜像时，菜单运行在加载器进程里，其 XBaseDirectory()
    // 指向 <loader>\XBase，必须保证那里也存在 Library\WebView2Loader64.dll 与
    // Mods\XMenu，否则 WebView2 后端初始化会失败。只读目录写入失败时忽略，运行时
    // 仍会通过 VICTORY_GAME_DIR 回退到游戏根目录。
    if (IsExistingFile(LauncherMenuResourceDirectory() / L"ui.html")) {
        const auto host_image = ProcessImagePath(pid);
        if (!host_image.empty()) {
            const auto host_root = host_image.parent_path();
            if (game_root.empty() || !SamePath(host_root, game_root)) {
                try {
                    InstallGta6MenuAssets(host_root);
                } catch (...) {
                }
            }
        }
    }

    Json result = RunMenuInjection(dll, pid, timeout_ms);
    result["discovered"] = discovered;
    return result;
}

Json ToggleMaximize(const KSMPluginContext& context) {
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The window service is not available."
        );
    }

    auto state = context.host_services->GetWindowState(context.window_id);
    if (!state && !context.window_id.empty()) {
        state = context.host_services->GetWindowState("");
    }
    if (!state) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The current window state is not available."
        );
    }

    const bool was_maximized = state->maximized;
    const bool updated = was_maximized
        ? context.host_services->RestoreWindow()
        : context.host_services->MaximizeWindow();
    if (!updated) {
        throw KSMHostException(
            "IO_ERROR",
            "The window state could not be changed."
        );
    }
    return Json{
        {"maximized", !was_maximized},
        {"updated", true}
    };
}

Json PickFile(const KSMPluginContext& context) {
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The file picker service is not available."
        );
    }
    const auto path = context.host_services->PickFilePath({".exe"});
    return Json{{"path", path ? Json(*path) : Json(nullptr)}};
}

Json PickFolder(const KSMPluginContext& context) {
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The folder picker service is not available."
        );
    }
    const auto path = context.host_services->PickFolderPath();
    return Json{{"path", path ? Json(*path) : Json(nullptr)}};
}

std::filesystem::path ResolveGameRoot(const Json& args) {
    const std::string working = OptionalStringField(args, "workingDirectory");
    if (!working.empty()) {
        return PathFromString(working);
    }
    const std::string game = OptionalStringField(args, "gamePath");
    if (!game.empty()) {
        return PathFromString(game).parent_path();
    }
    throw KSMHostException(
        "INVALID_ARGS",
        "gamePath or workingDirectory is required."
    );
}

std::string ReadFileText(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return {};
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

std::optional<Json> ParseJsonObject(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
    try {
        Json value = Json::parse(text);
        if (value.is_object()) {
            return value;
        }
    } catch (...) {
    }
    return std::nullopt;
}

std::string JsonStringField(const Json& value, const char* name) {
    if (!value.is_object() || !value.contains(name) ||
        !value.at(name).is_string()) {
        return {};
    }
    return value.at(name).get<std::string>();
}

std::vector<std::filesystem::path> ListSubdirectories(
    const std::filesystem::path& directory
) {
    std::vector<std::filesystem::path> result;
    if (!IsExistingDirectory(directory)) {
        return result;
    }
    std::error_code error;
    std::filesystem::directory_iterator iterator(
        directory,
        std::filesystem::directory_options::skip_permission_denied,
        error
    );
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end) {
        std::error_code status_error;
        if (iterator->is_directory(status_error)) {
            result.push_back(iterator->path());
        }
        iterator.increment(error);
    }
    std::sort(
        result.begin(),
        result.end(),
        [](const std::filesystem::path& left,
           const std::filesystem::path& right) {
            return LowerWide(left.filename().wstring()) <
                LowerWide(right.filename().wstring());
        }
    );
    return result;
}

std::filesystem::path JoinGamePath(
    const std::filesystem::path& root,
    const std::string& relative
);

bool IsGta5Game(const std::string& game_type);

bool IsUnrealDefinitiveGame(const std::string& game_type);

std::filesystem::path CanonicalGameRoot(
    const std::filesystem::path& root,
    const std::string& game_type
);

std::filesystem::path XBaseLauncherDirectory(
    const std::filesystem::path& game_root
) {
    return game_root / L"XBase" / L"Launcher";
}

std::filesystem::path LauncherModsDirectory(
    const std::filesystem::path& game_root
) {
    return XBaseLauncherDirectory(game_root) / L"Mods";
}

std::filesystem::path LauncherRecordsDirectory(
    const std::filesystem::path& game_root
) {
    return XBaseLauncherDirectory(game_root) / L"records";
}

bool PathEntryExists(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    return !error && status.type() != std::filesystem::file_type::not_found;
}

bool IsPathWithin(
    const std::filesystem::path& child,
    const std::filesystem::path& parent
) {
    std::error_code error;
    const auto relative = std::filesystem::relative(child, parent, error);
    if (error || relative.empty()) {
        return false;
    }
    for (const auto& part : relative) {
        if (part == L"..") {
            return false;
        }
    }
    return true;
}

std::filesystem::path UniqueBackupPath(
    const std::filesystem::path& target
) {
    auto candidate = target;
    candidate += L".xbasebak";
    int index = 1;
    while (PathEntryExists(candidate)) {
        std::wstring suffix = L".xbasebak.";
        suffix += std::to_wstring(index++);
        candidate = target;
        candidate += suffix;
    }
    return candidate;
}

bool CreateSymbolicLinkForFile(
    const std::filesystem::path& source,
    const std::filesystem::path& target
) {
#ifndef SYMBOLIC_LINK_FLAG_FILE
    constexpr DWORD SYMBOLIC_LINK_FLAG_FILE = 0x0;
#endif
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
    constexpr DWORD SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE = 0x2;
#endif
    return CreateSymbolicLinkW(
        target.c_str(),
        source.c_str(),
        SYMBOLIC_LINK_FLAG_FILE |
            SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
    ) != FALSE;
}

void RemovePathEntry(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
}

void RestoreBackup(
    const std::filesystem::path& target,
    const std::filesystem::path& backup
) {
    if (backup.empty() || !PathEntryExists(backup)) {
        return;
    }
    RemovePathEntry(target);
    std::error_code error;
    std::filesystem::rename(backup, target, error);
    if (!error) {
        return;
    }
    error.clear();
    std::filesystem::copy_file(
        backup,
        target,
        std::filesystem::copy_options::overwrite_existing,
        error
    );
    if (!error) {
        RemovePathEntry(backup);
    }
}

std::string LinkStorageFile(
    const std::filesystem::path& source,
    const std::filesystem::path& target,
    std::filesystem::path& backup
) {
    EnsureDirectory(target.parent_path());
    backup.clear();
    if (PathEntryExists(target)) {
        backup = UniqueBackupPath(target);
        std::error_code backup_error;
        std::filesystem::rename(target, backup, backup_error);
        if (backup_error) {
            throw KSMHostException(
                "IO_ERROR",
                "无法备份已存在的文件：" + ToUtf8(target.wstring()) +
                    " (" + backup_error.message() + ")"
            );
        }
    }

    std::string mode;
    if (CreateSymbolicLinkForFile(source, target)) {
        mode = "symlink";
    } else {
        RemovePathEntry(target);
        if (CreateHardLinkW(
                target.c_str(),
                source.c_str(),
                nullptr
            ) != FALSE) {
            mode = "hardlink";
        }
    }
    if (mode.empty()) {
        RemovePathEntry(target);
        std::error_code copy_error;
        std::filesystem::copy_file(
            source,
            target,
            std::filesystem::copy_options::overwrite_existing,
            copy_error
        );
        if (copy_error) {
            RestoreBackup(target, backup);
            throw KSMHostException(
                "IO_ERROR",
                "无法创建链接或复制文件：" + ToUtf8(target.wstring()) +
                    " (" + copy_error.message() + ")"
            );
        }
        mode = "copy";
    }
    return mode;
}

bool IsModLoaderInstalled(const std::filesystem::path& game_root) {
    return IsExistingFile(game_root / L"modloader.asi") ||
        IsExistingFile(game_root / L"scripts" / L"modloader.asi");
}

std::filesystem::path DetectAsiLoaderPath(
    const std::filesystem::path& game_root
) {
    static const wchar_t* kCandidates[] = {
        L"dinput8.dll",
        L"dsound.dll",
        L"d3d9.dll",
        L"winmm.dll",
        L"wm2.dll",
        L"vorbisFile.dll",
        L"xlive.dll",
        L"version.dll",
        L"OpenIV.asi"
    };
    for (const auto* candidate : kCandidates) {
        const auto path = game_root / candidate;
        if (IsExistingFile(path)) {
            return path;
        }
    }
    return std::filesystem::path();
}

void AppendLauncherMods(const std::filesystem::path& game_root, Json& mods) {
    const auto collect_records = [](const std::filesystem::path& directory) {
        std::vector<std::filesystem::path> records;
        if (!IsExistingDirectory(directory)) {
            return records;
        }
        std::error_code error;
        std::filesystem::directory_iterator iterator(
            directory,
            std::filesystem::directory_options::skip_permission_denied,
            error
        );
        const std::filesystem::directory_iterator end;
        while (!error && iterator != end) {
            std::error_code file_error;
            if (iterator->is_regular_file(file_error) &&
                LowerWide(iterator->path().extension().wstring()) == L".json") {
                records.push_back(iterator->path());
            }
            iterator.increment(error);
        }
        std::sort(records.begin(), records.end());
        return records;
    };

    std::vector<std::filesystem::path> records =
        collect_records(LauncherRecordsDirectory(game_root));
    std::vector<std::filesystem::path> legacy =
        collect_records(LauncherModsDirectory(game_root));
    records.insert(records.end(), legacy.begin(), legacy.end());

    std::set<std::string> seen_ids;
    for (const auto& record_path : records) {
        const auto parsed = ParseJsonObject(ReadFileText(record_path));
        if (!parsed) {
            continue;
        }
        const std::string id = JsonStringField(*parsed, "id");
        if (id.empty() || !seen_ids.insert(id).second) {
            continue;
        }
        std::string name = JsonStringField(*parsed, "name");
        if (name.empty()) {
            name = id;
        }
        const std::string version = JsonStringField(*parsed, "version");
        const std::string author = JsonStringField(*parsed, "author");
        const std::string description = JsonStringField(*parsed, "description");
        const std::string type = JsonStringField(*parsed, "type");
        const std::string recorded_link_mode =
            JsonStringField(*parsed, "linkMode");
        const std::string source_path =
            JsonStringField(*parsed, "sourcePath");
        bool enabled = true;
        if (parsed->contains("enabled") && parsed->at("enabled").is_boolean()) {
            enabled = parsed->at("enabled").get<bool>();
        }
        int file_count = 0;
        int conflicts = 0;
        int copy_fallbacks = 0;
        int missing_links = 0;
        std::set<std::string> file_link_modes;
        std::string mod_path = ToUtf8(game_root.wstring());
        const std::string storage_value =
            JsonStringField(*parsed, "storagePath");
        if (!storage_value.empty()) {
            const auto storage = PathFromString(storage_value);
            if (IsPathWithin(storage, LauncherModsDirectory(game_root)) &&
                IsExistingDirectory(storage)) {
                mod_path = storage_value;
            }
        }
        const std::string open_path = JsonStringField(*parsed, "openPath");
        if (mod_path == ToUtf8(game_root.wstring()) &&
            !open_path.empty() &&
            open_path.find("..") == std::string::npos) {
            const auto candidate = JoinGamePath(game_root, open_path);
            if (IsExistingDirectory(candidate)) {
                mod_path = ToUtf8(candidate.wstring());
            }
        }
        if (parsed->contains("files") && parsed->at("files").is_array()) {
            file_count = static_cast<int>(parsed->at("files").size());
            for (const auto& file : parsed->at("files")) {
                if (!file.is_object()) {
                    continue;
                }
                const std::string target =
                    JsonStringField(file, "targetPath");
                const std::string file_link_mode =
                    JsonStringField(file, "linkMode");
                if (!file_link_mode.empty()) {
                    file_link_modes.insert(file_link_mode);
                }
                if (file_link_mode == "copy") {
                    ++copy_fallbacks;
                }
                if (!JsonStringField(file, "backupPath").empty()) {
                    ++conflicts;
                }
                if (target.empty() ||
                    target.find("..") != std::string::npos ||
                    !PathEntryExists(JoinGamePath(game_root, target))) {
                    ++missing_links;
                }
                if (target.rfind("XBase/Mods/", 0) != 0) {
                    continue;
                }
                const std::string rest = target.substr(11);
                const auto slash = rest.find('/');
                const std::string base = slash == std::string::npos
                    ? rest
                    : rest.substr(0, slash);
                if (base.empty()) {
                    continue;
                }
                const auto candidate =
                    game_root / L"XBase" / L"Mods" / ToWide(base);
                if (IsExistingDirectory(candidate)) {
                    mod_path = ToUtf8(candidate.wstring());
                }
                break;
            }
        }
        if (parsed->contains("conflicts") &&
            parsed->at("conflicts").is_number_integer()) {
            conflicts = parsed->at("conflicts").get<int>();
        }
        if (parsed->contains("linkFallbacks") &&
            parsed->at("linkFallbacks").is_number_integer()) {
            copy_fallbacks = parsed->at("linkFallbacks").get<int>();
        }
        std::string link_mode = recorded_link_mode;
        if (link_mode.empty()) {
            link_mode = file_link_modes.size() == 1
                ? *file_link_modes.begin()
                : file_link_modes.empty() ? "" : "mixed";
        }

        Json entry{
            {"id", id},
            {"name", name},
            {"version", version},
            {"author", author},
            {"description", description},
            {"type", type},
            {"enabled", enabled},
            {"fileCount", file_count},
            {"origin", "launcher"},
            {"recordPath", ToUtf8(record_path.wstring())},
            {"path", mod_path},
            {"storagePath", storage_value},
            {"sourcePath", source_path},
            {"linkMode", link_mode},
            {"linkFallbacks", copy_fallbacks},
            {"conflicts", conflicts},
            {"missingLinks", missing_links},
            {"linkHealth", missing_links == 0 ? "ok" : "broken"},
            {"hasManifest", true}
        };
        if (parsed->contains("installedAt") &&
            parsed->at("installedAt").is_number_integer()) {
            entry["installedAt"] = parsed->at("installedAt").get<std::int64_t>();
        }
        if (parsed->contains("prerequisites")) {
            entry["prerequisites"] = parsed->at("prerequisites");
        }
        if (parsed->contains("update")) {
            entry["update"] = parsed->at("update");
        }
        mods.push_back(std::move(entry));
    }
}

Json ListMods(const Json& args) {
    const std::string game_type = OptionalStringField(args, "gameType");
    const auto game_root = CanonicalGameRoot(
        ResolveGameRoot(args),
        game_type
    );
    if (!IsExistingDirectory(game_root)) {
        throw KSMHostException("NOT_FOUND", "游戏目录不存在。");
    }
    const auto xbase = game_root / L"XBase";
    const auto mods_directory = xbase / L"Mods";
    const auto plugins_directory = xbase / L"Plugins";
    const auto settings_path = plugins_directory / L"plugins.json";

    Json enabled_settings = Json::object();
    if (const auto settings = ParseJsonObject(ReadFileText(settings_path))) {
        const auto enabled = settings->find("enabled");
        if (enabled != settings->end() && enabled->is_object()) {
            enabled_settings = *enabled;
        }
    }

    Json mods = Json::array();
    for (const auto& directory : ListSubdirectories(mods_directory)) {
        const auto manifest = directory / L"package.json";
        const std::string id = ToUtf8(directory.filename().wstring());
        std::string name = id;
        std::string version;
        std::string author;
        std::string description;
        if (const auto parsed = ParseJsonObject(ReadFileText(manifest))) {
            const std::string parsed_name = JsonStringField(*parsed, "name");
            if (!parsed_name.empty()) {
                name = parsed_name;
            }
            version = JsonStringField(*parsed, "version");
            author = JsonStringField(*parsed, "author");
            description = JsonStringField(*parsed, "description");
        }
        mods.push_back(Json{
            {"id", id},
            {"name", name},
            {"version", version},
            {"author", author},
            {"description", description},
            {"path", ToUtf8(directory.wstring())},
            {"hasManifest", IsExistingFile(manifest)}
        });
    }

    Json plugins = Json::array();
    for (const auto& directory : ListSubdirectories(plugins_directory)) {
        const auto manifest = directory / L"plugin.json";
        const std::string folder_id = ToUtf8(directory.filename().wstring());
        std::string id = folder_id;
        std::string name = folder_id;
        std::string version;
        std::string description;
        if (const auto parsed = ParseJsonObject(ReadFileText(manifest))) {
            const std::string manifest_id = JsonStringField(*parsed, "id");
            if (!manifest_id.empty()) {
                id = manifest_id;
            }
            const std::string manifest_name = JsonStringField(*parsed, "name");
            if (!manifest_name.empty()) {
                name = manifest_name;
            }
            version = JsonStringField(*parsed, "version");
            description = JsonStringField(*parsed, "description");
        }
        bool enabled = true;
        const auto enabled_entry = enabled_settings.find(id);
        if (enabled_entry != enabled_settings.end() &&
            enabled_entry->is_boolean()) {
            enabled = enabled_entry->get<bool>();
        }
        plugins.push_back(Json{
            {"id", id},
            {"name", name},
            {"version", version},
            {"description", description},
            {"path", ToUtf8(directory.wstring())},
            {"hasManifest", IsExistingFile(manifest)},
            {"enabled", enabled}
        });
    }

    AppendLauncherMods(game_root, mods);

    Json mod_directories = Json::array();
    const auto add_directory = [&mod_directories](
        const char* id,
        const char* label,
        const std::filesystem::path& path,
        const char* hint
    ) {
        mod_directories.push_back(Json{
            {"id", id},
            {"label", label},
            {"path", ToUtf8(path.wstring())},
            {"exists", IsExistingDirectory(path)},
            {"hint", hint}
        });
    };
    add_directory(
        "gameRoot",
        "游戏根目录",
        game_root,
        "主程序、ASI Loader 代理 DLL 与 global.ini 所在目录"
    );
    if (IsGta5Game(game_type)) {
        add_directory(
            "scripts",
            "scripts",
            game_root / L"scripts",
            "ScriptHookVDotNet：.dll / .cs 脚本"
        );
        add_directory(
            "mods",
            "mods",
            game_root / L"mods",
            "OpenIV mods 目录：DLC 与 RPF 资源"
        );
        add_directory(
            "lml",
            "lml",
            game_root / L"lml",
            "Lenny's Mod Loader：按模组文件夹加载"
        );
        add_directory(
            "plugins",
            "plugins",
            game_root / L"plugins",
            "ASI Loader 插件目录（如使用 dinput8 / ASI Loader）"
        );
    } else if (IsUnrealDefinitiveGame(game_type)) {
        const auto gameface = game_root / L"Gameface";
        add_directory(
            "paks",
            "Paks/~mods",
            gameface / L"Content" / L"Paks" / L"~mods",
            "UE4 / UE5：.pak、.utoc、.ucas 模组"
        );
        add_directory(
            "logicMods",
            "Paks/LogicMods",
            gameface / L"Content" / L"Paks" / L"LogicMods",
            "蓝图模组：需要 UE4SS BPModLoaderMod"
        );
        add_directory(
            "win64",
            "Binaries/Win64",
            gameface / L"Binaries" / L"Win64",
            "UE4SS、dwmapi / xinput 代理 DLL 与模组加载器"
        );
        add_directory(
            "ue4ssMods",
            "ue4ss/Mods",
            gameface / L"Binaries" / L"Win64" / L"ue4ss" / L"Mods",
            "UE4SS Lua / C++ 模组，含 Enabled.txt 与 Scripts"
        );
    } else {
        add_directory(
            "plugins",
            "plugins",
            game_root / L"plugins",
            "Ultimate ASI Loader：.asi 插件（支持递归子目录）"
        );
        add_directory(
            "scripts",
            "scripts",
            game_root / L"scripts",
            "Ultimate ASI Loader：.asi / .cxx 脚本，ModLoader 也常放在这里"
        );
        add_directory(
            "update",
            "update",
            game_root / L"update",
            "Ultimate ASI Loader：资源覆盖目录，不修改原始游戏文件"
        );
        add_directory(
            "modloader",
            "modloader",
            game_root / L"modloader",
            "ModLoader：模型、纹理、数据等资源 MOD"
        );
        add_directory(
            "cleo",
            "cleo",
            game_root / L"cleo",
            "CLEO / CLEO Redux：.cs、.js、.ts 脚本与脚本依赖"
        );
    }
    add_directory(
        "xbaseMods",
        "XBase Mods",
        xbase / L"Mods",
        "XBase 模组数据：package.json、config.json、data、ui"
    );
    add_directory(
        "xbasePlugins",
        "XBase Plugins",
        plugins_directory,
        "XPlugins：JS/TS 插件，支持热更新"
    );
    add_directory(
        "launcherMods",
        "XBase Mod 存储",
        LauncherModsDirectory(game_root),
        "导入 MOD 的原始文件，通过链接挂载到游戏目录"
    );
    add_directory(
        "launcherRecords",
        "XBase 安装记录",
        LauncherRecordsDirectory(game_root),
        "XBase Launcher 的 MOD 安装清单与链接记录"
    );

    Json prerequisites = Json::array();
    const auto detect_prereq_path =
        [&game_root](std::initializer_list<const wchar_t*> candidates)
        -> std::filesystem::path {
        for (const auto* candidate : candidates) {
            const auto full = game_root / candidate;
            if (IsExistingFile(full) || IsExistingDirectory(full)) {
                return full;
            }
        }
        return std::filesystem::path();
    };
    const auto add_prerequisite = [&prerequisites](
        const char* key,
        const char* label,
        const std::filesystem::path& detected_path,
        const char* scan_scope,
        const char* hint
    ) {
        const bool detected = !detected_path.empty();
        Json item{
            {"key", key},
            {"label", label},
            {"detected", detected},
            {"scanScope", scan_scope},
            {"hint", hint},
        };
        item["detectedPath"] = detected
            ? Json(ToUtf8(detected_path.wstring()))
            : Json(nullptr);
        prerequisites.push_back(std::move(item));
    };

    const std::string family = LowerAscii(game_type);
    if (IsGta5Game(game_type)) {
        add_prerequisite(
            "scripthookv",
            "ScriptHook V",
            detect_prereq_path({L"ScriptHookV.dll"}),
            "root",
            "GTA V 脚本与 ASI 的基础加载器"
        );
        add_prerequisite(
            "scripthookvdotnet",
            "ScriptHookVDotNet",
            detect_prereq_path({
                L"ScriptHookVDotNet.asi",
                L"scripts/ScriptHookVDotNet3.dll",
                L"scripts/ScriptHookVDotNet2.dll"
            }),
            "scriptsPlugins",
            ".NET 脚本运行时"
        );
        add_prerequisite(
            "asiloader",
            "ASI Loader",
            DetectAsiLoaderPath(game_root),
            "root",
            "ASI 插件代理 DLL"
        );
        add_prerequisite(
            "lml",
            "Lenny's Mod Loader",
            detect_prereq_path({L"lml"}),
            "root",
            "按模组文件夹加载的模组管理器"
        );
    } else if (IsUnrealDefinitiveGame(game_type)) {
        add_prerequisite(
            "ue4ss",
            "UE4SS",
            detect_prereq_path({
                L"Gameface/Binaries/Win64/ue4ss/UE4SS.dll",
                L"Gameface/Binaries/Win64/dwmapi.dll"
            }),
            "root",
            "UE4 / UE5 Lua 与蓝图模组加载器"
        );
    } else if (family == "gtaiv") {
        add_prerequisite(
            "asiloader",
            "ASI Loader",
            DetectAsiLoaderPath(game_root),
            "root",
            "ASI 插件代理 DLL"
        );
        add_prerequisite(
            "scripthook",
            "ScriptHook",
            detect_prereq_path({L"ScriptHook.dll"}),
            "root",
            "GTA IV 脚本与插件加载器"
        );
    } else if (family == "gtavi_pc_for_xbox") {
        // GTA VI 由启动器注入 XMenu，无需额外前置组件。
    } else {
        const bool is_iii = family == "gtaiii";
        const bool is_vc = family == "gtavc";
        const bool is_sa = family == "gtasa";
        const bool is_story_port = family == "gtalcs" || family == "gtavcs";
        add_prerequisite(
            "asiloader",
            "ASI Loader",
            DetectAsiLoaderPath(game_root),
            "root",
            "Ultimate ASI Loader 代理 DLL"
        );
        add_prerequisite(
            "modloader",
            "ModLoader",
            detect_prereq_path({
                L"modloader.asi",
                L"scripts/modloader.asi",
                L"modloader"
            }),
            "scriptsPlugins",
            "模型 / 纹理 / 数据资源加载器"
        );
        if (is_iii || is_vc || is_sa) {
            add_prerequisite(
                "cleo",
                "CLEO",
                detect_prereq_path({
                    is_iii
                        ? L"III.CLEO.asi"
                        : (is_vc ? L"VC.CLEO.asi" : L"CLEO.asi"),
                    L"CLEO.asi",
                    L"cleo.asi"
                }),
                "root",
                "CLEO 脚本引擎（.cs 脚本）"
            );
            add_prerequisite(
                "cleo_redux",
                "CLEO Redux",
                detect_prereq_path({
                    L"plugins/cleo_redux.asi",
                    L"cleo/cleo_redux.asi",
                    L"cleo_redux.asi"
                }),
                "scriptsPlugins",
                "CLEO Redux 脚本引擎（.js / .ts）"
            );
            const wchar_t* silent_file = is_iii
                ? L"SilentPatchIII.asi"
                : (is_vc ? L"SilentPatchVC.asi" : L"SilentPatchSA.asi");
            const char* silent_label = is_iii
                ? "SilentPatch III"
                : (is_vc ? "SilentPatch VC" : "SilentPatch SA");
            const std::wstring silent_scripts =
                std::wstring(L"scripts/") + silent_file;
            add_prerequisite(
                "silentpatch",
                silent_label,
                detect_prereq_path({silent_file, silent_scripts.c_str()}),
                "scriptsPlugins",
                "修复游戏已知问题的补丁（可选）"
            );
            add_prerequisite(
                "d3d8to9",
                "D3D8to9",
                detect_prereq_path({L"d3d8.dll"}),
                "root",
                "将 D3D8 转为 D3D9 的渲染兼容层（可选）"
            );
        } else if (is_story_port) {
            add_prerequisite(
                "cleo",
                "CLEO",
                detect_prereq_path({L"CLEO.asi", L"cleo.asi"}),
                "root",
                "CLEO 脚本引擎（.cs 脚本）"
            );
        }
    }

    return Json{
        {"gameRoot", ToUtf8(game_root.wstring())},
        {"gameType", game_type},
        {"xbaseDirectory", ToUtf8(xbase.wstring())},
        {"xbaseExists", IsExistingDirectory(xbase)},
        {"modsDirectory", ToUtf8(mods_directory.wstring())},
        {"pluginsDirectory", ToUtf8(plugins_directory.wstring())},
        {"pluginsConfigPath", ToUtf8(settings_path.wstring())},
        {"launcherModsDirectory", ToUtf8(LauncherModsDirectory(game_root).wstring())},
        {"launcherRecordsDirectory",
         ToUtf8(LauncherRecordsDirectory(game_root).wstring())},
        {"modLoaderInstalled", IsModLoaderInstalled(game_root)},
        {"scriptHookInstalled", IsExistingFile(game_root / L"ScriptHookV.dll")},
        {"asiLoaderInstalled", !DetectAsiLoaderPath(game_root).empty()},
        {"ue4ssInstalled",
         IsExistingFile(
             game_root / L"Gameface" / L"Binaries" / L"Win64" /
             L"ue4ss" / L"UE4SS.dll") ||
         IsExistingFile(
             game_root / L"Gameface" / L"Binaries" / L"Win64" /
             L"dwmapi.dll")},
        {"modDirectories", std::move(mod_directories)},
        {"prerequisites", std::move(prerequisites)},
        {"mods", std::move(mods)},
        {"plugins", std::move(plugins)}
    };
}

Json SetPluginEnabled(const Json& args) {
    const auto game_root = ResolveGameRoot(args);
    const std::string id = StringField(args, "id");
    const bool enabled = OptionalBoolField(args, "enabled", true);
    const auto plugins_directory = game_root / L"XBase" / L"Plugins";
    if (!IsExistingDirectory(plugins_directory / ToWide(id))) {
        throw KSMHostException("NOT_FOUND", "插件目录不存在：" + id);
    }
    const auto settings_path = plugins_directory / L"plugins.json";
    Json settings = Json::object();
    if (const auto parsed = ParseJsonObject(ReadFileText(settings_path))) {
        settings = *parsed;
    }
    if (!settings.contains("schema")) {
        settings["schema"] = 1;
    }
    if (!settings.contains("enabled") || !settings["enabled"].is_object()) {
        settings["enabled"] = Json::object();
    }
    settings["enabled"][id] = enabled;
    std::ofstream stream(settings_path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw KSMHostException(
            "IO_ERROR",
            "无法写入 XBase/Plugins/plugins.json。"
        );
    }
    stream << settings.dump(2);
    stream.close();
    return Json{
        {"id", id},
        {"enabled", enabled},
        {"configPath", ToUtf8(settings_path.wstring())}
    };
}

std::string NormalizeSlashes(std::string value) {
    std::replace(value.begin(), value.end(), '\\', '/');
    return value;
}

std::string TrimSlashes(std::string value) {
    while (!value.empty() && value.front() == '/') {
        value.erase(value.begin());
    }
    while (!value.empty() && value.back() == '/') {
        value.pop_back();
    }
    return value;
}

bool EndsWithLower(const std::string& value, const std::string& suffix) {
    if (value.size() < suffix.size()) {
        return false;
    }
    return LowerAscii(value.substr(value.size() - suffix.size())) ==
        LowerAscii(suffix);
}

std::string SanitizeFolderName(const std::string& value) {
    std::string result;
    result.reserve(value.size());
    for (char character : value) {
        switch (character) {
            case '<':
            case '>':
            case ':':
            case '"':
            case '/':
            case '\\':
            case '|':
            case '?':
            case '*':
                result.push_back('_');
                break;
            default:
                result.push_back(character);
                break;
        }
    }
    const auto first = result.find_first_not_of(" \t\r\n");
    const auto last = result.find_last_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "mod";
    }
    return result.substr(first, last - first + 1);
}

std::filesystem::path JoinGamePath(
    const std::filesystem::path& root,
    const std::string& relative
) {
    std::filesystem::path result = root;
    std::size_t start = 0;
    while (start <= relative.size()) {
        const std::size_t end = relative.find('/', start);
        const std::string segment = relative.substr(
            start,
            end == std::string::npos ? std::string::npos : end - start
        );
        if (!segment.empty() && segment != "." && segment != "..") {
            result /= ToWide(segment);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return result;
}

long long NowMilliseconds() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(
        system_clock::now().time_since_epoch()
    ).count();
}

std::string GenerateModId() {
    return "mod-" + std::to_string(NowMilliseconds());
}

struct ScopedDirectory {
    std::filesystem::path path;
    bool active = false;

    ~ScopedDirectory() {
        if (active && !path.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    }
};

struct ModFilePlan {
    std::string relative_path;
    std::filesystem::path source_path;
    std::string target_path;
    std::string target_folder;
    bool wrap_modloader = false;
    bool explicit_target = false;
};

bool IsGta5Game(const std::string& game_type) {
    const std::string normalized = LowerAscii(game_type);
    return normalized == "gtav" || normalized == "gtav_de";
}

bool IsUnrealDefinitiveGame(const std::string& game_type) {
    const std::string normalized = LowerAscii(game_type);
    return normalized == "gtasa_de" ||
        normalized == "gtaiii_de" ||
        normalized == "gtavc_de";
}

std::string RelativeBaseName(const std::string& relative) {
    const auto slash = relative.find_last_of('/');
    return slash == std::string::npos ? relative : relative.substr(slash + 1);
}

std::string RelativeParent(const std::string& relative) {
    const auto slash = relative.find_last_of('/');
    return slash == std::string::npos ? std::string() : relative.substr(0, slash);
}

std::string RelativeExtension(const std::string& relative) {
    const std::string name = RelativeBaseName(relative);
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) {
        return {};
    }
    return LowerAscii(name.substr(dot + 1));
}

std::string FirstRelativeSegment(const std::string& relative) {
    const auto slash = relative.find('/');
    return slash == std::string::npos ? relative : relative.substr(0, slash);
}

bool RelativeStartsWith(const std::string& relative, const std::string& prefix) {
    return LowerAscii(relative).rfind(LowerAscii(prefix), 0) == 0;
}

bool IsUnderRelativeDirectory(
    const std::string& relative,
    const std::string& directory
) {
    if (directory.empty()) {
        return true;
    }
    const std::string lower_relative = LowerAscii(relative);
    const std::string lower_directory = LowerAscii(directory);
    return lower_relative == lower_directory ||
        lower_relative.rfind(lower_directory + "/", 0) == 0;
}

bool IsRpfAssetExtension(const std::string& extension) {
    static const std::set<std::string> kExtensions = {
        "yft", "ytd", "ydd", "yld", "ymap", "ytyp", "ynd", "ybn",
        "awc", "rel", "met", "cmeta", "ctyp", "yed", "ynv", "ypt",
        "ycd", "ybd", "yfd", "yld"
    };
    return kExtensions.count(extension) > 0;
}

void AddModWarning(
    std::vector<std::string>& warnings,
    const std::string& message
) {
    if (message.empty()) {
        return;
    }
    if (std::find(warnings.begin(), warnings.end(), message) == warnings.end()) {
        warnings.push_back(message);
    }
}

std::filesystem::path CanonicalGameRoot(
    const std::filesystem::path& root,
    const std::string& game_type
) {
    if (IsExistingDirectory(root / L"Gameface")) {
        return root;
    }

    const std::wstring name = LowerWide(root.filename().wstring());
    if (name == L"gameface") {
        return root.parent_path();
    }
    if (name == L"paks") {
        const auto content = root.parent_path();
        const auto gameface = content.parent_path();
        if (LowerWide(content.filename().wstring()) == L"content" &&
            LowerWide(gameface.filename().wstring()) == L"gameface") {
            return gameface.parent_path();
        }
    }
    if (name == L"win64") {
        const auto binaries = root.parent_path();
        const auto gameface = binaries.parent_path();
        if (LowerWide(binaries.filename().wstring()) == L"binaries" &&
            LowerWide(gameface.filename().wstring()) == L"gameface") {
            return gameface.parent_path();
        }
    }

    if (IsGta5Game(game_type)) {
        static const wchar_t* kGta5Executables[] = {
            L"GTA5.exe", L"GTA5_Enhanced.exe"
        };
        for (const auto* executable : kGta5Executables) {
            if (IsExistingFile(root / executable)) {
                return root;
            }
            if (IsExistingFile(root.parent_path() / executable)) {
                return root.parent_path();
            }
        }
    }

    auto current = root;
    for (int depth = 0; depth < 4 && current.has_parent_path(); ++depth) {
        if (IsExistingDirectory(current / L"Gameface")) {
            return current;
        }
        current = current.parent_path();
    }
    return root;
}

void InferModTarget(
    const std::string& relative,
    std::string& target_path,
    std::string& target_folder,
    bool& wrap_modloader
) {
    const std::string lower = LowerAscii(relative);
    if (lower.rfind("xbase/", 0) == 0) {
        target_path = relative;
        target_folder = "xbase";
        wrap_modloader = false;
        return;
    }
    if (lower.rfind("update/", 0) == 0) {
        target_path = relative;
        target_folder = "update";
        wrap_modloader = false;
        return;
    }
    if (lower.rfind("packages/", 0) == 0) {
        target_path = relative;
        target_folder = "packages";
        wrap_modloader = false;
        return;
    }
    if (lower.rfind("modloader/", 0) == 0) {
        target_path = relative;
        target_folder = "modloader";
        wrap_modloader = false;
        return;
    }
    if (lower.rfind("cleo/", 0) == 0) {
        target_path = relative;
        target_folder = "cleo";
        wrap_modloader = false;
        return;
    }
    if (lower.rfind("plugins/", 0) == 0) {
        target_path = relative;
        target_folder = "plugins";
        wrap_modloader = false;
        return;
    }
    if (lower.rfind("scripts/", 0) == 0) {
        target_path = relative;
        target_folder = "scripts";
        wrap_modloader = false;
        return;
    }

    const auto slash = relative.find_last_of('/');
    const std::string file_name = slash == std::string::npos
        ? relative
        : relative.substr(slash + 1);
    std::string extension;
    const auto dot = file_name.find_last_of('.');
    if (dot != std::string::npos) {
        extension = LowerAscii(file_name.substr(dot + 1));
    }

    if (extension == "cs" || extension == "js" || extension == "ts" ||
        extension == "cleo" || extension == "csa") {
        target_path = "cleo/" + relative;
        target_folder = "cleo";
        wrap_modloader = false;
        return;
    }
    if (extension == "asi" || extension == "dll" || extension == "ini") {
        target_path = "plugins/" + relative;
        target_folder = "plugins";
        wrap_modloader = false;
        return;
    }
    target_path = "modloader/" + relative;
    target_folder = "modloader";
    wrap_modloader = true;
}

void CollectModFiles(
    const std::filesystem::path& base,
    const std::filesystem::path& current,
    std::vector<ModFilePlan>& out
) {
    std::error_code error;
    std::filesystem::directory_iterator iterator(
        current,
        std::filesystem::directory_options::skip_permission_denied,
        error
    );
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end) {
        const auto path = iterator->path();
        std::error_code status_error;
        if (std::filesystem::is_directory(path, status_error)) {
            CollectModFiles(base, path, out);
        } else if (std::filesystem::is_regular_file(path, status_error)) {
            std::error_code relative_error;
            const auto rel = std::filesystem::relative(
                path,
                base,
                relative_error
            );
            if (!relative_error) {
                const std::string norm = NormalizeSlashes(rel.string());
                const std::string lower = LowerAscii(norm);
                const bool skip =
                    lower == "modx.json" ||
                    lower.rfind(".git/", 0) == 0 ||
                    EndsWithLower(norm, ".md");
                if (!skip) {
                    ModFilePlan plan;
                    plan.relative_path = norm;
                    plan.source_path = path;
                    InferModTarget(
                        norm,
                        plan.target_path,
                        plan.target_folder,
                        plan.wrap_modloader
                    );
                    out.push_back(std::move(plan));
                }
            }
        }
        iterator.increment(error);
    }
}

struct OldModManifest {
    bool present = false;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string type;
    Json raw = Json::object();
    std::vector<std::string> paths;
    std::vector<std::string> install_to;
    std::vector<std::vector<std::string>> game_filters;
};

OldModManifest ReadOldModManifest(const std::filesystem::path& root) {
    OldModManifest result;
    const auto parsed = ParseJsonObject(ReadFileText(root / L"modx.json"));
    if (!parsed) {
        return result;
    }
    result.present = true;
    result.raw = *parsed;
    result.name = JsonStringField(*parsed, "name");
    result.version = JsonStringField(*parsed, "version");
    result.author = JsonStringField(*parsed, "author");
    result.description = JsonStringField(*parsed, "description");
    result.type = JsonStringField(*parsed, "type");
    if (parsed->contains("files") && parsed->at("files").is_array()) {
        for (const auto& entry : parsed->at("files")) {
            if (!entry.is_object()) {
                continue;
            }
            const std::string path = TrimSlashes(
                NormalizeSlashes(JsonStringField(entry, "path"))
            );
            std::string install = JsonStringField(entry, "installTo");
            if (install.empty()) {
                install = JsonStringField(entry, "install_to");
            }
            install = TrimSlashes(NormalizeSlashes(install));
            if (path.empty() || install.empty()) {
                continue;
            }
            std::vector<std::string> games;
            if (entry.contains("games") && entry.at("games").is_array()) {
                for (const auto& game : entry.at("games")) {
                    if (game.is_string()) {
                        const std::string value = LowerAscii(
                            game.get<std::string>()
                        );
                        if (!value.empty()) {
                            games.push_back(value);
                        }
                    }
                }
            }
            result.paths.push_back(path);
            result.install_to.push_back(install);
            result.game_filters.push_back(std::move(games));
        }
    }
    return result;
}

std::string NormalizeGameKey(std::string value) {
    value = LowerAscii(value);
    if (value == "iii" || value == "gta3" || value == "gta iii" ||
        value == "gtaiii" || value == "gtaiii_de") {
        return "gtaiii";
    }
    if (value == "vc" || value == "vice city" || value == "gtavc" ||
        value == "gtavc_de") {
        return "gtavc";
    }
    if (value == "sa" || value == "san andreas" || value == "gtasa" ||
        value == "gtasa_de") {
        return "gtasa";
    }
    if (value == "iv" || value == "gta4" || value == "gta iv" ||
        value == "gtaiv") {
        return "gtaiv";
    }
    if (value == "v" || value == "gta5" || value == "gta v" ||
        value == "gtav" || value == "gtav_de") {
        return "gtav";
    }
    return value;
}

bool ManifestAppliesToGame(
    const std::vector<std::string>& games,
    const std::string& game_type
) {
    if (games.empty() || game_type.empty()) {
        return true;
    }
    const std::string wanted = NormalizeGameKey(game_type);
    for (const auto& game : games) {
        if (game.empty()) {
            continue;
        }
        if (NormalizeGameKey(game) == wanted) {
            return true;
        }
    }
    return false;
}

std::string LastSegment(const std::string& value) {
    const auto slash = value.find_last_of('/');
    return slash == std::string::npos ? value : value.substr(slash + 1);
}

std::string JoinFolderTargetPath(
    const std::string& install_to,
    const std::string& source_path,
    const std::string& suffix
) {
    const std::string source_folder = LastSegment(source_path);
    std::string base = install_to;
    if (!source_folder.empty() && LastSegment(install_to) != source_folder) {
        if (base.empty()) {
            base = source_folder;
        } else {
            base = base + "/" + source_folder;
        }
    }
    if (suffix.empty()) {
        return base;
    }
    if (base.empty()) {
        return suffix;
    }
    return base + "/" + suffix;
}

void ApplyManifestMappings(
    std::vector<ModFilePlan>& files,
    const OldModManifest& manifest,
    const std::string& game_type
) {
    std::vector<std::size_t> order(manifest.paths.size());
    for (std::size_t index = 0; index < order.size(); ++index) {
        order[index] = index;
    }
    std::sort(
        order.begin(),
        order.end(),
        [&manifest](std::size_t left, std::size_t right) {
            return manifest.paths[left].size() > manifest.paths[right].size();
        }
    );

    for (auto& file : files) {
        for (const std::size_t index : order) {
            const std::string& path = manifest.paths[index];
            const bool exact = file.relative_path == path;
            const bool nested = file.relative_path.rfind(path + "/", 0) == 0;
            if (!exact && !nested) {
                continue;
            }
            if (!ManifestAppliesToGame(manifest.game_filters[index], game_type)) {
                file.target_path.clear();
                file.target_folder.clear();
                file.wrap_modloader = false;
                file.explicit_target = true;
                break;
            }
            if (exact) {
                file.target_path = manifest.install_to[index];
            } else {
                const std::string suffix = file.relative_path.substr(
                    path.size() + 1
                );
                file.target_path = JoinFolderTargetPath(
                    manifest.install_to[index],
                    path,
                    suffix
                );
            }
            const std::string normalized_target = TrimSlashes(
                NormalizeSlashes(file.target_path)
            );
            const auto slash = normalized_target.find('/');
            file.target_folder = slash == std::string::npos
                ? normalized_target
                : normalized_target.substr(0, slash);
            file.wrap_modloader = false;
            file.explicit_target = true;
            break;
        }
    }
}

void WrapModloaderTargets(
    std::vector<ModFilePlan>& files,
    const std::string& mod_name
) {
    const std::string wrapper = "[G2M] " + SanitizeFolderName(mod_name);
    for (auto& file : files) {
        if (file.target_folder != "modloader" || !file.wrap_modloader) {
            continue;
        }
        const std::string lower = LowerAscii(file.target_path);
        if (lower.rfind("modloader/", 0) == 0) {
            file.target_path =
                "modloader/" + wrapper + "/" + file.target_path.substr(10);
        } else if (lower == "modloader") {
            file.target_path = "modloader/" + wrapper;
        }
    }
}

std::string ReadDlcPackName(
    const std::filesystem::path& setup_path,
    const std::string& fallback
) {
    const std::string xml = ReadFileText(setup_path);
    const auto open = xml.find("<nameHash>");
    if (open == std::string::npos) {
        return SanitizeFolderName(fallback);
    }
    const auto start = open + std::string("<nameHash>").size();
    const auto close = xml.find("</nameHash>", start);
    if (close == std::string::npos) {
        return SanitizeFolderName(fallback);
    }
    std::string name = xml.substr(start, close - start);
    const auto first = name.find_first_not_of(" \t\r\n");
    const auto last = name.find_last_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return SanitizeFolderName(fallback);
    }
    name = name.substr(first, last - first + 1);
    return SanitizeFolderName(name.empty() ? fallback : name);
}

void ApplyGta5ModRules(
    std::vector<ModFilePlan>& files,
    const std::string& mod_name,
    std::vector<std::string>& warnings
) {
    std::vector<std::string> asi_directories;
    std::vector<std::string> dlc_directories;
    std::map<std::string, std::string> dlc_pack_names;
    for (const auto& file : files) {
        if (file.explicit_target) {
            continue;
        }
        if (RelativeExtension(file.relative_path) == "asi") {
            asi_directories.push_back(RelativeParent(file.relative_path));
        }
        if (LowerAscii(RelativeBaseName(file.relative_path)) == "dlc.rpf") {
            const std::string directory =
                RelativeParent(file.relative_path);
            dlc_directories.push_back(directory);
            if (dlc_pack_names.count(directory) == 0) {
                const std::string fallback = directory.empty()
                    ? mod_name
                    : RelativeBaseName(directory);
                dlc_pack_names[directory] = ReadDlcPackName(
                    file.source_path.parent_path() / L"setup2.xml",
                    fallback
                );
            }
        }
    }
    std::sort(
        asi_directories.begin(),
        asi_directories.end(),
        [](const std::string& left, const std::string& right) {
            if (left.size() != right.size()) {
                return left.size() > right.size();
            }
            return left < right;
        }
    );
    asi_directories.erase(
        std::unique(asi_directories.begin(), asi_directories.end()),
        asi_directories.end()
    );
    std::sort(
        dlc_directories.begin(),
        dlc_directories.end(),
        [](const std::string& left, const std::string& right) {
            if (left.size() != right.size()) {
                return left.size() > right.size();
            }
            return left < right;
        }
    );
    dlc_directories.erase(
        std::unique(dlc_directories.begin(), dlc_directories.end()),
        dlc_directories.end()
    );

    static const std::set<std::string> kRootDlls = {
        "scripthookv.dll", "dinput8.dll", "version.dll", "dsound.dll",
        "d3d11.dll", "d3d9.dll", "xinput1_3.dll", "xinput9_1_0.dll",
        "winmm.dll", "bink2w64.dll", "openiv.asi"
    };
    static const char* kKeepPrefixes[] = {
        "mods/", "update/", "scripts/", "plugins/", "lml/",
        "menyoostuff/", "eup/", "scripthookvdotnet/"
    };

    for (auto& file : files) {
        if (file.explicit_target) {
            continue;
        }
        const std::string& relative = file.relative_path;
        const std::string base = RelativeBaseName(relative);
        const std::string base_lower = LowerAscii(base);
        const std::string extension = RelativeExtension(relative);
        const std::string parent = RelativeParent(relative);

        bool kept = false;
        for (const auto* prefix : kKeepPrefixes) {
            if (RelativeStartsWith(relative, prefix)) {
                file.target_path = relative;
                file.target_folder =
                    LowerAscii(FirstRelativeSegment(relative));
                file.wrap_modloader = false;
                kept = true;
                break;
            }
        }
        if (kept) {
            continue;
        }

        if (base_lower == "gameconfig.xml") {
            file.target_path.clear();
            file.target_folder.clear();
            AddModWarning(
                warnings,
                "gameconfig.xml 需要写入 update.rpf，请使用 OpenIV 手动安装。"
            );
            continue;
        }
        if (extension == "oiv") {
            file.target_path.clear();
            file.target_folder.clear();
            AddModWarning(
                warnings,
                "OIV 安装包需要 OpenIV 导入，已跳过 " + relative + "。"
            );
            continue;
        }

        std::string matched_dlc_directory;
        bool matched_dlc = false;
        for (const auto& directory : dlc_directories) {
            if (IsUnderRelativeDirectory(parent, directory)) {
                matched_dlc_directory = directory;
                matched_dlc = true;
                break;
            }
        }
        if (matched_dlc) {
            const auto pack_entry = dlc_pack_names.find(matched_dlc_directory);
            const std::string pack =
                pack_entry == dlc_pack_names.end()
                ? SanitizeFolderName(mod_name)
                : pack_entry->second;
            const std::string suffix = matched_dlc_directory.empty()
                ? relative
                : relative.substr(matched_dlc_directory.size() + 1);
            file.target_path =
                "mods/update/x64/dlcpacks/" + pack + "/" + suffix;
            file.target_folder = "dlc";
            file.wrap_modloader = false;
            AddModWarning(
                warnings,
                "DLC 已放入 mods/update/x64/dlcpacks/" + pack +
                    "，还需要用 OpenIV 将它加入 update.rpf 的 dlclist.xml。"
            );
            continue;
        }
        if (extension == "cs" || extension == "vb") {
            file.target_path = "scripts/" + relative;
            file.target_folder = "scripts";
            file.wrap_modloader = false;
            continue;
        }

        std::string matched_directory;
        bool matched_asi_bundle = false;
        for (const auto& directory : asi_directories) {
            if (IsUnderRelativeDirectory(parent, directory)) {
                matched_directory = directory;
                matched_asi_bundle = true;
                break;
            }
        }
        if (matched_asi_bundle) {
            file.target_path = matched_directory.empty()
                ? relative
                : relative.substr(matched_directory.size() + 1);
            file.target_folder = "gameRoot";
            file.wrap_modloader = false;
            continue;
        }

        if (extension == "asi") {
            file.target_path = relative;
            file.target_folder = "gameRoot";
            file.wrap_modloader = false;
            continue;
        }
        if (extension == "dll") {
            if (kRootDlls.count(base_lower) > 0) {
                file.target_path = relative;
                file.target_folder = "gameRoot";
            } else {
                file.target_path = "scripts/" + relative;
                file.target_folder = "scripts";
            }
            file.wrap_modloader = false;
            continue;
        }
        if (extension == "rpf") {
            file.target_path.clear();
            file.target_folder.clear();
            AddModWarning(
                warnings,
                "RPF 文件 " + relative +
                    " 需要放入 mods/ 目录或使用 OpenIV 安装，已跳过。"
            );
            continue;
        }
        if (IsRpfAssetExtension(extension)) {
            file.target_path.clear();
            file.target_folder.clear();
            AddModWarning(
                warnings,
                "RPF 资源 " + relative +
                    " 需要 OpenIV / CodeWalker 导入，已跳过。"
            );
            continue;
        }

        file.target_path = relative;
        file.target_folder = "gameRoot";
        file.wrap_modloader = false;
    }
}

void ApplyUnrealDefinitiveModRules(
    std::vector<ModFilePlan>& files,
    const std::string& mod_name,
    std::vector<std::string>& warnings
) {
    const std::string paks_root = "Gameface/Content/Paks";
    const std::string win64_root = "Gameface/Binaries/Win64";
    const std::string ue4ss_mods = win64_root + "/ue4ss/Mods";
    static const std::set<std::string> kWin64Files = {
        "ue4ss.dll", "dwmapi.dll", "xinput1_3.dll",
        "xinput9_1_0.dll", "ue4ss-settings.ini"
    };

    std::vector<std::string> enabled_directories;
    std::vector<std::string> scripts_roots;
    std::vector<std::string> win64_directories;
    for (const auto& file : files) {
        if (file.explicit_target) {
            continue;
        }
        const std::string base = LowerAscii(
            RelativeBaseName(file.relative_path)
        );
        if (base == "enabled.txt") {
            enabled_directories.push_back(
                RelativeParent(file.relative_path)
            );
        }
        if (kWin64Files.count(base) > 0) {
            win64_directories.push_back(
                RelativeParent(file.relative_path)
            );
        }

        std::vector<std::string> segments;
        std::size_t start = 0;
        while (start <= file.relative_path.size()) {
            const auto end = file.relative_path.find('/', start);
            segments.push_back(file.relative_path.substr(
                start,
                end == std::string::npos
                    ? std::string::npos
                    : end - start
            ));
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
        for (std::size_t index = 0; index < segments.size(); ++index) {
            if (LowerAscii(segments[index]) != "scripts") {
                continue;
            }
            std::string root;
            for (std::size_t part = 0; part < index; ++part) {
                if (root.empty()) {
                    root = segments[part];
                } else {
                    root += "/" + segments[part];
                }
            }
            scripts_roots.push_back(root);
            break;
        }
    }
    std::sort(
        enabled_directories.begin(),
        enabled_directories.end(),
        [](const std::string& left, const std::string& right) {
            if (left.size() != right.size()) {
                return left.size() > right.size();
            }
            return left < right;
        }
    );
    enabled_directories.erase(
        std::unique(
            enabled_directories.begin(),
            enabled_directories.end()
        ),
        enabled_directories.end()
    );
    std::sort(
        scripts_roots.begin(),
        scripts_roots.end(),
        [](const std::string& left, const std::string& right) {
            if (left.size() != right.size()) {
                return left.size() > right.size();
            }
            return left < right;
        }
    );
    scripts_roots.erase(
        std::unique(scripts_roots.begin(), scripts_roots.end()),
        scripts_roots.end()
    );
    std::sort(
        win64_directories.begin(),
        win64_directories.end(),
        [](const std::string& left, const std::string& right) {
            if (left.size() != right.size()) {
                return left.size() > right.size();
            }
            return left < right;
        }
    );
    win64_directories.erase(
        std::unique(win64_directories.begin(), win64_directories.end()),
        win64_directories.end()
    );

    for (auto& file : files) {
        if (file.explicit_target) {
            continue;
        }
        const std::string& relative = file.relative_path;
        const std::string base = RelativeBaseName(relative);
        const std::string base_lower = LowerAscii(base);
        const std::string extension = RelativeExtension(relative);
        const std::string parent = RelativeParent(relative);
        const bool is_pak_asset =
            extension == "pak" || extension == "utoc" ||
            extension == "ucas" || extension == "sig";
        const bool is_win64_file = kWin64Files.count(base_lower) > 0;

        if (RelativeStartsWith(relative, "gameface/")) {
            file.target_path = relative;
            const std::string lower = LowerAscii(relative);
            if (lower.rfind("gameface/content/paks/", 0) == 0) {
                file.target_folder = "pak";
            } else if (lower.find("/ue4ss/") != std::string::npos) {
                file.target_folder = "ue4ss";
            } else if (
                lower.rfind("gameface/binaries/win64/", 0) == 0
            ) {
                file.target_folder = "win64";
            } else {
                file.target_folder = "game";
            }
            file.wrap_modloader = false;
            continue;
        }
        if (RelativeStartsWith(relative, "content/paks/")) {
            file.target_path = "Gameface/" + relative;
            file.target_folder = "pak";
            file.wrap_modloader = false;
            continue;
        }
        if (RelativeStartsWith(relative, "~mods/")) {
            file.target_path =
                paks_root + "/" + relative.substr(std::string("~mods/").size());
            file.target_folder = "pak";
            file.wrap_modloader = false;
            continue;
        }
        if (RelativeStartsWith(relative, "logicmods/")) {
            file.target_path =
                paks_root + "/LogicMods/" +
                relative.substr(std::string("logicmods/").size());
            file.target_folder = "pak";
            file.wrap_modloader = false;
            AddModWarning(
                warnings,
                "LogicMods 蓝图模组需要 UE4SS 的 BPModLoaderMod 已启用。"
            );
            continue;
        }
        if (RelativeStartsWith(relative, "binaries/win64/")) {
            file.target_path = "Gameface/" + relative;
            file.target_folder = LowerAscii(relative).find("/ue4ss/") !=
                std::string::npos ? "ue4ss" : "win64";
            file.wrap_modloader = false;
            continue;
        }
        if (RelativeStartsWith(relative, "ue4ss/")) {
            file.target_path = win64_root + "/" + relative;
            file.target_folder = "ue4ss";
            file.wrap_modloader = false;
            continue;
        }

        std::string matched_win64;
        bool matched_win64_bundle = false;
        for (const auto& directory : win64_directories) {
            if (IsUnderRelativeDirectory(parent, directory)) {
                matched_win64 = directory;
                matched_win64_bundle = true;
                break;
            }
        }
        if (matched_win64_bundle && !is_pak_asset) {
            const std::string suffix = matched_win64.empty()
                ? relative
                : relative.substr(matched_win64.size() + 1);
            file.target_path = win64_root + "/" + suffix;
            file.target_folder =
                LowerAscii(suffix).rfind("ue4ss/", 0) == 0
                ? "ue4ss"
                : "win64";
            file.wrap_modloader = false;
            continue;
        }

        std::string matched_enabled;
        bool matched_enabled_bundle = false;
        for (const auto& directory : enabled_directories) {
            if (IsUnderRelativeDirectory(parent, directory)) {
                matched_enabled = directory;
                matched_enabled_bundle = true;
                break;
            }
        }
        if (matched_enabled_bundle && !is_pak_asset && !is_win64_file) {
            const std::string folder = matched_enabled.empty()
                ? SanitizeFolderName(mod_name)
                : SanitizeFolderName(RelativeBaseName(matched_enabled));
            const std::string suffix = matched_enabled.empty()
                ? relative
                : relative.substr(matched_enabled.size() + 1);
            file.target_path = ue4ss_mods + "/" + folder + "/" + suffix;
            file.target_folder = "ue4ss";
            file.wrap_modloader = false;
            continue;
        }

        std::string matched_scripts_root;
        bool matched_scripts = false;
        for (const auto& root : scripts_roots) {
            if (IsUnderRelativeDirectory(parent, root)) {
                matched_scripts_root = root;
                matched_scripts = true;
                break;
            }
        }
        if (matched_scripts && !is_pak_asset && !is_win64_file) {
            const std::string folder = matched_scripts_root.empty()
                ? SanitizeFolderName(mod_name)
                : SanitizeFolderName(
                      RelativeBaseName(matched_scripts_root)
                  );
            const std::string suffix = matched_scripts_root.empty()
                ? relative
                : relative.substr(matched_scripts_root.size() + 1);
            file.target_path = ue4ss_mods + "/" + folder + "/" + suffix;
            file.target_folder = "ue4ss";
            file.wrap_modloader = false;
            continue;
        }

        if (is_win64_file) {
            file.target_path = win64_root + "/" + base;
            file.target_folder = "win64";
            file.wrap_modloader = false;
            continue;
        }
        if (is_pak_asset) {
            file.target_path = paks_root + "/~mods/" + base;
            file.target_folder = "pak";
            file.wrap_modloader = false;
            continue;
        }
        if (extension == "lua") {
            file.target_path = ue4ss_mods + "/" +
                SanitizeFolderName(mod_name) + "/Scripts/" + base;
            file.target_folder = "ue4ss";
            file.wrap_modloader = false;
            continue;
        }
        if (extension == "dll") {
            file.target_path = ue4ss_mods + "/" +
                SanitizeFolderName(mod_name) + "/" + base;
            file.target_folder = "ue4ss";
            file.wrap_modloader = false;
            AddModWarning(
                warnings,
                base + " 是 C++ UE4SS 模组，可能需要在 ue4ss/Mods/mods.txt 中手动启用。"
            );
            continue;
        }

        file.target_path = relative;
        file.target_folder = "game";
        file.wrap_modloader = false;
    }
}

void ApplyGameModRules(
    std::vector<ModFilePlan>& files,
    const std::string& game_type,
    const std::string& mod_name,
    std::vector<std::string>& warnings
) {
    if (IsGta5Game(game_type)) {
        ApplyGta5ModRules(files, mod_name, warnings);
    } else if (IsUnrealDefinitiveGame(game_type)) {
        ApplyUnrealDefinitiveModRules(files, mod_name, warnings);
    }
}

std::string DetermineModType(const std::vector<ModFilePlan>& files) {
    std::set<std::string> kinds;
    for (const auto& file : files) {
        const std::string folder = LowerAscii(file.target_folder);
        if (folder == "modloader") {
            kinds.insert("ModLoader");
        } else if (folder == "cleo") {
            kinds.insert("CLEO");
        } else if (folder == "plugins") {
            kinds.insert("ASI");
        } else if (folder == "scripts") {
            kinds.insert("Scripts");
        } else if (folder == "dlc") {
            kinds.insert("DLC");
        } else if (folder == "pak") {
            kinds.insert("PAK");
        } else if (folder == "ue4ss") {
            kinds.insert("UE4SS");
        } else if (folder == "win64") {
            kinds.insert("UE4SS");
        } else if (folder == "mods") {
            kinds.insert("OpenIV");
        } else if (folder == "lml") {
            kinds.insert("LML");
        } else if (folder == "menyoostuff") {
            kinds.insert("Menyoo");
        } else if (folder == "eup") {
            kinds.insert("EUP");
        } else if (folder == "scripthookvdotnet") {
            kinds.insert("Scripts");
        } else if (
            file.target_folder == "game" ||
            file.target_folder == "gameRoot"
        ) {
            kinds.insert("Root");
        } else if (file.target_folder == "xbase") {
            kinds.insert("XBase");
        } else if (
            file.target_folder == "update" ||
            file.target_folder == "packages"
        ) {
            kinds.insert("Resources");
        }
    }
    if (kinds.empty()) {
        return "Mixed";
    }
    if (kinds.size() == 1) {
        return *kinds.begin();
    }
    return "Mixed";
}

std::string ComputeModOpenPath(
    const std::vector<ModFilePlan>& files,
    const std::string& mod_name
) {
    for (const auto& file : files) {
        if (file.target_path.rfind("XBase/Mods/", 0) == 0) {
            const std::string rest = file.target_path.substr(11);
            const auto slash = rest.find('/');
            const std::string base = slash == std::string::npos
                ? rest
                : rest.substr(0, slash);
            if (!base.empty()) {
                return "XBase/Mods/" + base;
            }
        }
    }
    for (const auto& file : files) {
        if (file.target_folder == "dlc") {
            const auto marker = file.target_path.find("dlcpacks/");
            if (marker != std::string::npos) {
                const auto end = file.target_path.find('/', marker + 9);
                return end == std::string::npos
                    ? file.target_path
                    : file.target_path.substr(0, end);
            }
        }
    }
    for (const auto& file : files) {
        if (file.target_folder == "ue4ss") {
            const std::string marker = "Gameface/Binaries/Win64/ue4ss/Mods/";
            if (file.target_path.rfind(marker, 0) == 0) {
                const std::string rest = file.target_path.substr(marker.size());
                const auto slash = rest.find('/');
                return marker + (slash == std::string::npos
                    ? rest
                    : rest.substr(0, slash));
            }
        }
    }
    for (const auto& file : files) {
        if (file.target_folder == "pak") {
            const std::string lower = LowerAscii(file.target_path);
            if (lower.rfind(
                    "gameface/content/paks/logicmods/",
                    0
                ) == 0) {
                return "Gameface/Content/Paks/LogicMods";
            }
            return "Gameface/Content/Paks/~mods";
        }
    }
    for (const auto& file : files) {
        if (file.target_folder == "mods") {
            return "mods";
        }
        if (file.target_folder == "lml") {
            return "lml";
        }
    }
    for (const auto& file : files) {
        if (file.target_folder == "modloader") {
            return "modloader/[G2M] " + SanitizeFolderName(mod_name);
        }
    }
    for (const auto& file : files) {
        if (file.target_folder == "scripts") {
            return "scripts";
        }
        if (file.target_folder == "plugins") {
            return "plugins";
        }
        if (file.target_folder == "cleo") {
            return "cleo";
        }
    }
    return {};
}

bool ExtractZipArchive(
    const std::filesystem::path& archive,
    const std::filesystem::path& destination
) {
    std::wstring command = L"tar.exe -xf \"" + archive.wstring() +
        L"\" -C \"" + destination.wstring() + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        nullptr,
        buffer.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &process
    );
    if (!created) {
        return false;
    }
    WaitForSingleObject(process.hProcess, 120000);
    DWORD exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return exit_code == 0;
}

std::filesystem::path DetectImportRoot(
    const std::filesystem::path& root
) {
    std::vector<std::filesystem::path> directories;
    int file_count = 0;
    std::error_code error;
    std::filesystem::directory_iterator iterator(root, error);
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end) {
        std::error_code status_error;
        if (std::filesystem::is_directory(iterator->path(), status_error)) {
            directories.push_back(iterator->path());
        } else if (
            std::filesystem::is_regular_file(iterator->path(), status_error)
        ) {
            ++file_count;
        }
        iterator.increment(error);
    }
    if (file_count == 0 && directories.size() == 1) {
        return directories.front();
    }
    return root;
}

Json ImportMod(const Json& args) {
    const std::string game_type = OptionalStringField(args, "gameType");
    const auto game_root = CanonicalGameRoot(
        ResolveGameRoot(args),
        game_type
    );
    if (!IsExistingDirectory(game_root)) {
        throw KSMHostException("NOT_FOUND", "游戏目录不存在。");
    }
    const std::string source_value = StringField(args, "sourcePath");
    const auto source = PathFromString(source_value);
    std::error_code error;
    if (!std::filesystem::exists(source, error)) {
        throw KSMHostException("NOT_FOUND", "MOD 来源不存在：" + source_value);
    }
    const std::string name_override = OptionalStringField(args, "name");

    ScopedDirectory temp;
    std::filesystem::path working_root;
    std::string source_name_hint;
    if (std::filesystem::is_directory(source, error)) {
        working_root = source;
    } else if (std::filesystem::is_regular_file(source, error)) {
        const std::wstring extension = LowerWide(source.extension().wstring());
        if (extension == L".zip") {
            temp.path = std::filesystem::temp_directory_path() /
                ("xbase-import-" + GenerateModId());
            EnsureDirectory(temp.path);
            temp.active = true;
            if (!ExtractZipArchive(source, temp.path)) {
                throw KSMHostException(
                    "IO_ERROR",
                    "无法解压压缩包（依赖系统 tar.exe）。"
                );
            }
            working_root = DetectImportRoot(temp.path);
        } else {
            static const std::set<std::wstring> kFileModExtensions = {
                L".asi", L".dll", L".ini", L".cs", L".js", L".ts",
                L".cleo", L".csa", L".pak", L".utoc", L".ucas",
                L".lua", L".oiv"
            };
            if (kFileModExtensions.count(extension) == 0) {
                throw KSMHostException(
                    "INVALID_ARGS",
                    "不支持的单文件 MOD 类型：" +
                        ToUtf8(source.filename().wstring()) +
                        "。请选择 .asi、.dll、.ini、.cs、.js、.ts 文件，或改用文件夹 / .zip 导入。"
                );
            }
            temp.path = std::filesystem::temp_directory_path() /
                ("xbase-import-" + GenerateModId());
            EnsureDirectory(temp.path);
            temp.active = true;
            std::error_code copy_error;
            std::filesystem::copy_file(
                source,
                temp.path / source.filename(),
                std::filesystem::copy_options::overwrite_existing,
                copy_error
            );
            if (copy_error) {
                throw KSMHostException(
                    "IO_ERROR",
                    "无法读取 MOD 文件：" + source_value + " (" +
                        copy_error.message() + ")"
                );
            }
            working_root = temp.path;
            source_name_hint = ToUtf8(source.stem().wstring());
        }
    } else {
        throw KSMHostException(
            "INVALID_ARGS",
            "来源必须是文件夹、.zip 压缩包或受支持的单文件 MOD。"
        );
    }

    const OldModManifest manifest = ReadOldModManifest(working_root);
    std::vector<ModFilePlan> files;
    CollectModFiles(working_root, working_root, files);
    if (files.empty()) {
        throw KSMHostException("INVALID_ARGS", "没有可导入的文件。");
    }

    std::string mod_name = manifest.name;
    if (mod_name.empty()) {
        mod_name = name_override;
    }
    if (mod_name.empty()) {
        mod_name = source_name_hint;
    }
    if (mod_name.empty()) {
        mod_name = ToUtf8(working_root.filename().wstring());
    }
    if (mod_name.empty()) {
        mod_name = "Imported Mod";
    }

    if (manifest.present) {
        ApplyManifestMappings(files, manifest, game_type);
    }

    std::vector<std::string> rule_warnings;
    ApplyGameModRules(files, game_type, mod_name, rule_warnings);

    files.erase(
        std::remove_if(
            files.begin(),
            files.end(),
            [](const ModFilePlan& plan) {
                return plan.target_path.empty();
            }
        ),
        files.end()
    );
    if (files.empty()) {
        std::string message = "该 MOD 中没有可安装的文件。";
        if (!rule_warnings.empty()) {
            message += " ";
            for (std::size_t index = 0; index < rule_warnings.size(); ++index) {
                if (index > 0) {
                    message += " ";
                }
                message += rule_warnings[index];
            }
        }
        throw KSMHostException(
            "INVALID_ARGS",
            message
        );
    }

    WrapModloaderTargets(files, mod_name);

    std::set<std::wstring> planned_targets;
    for (const auto& plan : files) {
        if (plan.target_path.empty() ||
            plan.target_path.find("..") != std::string::npos) {
            throw KSMHostException(
                "INVALID_ARGS",
                "非法目标路径：" + plan.target_path
            );
        }
        if (!planned_targets
                 .insert(LowerWide(JoinGamePath(game_root, plan.target_path).wstring()))
                 .second) {
            throw KSMHostException(
                "INVALID_ARGS",
                "多个源文件映射到同一目标：" + plan.target_path
            );
        }
    }

    struct AppliedModFile {
        std::string relative_path;
        std::string target_path;
        std::string target_folder;
        std::filesystem::path storage_path;
        std::filesystem::path backup_path;
        std::string link_mode;
    };

    const std::string mod_id = GenerateModId();
    const auto storage_root =
        LauncherModsDirectory(game_root) / ToWide(mod_id);
    EnsureDirectory(storage_root);
    std::vector<AppliedModFile> applied_files;
    int conflicts = 0;
    int copy_fallbacks = 0;
    const auto rollback_import = [&]() {
        for (auto iterator = applied_files.rbegin();
             iterator != applied_files.rend();
             ++iterator) {
            const auto target = JoinGamePath(game_root, iterator->target_path);
            RemovePathEntry(target);
            RestoreBackup(target, iterator->backup_path);
        }
        std::error_code cleanup_error;
        std::filesystem::remove_all(storage_root, cleanup_error);
    };

    try {
        for (const auto& plan : files) {
            if (plan.relative_path.empty() ||
                plan.relative_path.find("..") != std::string::npos) {
                throw KSMHostException(
                    "INVALID_ARGS",
                    "非法源文件路径：" + plan.relative_path
                );
            }
            const auto storage_file =
                JoinGamePath(storage_root, plan.relative_path);
            EnsureDirectory(storage_file.parent_path());
            std::error_code copy_error;
            std::filesystem::copy_file(
                plan.source_path,
                storage_file,
                std::filesystem::copy_options::overwrite_existing,
                copy_error
            );
            if (copy_error) {
                throw KSMHostException(
                    "IO_ERROR",
                    "无法写入 MOD 存储：" + plan.relative_path + " (" +
                        copy_error.message() + ")"
                );
            }

            const auto target = JoinGamePath(game_root, plan.target_path);
            const bool target_exists = PathEntryExists(target);
            if (target_exists) {
                ++conflicts;
            }
            std::filesystem::path backup;
            const std::string mode =
                LinkStorageFile(storage_file, target, backup);
            if (mode == "copy") {
                ++copy_fallbacks;
            }
            applied_files.push_back(AppliedModFile{
                plan.relative_path,
                plan.target_path,
                plan.target_folder,
                storage_file,
                backup,
                mode
            });
        }
    } catch (...) {
        rollback_import();
        throw;
    }

    Json file_records = Json::array();
    std::set<std::string> link_modes;
    for (const auto& file : applied_files) {
        link_modes.insert(file.link_mode);
        Json entry{
            {"relativePath", file.relative_path},
            {"targetPath", file.target_path},
            {"targetFolder", file.target_folder},
            {"storagePath", ToUtf8(file.storage_path.wstring())},
            {"linkMode", file.link_mode}
        };
        if (!file.backup_path.empty()) {
            entry["backupPath"] = ToUtf8(file.backup_path.wstring());
        }
        file_records.push_back(std::move(entry));
    }
    const std::string link_mode =
        link_modes.size() == 1 ? *link_modes.begin() : "mixed";

    bool requires_modloader = false;
    for (const auto& plan : files) {
        if (plan.target_folder == "modloader") {
            requires_modloader = true;
        }
    }
    std::string mod_type = manifest.type;
    if (mod_type.empty()) {
        mod_type = DetermineModType(files);
    }
    const std::string open_path = ComputeModOpenPath(files, mod_name);

    Json links = Json::array();
    if (manifest.raw.is_object()) {
        const std::string gtamodx =
            JsonStringField(manifest.raw, "gtamodxUrl");
        const std::string github =
            JsonStringField(manifest.raw, "githubUrl");
        if (!gtamodx.empty()) {
            links.push_back(Json{
                {"kind", "gtamodx"}, {"label", "GTAMODX"}, {"url", gtamodx}
            });
        }
        if (!github.empty()) {
            links.push_back(Json{
                {"kind", "github"}, {"label", "GitHub"}, {"url", github}
            });
        }
        if (manifest.raw.contains("links") &&
            manifest.raw.at("links").is_array()) {
            for (const auto& link : manifest.raw.at("links")) {
                links.push_back(link);
            }
        }
    }

    const bool modloader_installed = IsModLoaderInstalled(game_root);
    Json record{
        {"schema", 1},
        {"id", mod_id},
        {"name", mod_name},
        {"version", manifest.version},
        {"author", manifest.author},
        {"description", manifest.description},
        {"type", mod_type},
        {"gameType", game_type},
        {"openPath", open_path},
        {"enabled", true},
        {"requiresModLoader", requires_modloader},
        {"sourcePath", source_value},
        {"installedAt", NowMilliseconds()},
        {"storagePath", ToUtf8(storage_root.wstring())},
        {"linkMode", link_mode},
        {"conflicts", conflicts},
        {"linkFallbacks", copy_fallbacks},
        {"links", std::move(links)},
        {"files", file_records}
    };
    if (manifest.raw.is_object()) {
        for (const char* key : {"prerequisites", "readmePath", "iconBase64", "update"}) {
            if (manifest.raw.contains(key)) {
                record[key] = manifest.raw.at(key);
            }
        }
    }

    const auto record_directory = LauncherRecordsDirectory(game_root);
    EnsureDirectory(record_directory);
    const auto record_path = record_directory / (ToWide(mod_id) + L".json");
    {
        std::ofstream stream(
            record_path,
            std::ios::binary | std::ios::trunc
        );
        if (stream) {
            stream << record.dump(2);
            stream.close();
        }
        if (!stream) {
            rollback_import();
            std::error_code record_cleanup_error;
            std::filesystem::remove(record_path, record_cleanup_error);
            throw KSMHostException(
                "IO_ERROR",
                "无法写入 MOD 配置文件。"
            );
        }
    }

    std::vector<std::string> warnings = rule_warnings;
    if (conflicts > 0) {
        AddModWarning(
            warnings,
            "有 " + std::to_string(conflicts) +
            " 个文件与游戏目录中已有文件冲突，原文件已备份并在卸载时恢复。"
        );
    }
    if (copy_fallbacks > 0) {
        AddModWarning(
            warnings,
            "有 " + std::to_string(copy_fallbacks) +
            " 个文件无法创建软链接或硬链接，已退化为复制；卸载后不会自动同步改动。"
        );
    }
    if (requires_modloader && !modloader_installed) {
        AddModWarning(
            warnings,
            "未检测到 ModLoader（scripts/modloader.asi），依赖 modloader 的资源可能不会加载。"
        );
    }
    if (IsGta5Game(game_type)) {
        const bool has_mods_target = std::any_of(
            files.begin(),
            files.end(),
            [](const ModFilePlan& plan) {
                return plan.target_folder == "mods";
            }
        );
        if (has_mods_target) {
            AddModWarning(
                warnings,
                "mods/ 目录需要 OpenIV 与对应 ASI Loader 才会生效，请确认已安装 OpenIV。"
            );
        }
    }
    Json warning_json = Json::array();
    for (const auto& warning : warnings) {
        warning_json.push_back(warning);
    }

    return Json{
        {"id", mod_id},
        {"name", mod_name},
        {"type", mod_type},
        {"gameType", game_type},
        {"openPath", open_path},
        {"fileCount", static_cast<int>(files.size())},
        {"conflicts", conflicts},
        {"requiresModLoader", requires_modloader},
        {"modLoaderInstalled", modloader_installed},
        {"recordPath", ToUtf8(record_path.wstring())},
        {"storagePath", ToUtf8(storage_root.wstring())},
        {"linkMode", link_mode},
        {"copyFallbacks", copy_fallbacks},
        {"warnings", std::move(warning_json)}
    };
}

bool GetProcessExitCode(DWORD pid, DWORD& exit_code, bool& still_active) {
    exit_code = 0;
    still_active = false;
    if (pid == 0) {
        return false;
    }
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return false;
    }
    DWORD code = 0;
    const bool ok = GetExitCodeProcess(process, &code) != 0;
    CloseHandle(process);
    if (!ok) {
        return false;
    }
    exit_code = code;
    still_active = (code == STILL_ACTIVE);
    return true;
}

Json GameProcessInfo(const Json& args) {
    const DWORD pid = static_cast<DWORD>(OptionalIntField(args, "pid", 0));
    DWORD exit_code = 0;
    bool still_active = false;
    const bool known = GetProcessExitCode(pid, exit_code, still_active);
    const bool alive = known && still_active;
    const bool exited = known && !still_active;
    return Json{
        {"pid", static_cast<long long>(pid)},
        {"known", known},
        {"alive", alive},
        {"exited", exited},
        {"crashed", exited && exit_code != 0},
        {"exitCode", static_cast<long long>(exit_code)}
    };
}

Json TerminateGame(const Json& args) {
    const DWORD pid = static_cast<DWORD>(OptionalIntField(args, "pid", 0));
    bool terminated = false;
    if (pid != 0) {
        HANDLE process = OpenProcess(
            PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            pid);
        if (process) {
            terminated = TerminateProcess(process, 1) != FALSE;
            WaitForSingleObject(process, 3000);
            CloseHandle(process);
        }
    }
    DWORD exit_code = 0;
    bool still_active = false;
    const bool known = GetProcessExitCode(pid, exit_code, still_active);
    return Json{
        {"pid", static_cast<long long>(pid)},
        {"terminated", terminated},
        {"alive", known && still_active}
    };
}

Json EnsureDirectoryCommand(const Json& args) {
    const auto path = PathFromString(StringField(args, "path"));
    const bool existed = PathEntryExists(path);
    EnsureDirectory(path);
    return Json{
        {"path", ToUtf8(path.wstring())},
        {"created", !existed && PathEntryExists(path)}
    };
}

Json CollectCrashLog(const Json& args) {
    const std::string game_type = OptionalStringField(args, "gameType");
    const auto game_root = CanonicalGameRoot(ResolveGameRoot(args), game_type);
    const DWORD pid = static_cast<DWORD>(OptionalIntField(args, "pid", 0));
    DWORD exit_code = 0;
    bool still_active = false;
    GetProcessExitCode(pid, exit_code, still_active);

    std::vector<std::string> dumps;
    const auto collect_dumps = [&dumps](const std::filesystem::path& dir) {
        if (!IsExistingDirectory(dir)) {
            return;
        }
        std::error_code ec;
        for (auto it = std::filesystem::directory_iterator(dir, ec);
             it != std::filesystem::directory_iterator();
             it.increment(ec)) {
            if (ec) {
                break;
            }
            if (!it->is_regular_file()) {
                continue;
            }
            if (LowerWide(it->path().extension().wstring()) == L".dmp") {
                dumps.push_back(ToUtf8(it->path().wstring()));
            }
        }
    };
    collect_dumps(game_root / L"crashdumps");
    wchar_t local_appdata[32768]{};
    const DWORD len = GetEnvironmentVariableW(
        L"LOCALAPPDATA", local_appdata,
        static_cast<DWORD>(std::size(local_appdata)));
    if (len > 0 && len < std::size(local_appdata)) {
        collect_dumps(
            std::filesystem::path(std::wstring(local_appdata, len)) / L"CrashDumps");
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char stamp[32]{};
    std::snprintf(stamp, sizeof(stamp), "%04d%02d%02d-%02d%02d%02d",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    const auto records = LauncherRecordsDirectory(game_root);
    EnsureDirectory(records);
    const auto log_path =
        records / ToWide(std::string("crash-") + stamp + ".log");
    std::ofstream out(log_path, std::ios::binary | std::ios::trunc);
    out << "XBase Launcher - game crash report\n";
    out << "time=" << stamp << "\n";
    out << "gameRoot=" << ToUtf8(game_root.wstring()) << "\n";
    out << "pid=" << pid << "\n";
    out << "exitCode=" << exit_code << "\n";
    out << "dumps=" << dumps.size() << "\n";
    for (const auto& dump : dumps) {
        out << "  " << dump << "\n";
    }
    out.close();

    return Json{
        {"path", ToUtf8(log_path.wstring())},
        {"exitCode", static_cast<long long>(exit_code)},
        {"dumps", dumps}
    };
}

Json ReadRuntimeConfig(const Json& args) {
    const std::string game_type = OptionalStringField(args, "gameType");
    const auto game_root = CanonicalGameRoot(ResolveGameRoot(args), game_type);
    const auto path = game_root / L"XBase" / L"Library" / L"config.json";
    Json config = Json::object();
    const bool exists = IsExistingFile(path);
    if (exists) {
        if (const auto parsed = ParseJsonObject(ReadFileText(path))) {
            config = *parsed;
        }
    }
    return Json{
        {"path", ToUtf8(path.wstring())},
        {"exists", exists},
        {"config", config}
    };
}

Json WriteRuntimeConfig(const Json& args) {
    const std::string game_type = OptionalStringField(args, "gameType");
    const auto game_root = CanonicalGameRoot(ResolveGameRoot(args), game_type);
    const auto path = game_root / L"XBase" / L"Library" / L"config.json";
    EnsureDirectory(path.parent_path());
    Json config = args.contains("config") ? args.at("config") : Json::object();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << config.dump(2) << "\n";
    out.close();
    return Json{
        {"path", ToUtf8(path.wstring())},
        {"ok", true}
    };
}

namespace {

// 复制前置文件到游戏目录；已存在则先备份为 *.xbasebak（与 MOD 安装一致的备份策略）。
bool CopyPrereqFileWithBackup(
    const std::filesystem::path& source,
    const std::filesystem::path& target
) {
    if (!IsExistingFile(source)) {
        return false;
    }
    EnsureDirectory(target.parent_path());
    if (PathEntryExists(target)) {
        const auto backup = UniqueBackupPath(target);
        std::error_code backup_error;
        std::filesystem::rename(target, backup, backup_error);
        if (backup_error) {
            std::error_code copy_backup_error;
            std::filesystem::copy_file(
                target,
                backup,
                std::filesystem::copy_options::overwrite_existing,
                copy_backup_error);
        }
    }
    std::error_code copy_error;
    std::filesystem::copy_file(
        source,
        target,
        std::filesystem::copy_options::overwrite_existing,
        copy_error);
    return !copy_error;
}

} // namespace

// 参照老版 Tauri 的 game_prerequisites：从内置 resources/modules/*.zip 解压，
// 按各类前置的文件映射铺到游戏目录（asiloader/modloader/cleo/cleo_redux/silentpatch/d3d8to9）。
// 返回是否由 zip 资源处理（true 表示已尝试，不存在的文件按映射自然跳过）。
bool InstallPrereqFromZip(
    const std::string& key,
    const std::string& family,
    const std::filesystem::path& game_root,
    int& copied_files
) {
    const auto modules = LauncherDirectory() / L"resources" / L"modules";
    const std::string k = LowerAscii(key);
    const std::string fam = LowerAscii(family);
    std::filesystem::path archive;
    if (k == "asiloader") {
        archive = modules / L"ASILoader.zip";
    } else if (k == "d3d8to9") {
        archive = modules / L"D3D8to9.zip";
    } else if (k == "modloader") {
        archive = modules / L"ModLoader.zip";
    } else if (k == "cleo") {
        archive = modules / L"CLEO" /
            (fam == "gtaiii" ? L"III.zip" : fam == "gtavc" ? L"VC.zip" : L"SA.zip");
    } else if (k == "cleo_redux") {
        archive = modules / L"CLEO" / L"Redux.zip";
    } else if (k == "silentpatch") {
        archive = modules / L"SilentPatch" /
            (fam == "gtaiii" ? L"III.zip" : fam == "gtavc" ? L"VC.zip" : L"SA.zip");
    } else {
        return false;
    }
    if (!IsExistingFile(archive)) {
        return false;
    }
    const auto temp =
        std::filesystem::temp_directory_path() / ("xbase-prereq-" + GenerateModId());
    EnsureDirectory(temp);
    const bool extracted = ExtractZipArchive(archive, temp);
    if (extracted) {
        std::error_code walk_error;
        for (auto it = std::filesystem::recursive_directory_iterator(temp, walk_error);
             it != std::filesystem::recursive_directory_iterator();
             it.increment(walk_error)) {
            if (walk_error) {
                break;
            }
            if (!it->is_regular_file()) {
                continue;
            }
            std::error_code rel_error;
            const std::string rel =
                std::filesystem::relative(it->path(), temp, rel_error).generic_string();
            if (rel_error) {
                continue;
            }
            const std::string lower = LowerAscii(rel);
            const std::string base =
                std::filesystem::path(rel).filename().generic_string();
            std::vector<std::string> targets;
            const auto ends_with = [&lower](const char* suffix) {
                const std::string s(suffix);
                return lower.size() >= s.size() &&
                    lower.compare(lower.size() - s.size(), s.size(), s) == 0;
            };
            if (k == "asiloader") {
                if (lower == "dinput8.dll") targets = {"dinput8.dll"};
            } else if (k == "d3d8to9") {
                if (lower == "d3d8.dll") targets = {"d3d8.dll"};
            } else if (k == "modloader") {
                if (lower == "modloader.asi") {
                    targets = {"scripts/modloader.asi"};
                } else if (lower.rfind("modloader/", 0) == 0) {
                    targets = {rel};
                }
            } else if (k == "cleo") {
                if (ends_with(".asi")) {
                    targets = {"plugins/" + base};
                } else if (lower.rfind("cleo/", 0) == 0) {
                    const std::string rem = rel.substr(5);
                    targets = {"CLEO/" + rem, "plugins/CLEO/" + rem};
                } else {
                    targets = {rel};
                }
            } else if (k == "cleo_redux") {
                if (lower == "cleo_redux.asi") {
                    targets = {"plugins/cleo_redux.asi"};
                } else if (lower.rfind("cleo/", 0) == 0) {
                    const std::string rem = rel.substr(5);
                    targets = {"CLEO/" + rem, "plugins/CLEO/" + rem};
                }
            } else if (k == "silentpatch") {
                if (ends_with(".asi") || ends_with(".ini")) {
                    targets = {"scripts/" + base};
                } else if (lower.rfind("data/", 0) == 0) {
                    targets = {"scripts/modloader/[G2M] SilentPatch/" + rel};
                }
            }
            for (const auto& target : targets) {
                if (CopyPrereqFileWithBackup(it->path(), game_root / ToWide(target))) {
                    ++copied_files;
                }
            }
        }
    }
    std::error_code remove_error;
    std::filesystem::remove_all(temp, remove_error);
    return true;
}

Json InstallPrerequisites(const Json& args) {
    const std::string game_type = args.value("gameType", std::string());
    const auto game_root = CanonicalGameRoot(ResolveGameRoot(args), game_type);
    const std::string family = LowerAscii(game_type);
    // 打包前置根：<launcher>\prerequisites\<family>\<key>\，每个 key 目录内的相对结构会原样铺到游戏根目录。
    // 例如 prerequisites\gtavc\asiloader\dinput8.dll -> <game>\dinput8.dll
    //      prerequisites\gtavc\modloader\scripts\modloader.asi -> <game>\scripts\modloader.asi
    const auto prereq_root =
        LauncherDirectory() / L"prerequisites" / ToWide(family);

    std::vector<std::string> installed;
    std::vector<std::string> missing;
    int copied_files = 0;

    const Json keys = (args.contains("keys") && args.at("keys").is_array())
        ? args.at("keys")
        : Json::array();
    for (const auto& key_value : keys) {
        if (!key_value.is_string()) {
            continue;
        }
        const std::string key = key_value.get<std::string>();
        if (InstallPrereqFromZip(key, family, game_root, copied_files)) {
            installed.push_back(key);
            continue;
        }
        const auto source = prereq_root / ToWide(key);
        if (!IsExistingDirectory(source)) {
            missing.push_back(key);
            continue;
        }
        std::error_code ec;
        std::filesystem::recursive_directory_iterator it(source, ec);
        const std::filesystem::recursive_directory_iterator end;
        if (ec) {
            missing.push_back(key);
            continue;
        }
        for (; it != end && !ec; it.increment(ec)) {
            const auto& entry = *it;
            const auto relative =
                std::filesystem::relative(entry.path(), source, ec);
            if (ec) {
                break;
            }
            if (entry.is_directory()) {
                std::error_code create_ec;
                std::filesystem::create_directories(game_root / relative, create_ec);
            } else if (entry.is_regular_file()) {
                if (entry.path().filename() == L"package.json") {
                    continue;  // 清单仅用于识别，不铺到游戏根目录
                }
                const auto target = game_root / relative;
                std::error_code create_ec;
                if (!target.parent_path().empty()) {
                    std::filesystem::create_directories(
                        target.parent_path(), create_ec);
                }
                std::error_code copy_ec;
                std::filesystem::copy_file(
                    entry.path(),
                    target,
                    std::filesystem::copy_options::overwrite_existing,
                    copy_ec);
                if (!copy_ec) {
                    ++copied_files;
                }
            }
        }
        installed.push_back(key);
    }

    return Json{
        {"installed", installed},
        {"missing", missing},
        {"copiedFiles", copied_files},
        {"prerequisiteRoot", ToUtf8(prereq_root.wstring())},
        {"gameRoot", ToUtf8(game_root.wstring())}
    };
}

Json RemoveMod(const Json& args) {
    const auto game_root = CanonicalGameRoot(
        ResolveGameRoot(args),
        OptionalStringField(args, "gameType")
    );
    const std::string id = StringField(args, "id");
    if (id.find("..") != std::string::npos || id.find('/') != std::string::npos ||
        id.find('\\') != std::string::npos) {
        throw KSMHostException("INVALID_ARGS", "非法 MOD 标识：" + id);
    }
    auto record_path =
        LauncherRecordsDirectory(game_root) / (ToWide(id) + L".json");
    if (!IsExistingFile(record_path)) {
        record_path =
            LauncherModsDirectory(game_root) / (ToWide(id) + L".json");
    }
    if (!IsExistingFile(record_path)) {
        throw KSMHostException("NOT_FOUND", "未找到 MOD 记录：" + id);
    }
    const auto parsed = ParseJsonObject(ReadFileText(record_path));
    int removed = 0;
    int restored = 0;
    if (parsed && parsed->contains("files") && parsed->at("files").is_array()) {
        for (const auto& file : parsed->at("files")) {
            if (!file.is_object()) {
                continue;
            }
            const std::string target = JsonStringField(file, "targetPath");
            if (target.empty() || target.find("..") != std::string::npos) {
                continue;
            }
            const auto absolute_target = JoinGamePath(game_root, target);
            if (!IsPathWithin(absolute_target, game_root)) {
                continue;
            }
            if (PathEntryExists(absolute_target)) {
                RemovePathEntry(absolute_target);
                ++removed;
            }
            const std::string backup_value =
                JsonStringField(file, "backupPath");
            if (!backup_value.empty()) {
                const auto backup = PathFromString(backup_value);
                if (IsPathWithin(backup, game_root) &&
                    PathEntryExists(backup)) {
                    RestoreBackup(absolute_target, backup);
                    ++restored;
                }
            }
            auto parent = absolute_target.parent_path();
            while (
                parent != game_root &&
                parent.string().size() > game_root.string().size()
            ) {
                std::error_code empty_error;
                if (!std::filesystem::is_directory(parent, empty_error) ||
                    empty_error ||
                    !std::filesystem::is_empty(parent, empty_error) ||
                    empty_error) {
                    break;
                }
                std::filesystem::remove(parent, empty_error);
                if (empty_error) {
                    break;
                }
                parent = parent.parent_path();
            }
        }
    }

    bool storage_removed = false;
    if (parsed) {
        const std::string storage_value =
            JsonStringField(*parsed, "storagePath");
        if (!storage_value.empty()) {
            const auto storage = PathFromString(storage_value);
            std::error_code relative_error;
            const auto relative = std::filesystem::relative(
                storage,
                LauncherModsDirectory(game_root),
                relative_error
            );
            const bool owns_storage =
                !relative_error && !relative.empty() &&
                *relative.begin() == ToWide(id) &&
                IsPathWithin(storage, LauncherModsDirectory(game_root));
            if (owns_storage && IsExistingDirectory(storage)) {
                std::error_code storage_error;
                storage_removed =
                    std::filesystem::remove_all(storage, storage_error) > 0 &&
                    !storage_error;
            }
        }
    }

    std::error_code error;
    std::filesystem::remove(record_path, error);
    return Json{
        {"removed", true},
        {"fileCount", removed},
        {"restoredBackups", restored},
        {"storageRemoved", storage_removed}
    };
}

Json RevealPath(const KSMPluginContext& context, const Json& args) {
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The shell service is not available."
        );
    }
    const std::string value = OptionalStringField(args, "path");
    if (value.empty()) {
        throw KSMHostException("INVALID_ARGS", "path is required.");
    }
    const auto target = PathFromString(value);
    std::error_code error;
    bool opened = false;
    if (std::filesystem::is_directory(target, error)) {
        opened = context.host_services->OpenPath(value);
    } else if (std::filesystem::is_regular_file(target, error)) {
        opened = context.host_services->ShowInFolder(value);
    } else {
        throw KSMHostException("NOT_FOUND", "路径不存在：" + value);
    }
    if (!opened) {
        throw KSMHostException("IO_ERROR", "无法打开目录：" + value);
    }
    return Json{{"ok", true}};
}

Json PickModArchive(const KSMPluginContext& context) {
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The file picker service is not available."
        );
    }
    const auto path = context.host_services->PickFilePath({".zip"});
    return Json{{"path", path ? Json(*path) : Json(nullptr)}};
}

Json PickModFile(const KSMPluginContext& context) {
    if (!context.host_services) {
        throw KSMHostException(
            "NOT_SUPPORTED",
            "The file picker service is not available."
        );
    }
    const auto path = context.host_services->PickFilePath(
        {".zip", ".asi", ".dll", ".ini", ".cs", ".js", ".ts",
         ".cleo", ".csa", ".pak", ".utoc", ".ucas", ".lua", ".oiv"}
    );
    return Json{{"path", path ? Json(*path) : Json(nullptr)}};
}

std::string FileExtensionLower(const std::string& path) {
    const auto slash = path.find_last_of('/');
    const std::string name =
        slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos) {
        return {};
    }
    return LowerAscii(name.substr(dot + 1));
}

Json ScanModSource(const Json& args) {
    const std::string source_value = StringField(args, "sourcePath");
    const std::string game_type = OptionalStringField(args, "gameType");
    const auto root = PathFromString(source_value);
    if (!IsExistingDirectory(root)) {
        throw KSMHostException("NOT_FOUND", "MOD 目录不存在：" + source_value);
    }
    std::vector<ModFilePlan> files;
    CollectModFiles(root, root, files);
    std::vector<std::string> rule_warnings;
    ApplyGameModRules(
        files,
        game_type,
        ToUtf8(root.filename().wstring()),
        rule_warnings
    );
    files.erase(
        std::remove_if(
            files.begin(),
            files.end(),
            [](const ModFilePlan& plan) {
                return plan.target_path.empty();
            }
        ),
        files.end()
    );
    Json file_entries = Json::array();
    for (const auto& plan : files) {
        std::error_code size_error;
        const auto size =
            std::filesystem::file_size(plan.source_path, size_error);
        file_entries.push_back(Json{
            {"relativePath", plan.relative_path},
            {"extension", FileExtensionLower(plan.relative_path)},
            {"size", size_error ? 0 : static_cast<long long>(size)},
            {"suggestedInstallTo", plan.target_path},
            {"targetFolder", plan.target_folder},
        });
    }
    std::string readme;
    {
        std::error_code error;
        std::filesystem::directory_iterator iterator(root, error);
        const std::filesystem::directory_iterator end;
        while (!error && iterator != end) {
            std::error_code status_error;
            if (std::filesystem::is_regular_file(
                    iterator->path(),
                    status_error) &&
                EndsWithLower(
                    ToUtf8(iterator->path().filename().wstring()),
                    ".md")) {
                readme = ToUtf8(iterator->path().wstring());
                break;
            }
            iterator.increment(error);
        }
    }
    Json manifest = Json::object();
    bool has_manifest = false;
    if (const auto parsed = ParseJsonObject(ReadFileText(root / L"modx.json"))) {
        manifest = *parsed;
        has_manifest = true;
    }
    Json xbase_manifest = Json::object();
    bool has_xbase_manifest = false;
    if (const auto parsed = ParseJsonObject(ReadFileText(root / L"package.json"))) {
        xbase_manifest = *parsed;
        has_xbase_manifest = true;
    }
    Json warning_json = Json::array();
    for (const auto& warning : rule_warnings) {
        warning_json.push_back(warning);
    }
    return Json{
        {"root", ToUtf8(root.wstring())},
        {"name", ToUtf8(root.filename().wstring())},
        {"files", std::move(file_entries)},
        {"fileCount", static_cast<int>(files.size())},
        {"warnings", std::move(warning_json)},
        {"readmePath", readme},
        {"hasManifest", has_manifest},
        {"hasXbaseManifest", has_xbase_manifest},
        {"xbaseManifest", std::move(xbase_manifest)},
        {"manifest", manifest},
    };
}

Json WriteModManifest(const Json& args) {
    const std::string source_value = StringField(args, "sourcePath");
    const auto root = PathFromString(source_value);
    if (!IsExistingDirectory(root)) {
        throw KSMHostException("NOT_FOUND", "MOD 目录不存在：" + source_value);
    }
    if (!args.contains("manifest") || !args.at("manifest").is_object()) {
        throw KSMHostException("INVALID_ARGS", "缺少 manifest 数据。");
    }
    Json manifest = args.at("manifest");
    if (!manifest.contains("files") || !manifest.at("files").is_array()) {
        throw KSMHostException(
            "INVALID_ARGS",
            "manifest.files 必须是数组。"
        );
    }
    Json normalized = Json::array();
    for (const auto& entry : manifest.at("files")) {
        if (!entry.is_object()) {
            continue;
        }
        const std::string path = TrimSlashes(
            NormalizeSlashes(JsonStringField(entry, "path"))
        );
        std::string install = JsonStringField(entry, "installTo");
        if (install.empty()) {
            install = JsonStringField(entry, "install_to");
        }
        install = TrimSlashes(NormalizeSlashes(install));
        if (path.empty() || install.empty()) {
            continue;
        }
        Json item{{"path", path}, {"installTo", install}};
        if (entry.contains("games") && entry.at("games").is_array() &&
            !entry.at("games").empty()) {
            item["games"] = entry.at("games");
        }
        normalized.push_back(std::move(item));
    }
    if (normalized.empty()) {
        throw KSMHostException("INVALID_ARGS", "没有有效的文件映射。");
    }

    const std::string manifest_type = JsonStringField(manifest, "type");
    const bool is_xbase = LowerAscii(manifest_type) == "xbase";
    if (is_xbase) {
        std::string base_name;
        std::string required_version;
        const auto xbase = manifest.find("xbase");
        if (xbase != manifest.end() && xbase->is_object()) {
            base_name = JsonStringField(*xbase, "baseName");
            required_version = JsonStringField(*xbase, "engines");
        }
        if (base_name.empty()) {
            base_name = SanitizeFolderName(JsonStringField(manifest, "name"));
        }
        if (base_name.empty()) {
            base_name = "mod";
        }

        const auto package_path = root / L"package.json";
        Json package = Json::object();
        if (const auto existing = ParseJsonObject(ReadFileText(package_path))) {
            package = *existing;
        }
        const std::string name = JsonStringField(manifest, "name");
        const std::string version = JsonStringField(manifest, "version");
        const std::string author = JsonStringField(manifest, "author");
        const std::string description = JsonStringField(manifest, "description");
        if (!name.empty()) {
            package["name"] = name;
        }
        if (!version.empty()) {
            package["version"] = version;
        }
        if (!author.empty()) {
            package["author"] = author;
        }
        if (!description.empty()) {
            package["description"] = description;
        }
        Json engines = Json::object();
        if (package.contains("engines") && package.at("engines").is_object()) {
            engines = package.at("engines");
        }
        if (!required_version.empty()) {
            engines["xbase"] = required_version;
        }
        if (!engines.empty()) {
            package["engines"] = engines;
        }
        std::ofstream package_stream(
            package_path,
            std::ios::binary | std::ios::trunc
        );
        if (!package_stream) {
            throw KSMHostException(
                "IO_ERROR",
                "无法写入 XBase package.json。"
            );
        }
        package_stream << package.dump(2);
        package_stream.close();

        bool has_package_entry = false;
        for (const auto& entry : normalized) {
            if (LowerAscii(JsonStringField(entry, "path")) == "package.json") {
                has_package_entry = true;
                break;
            }
        }
        if (!has_package_entry) {
            normalized.push_back(Json{
                {"path", "package.json"},
                {"installTo", "XBase/Mods/" + base_name + "/package.json"},
            });
        }
    }
    manifest["files"] = std::move(normalized);

    std::filesystem::path out = root / L"modx.json";
    const std::string output = OptionalStringField(args, "outputPath");
    if (!output.empty()) {
        out = PathFromString(output);
    }
    EnsureDirectory(out.parent_path());
    const std::string text = manifest.dump(2);
    std::ofstream stream(out, std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw KSMHostException("IO_ERROR", "无法写入 modx.json。");
    }
    stream << text;
    stream.close();
    return Json{
        {"path", ToUtf8(out.wstring())},
        {"manifest", manifest},
        {"content", text},
    };
}

bool RunHiddenProcess(const std::wstring& command, DWORD timeout_ms) {
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    const BOOL created = CreateProcessW(
        nullptr,
        buffer.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &process
    );
    if (!created) {
        return false;
    }
    WaitForSingleObject(process.hProcess, timeout_ms);
    DWORD exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return exit_code == 0;
}

Json PackageMod(const Json& args) {
    const std::string source_value = StringField(args, "sourcePath");
    const auto root = PathFromString(source_value);
    if (!IsExistingDirectory(root)) {
        throw KSMHostException("NOT_FOUND", "MOD 目录不存在：" + source_value);
    }
    std::filesystem::path out;
    const std::string output = OptionalStringField(args, "outputPath");
    if (!output.empty()) {
        out = PathFromString(output);
    } else {
        std::string folder = ToUtf8(root.filename().wstring());
        if (folder.empty()) {
            folder = "mod";
        }
        out = root.parent_path() /
            (ToWide(SanitizeFolderName(folder)) + L".zip");
    }
    EnsureDirectory(out.parent_path());
    std::error_code remove_error;
    std::filesystem::remove(out, remove_error);
    const std::wstring command = L"tar.exe -a -c -f \"" + out.wstring() +
        L"\" -C \"" + root.wstring() + L"\" .";
    if (!RunHiddenProcess(command, 180000)) {
        throw KSMHostException(
            "IO_ERROR",
            "打包失败（依赖系统 tar.exe）。"
        );
    }
    std::error_code size_error;
    const auto size = std::filesystem::file_size(out, size_error);
    return Json{
        {"path", ToUtf8(out.wstring())},
        {"size", size_error ? 0 : static_cast<long long>(size)},
    };
}

} // namespace

class XBasePlugin final : public KSMPlugin {
public:
    const std::string& Id() const override {
        static const std::string id = "xbase";
        return id;
    }

    std::string Name() const override {
        return "XBase Launcher";
    }

    std::string Description() const override {
        return "GTA6 launcher with VIctory runtime, rendering controls, and XMenu loading.";
    }

    const std::vector<std::string>& Commands() const override {
        static const std::vector<std::string> commands = {
            kInspectCommand,
            kLaunchCommand,
            kLaunchGameCommand,
            kDetectPathsCommand,
            kDetectGameCommand,
            kReadImageCommand,
            kPickFileCommand,
            kPickFolderCommand,
            kLoadMenuCommand,
            kToggleMaximizeCommand,
            kListModsCommand,
            kSetPluginEnabledCommand,
            kRevealPathCommand,
            kPickModArchiveCommand,
            kPickModFileCommand,
            kImportModCommand,
            kRemoveModCommand,
            kInstallPrereqCommand,
            kScanModSourceCommand,
            kWriteModManifestCommand,
            kPackageModCommand,
            kGameProcessInfoCommand,
            kTerminateGameCommand,
            kCollectCrashLogCommand,
            kEnsureDirectoryCommand,
            kReadRuntimeConfigCommand,
            kWriteRuntimeConfigCommand
        };
        return commands;
    }

    const std::vector<std::string>& Permissions() const override {
        static const std::vector<std::string> permissions = {kPermission};
        return permissions;
    }

    bool ValidateArgs(
        const std::string& command,
        const nlohmann::json& args
    ) const override {
        if (!args.is_object()) {
            return false;
        }
        if (command == kToggleMaximizeCommand) {
            return args.empty();
        }
        if (
            command == kPickFileCommand ||
            command == kPickFolderCommand
        ) {
            return args.empty();
        }
        if (command == kDetectPathsCommand) {
            return args.contains("directory") &&
                args.at("directory").is_string() &&
                !args.at("directory").get<std::string>().empty();
        }
        if (command == kDetectGameCommand) {
            return args.contains("directory") &&
                args.at("directory").is_string() &&
                !args.at("directory").get<std::string>().empty();
        }
        if (command == kReadImageCommand) {
            return args.contains("path") &&
                args.at("path").is_string() &&
                !args.at("path").get<std::string>().empty();
        }
        if (command == kLaunchGameCommand) {
            if (
                !args.contains("gamePath") ||
                !args.at("gamePath").is_string() ||
                args.at("gamePath").get<std::string>().empty()
            ) {
                return false;
            }
            if (
                args.contains("workingDirectory") &&
                !args.at("workingDirectory").is_string()
            ) {
                return false;
            }
            if (
                args.contains("arguments") &&
                !args.at("arguments").is_string()
            ) {
                return false;
            }
            return true;
        }
        if (command == kLoadMenuCommand) {
            if (args.contains("pid") &&
                !args.at("pid").is_number_integer()) {
                return false;
            }
            static const char* string_fields[] = {
                "gamePath",
                "victoryPath",
                "workingDirectory",
                "dllPath"
            };
            for (const char* name : string_fields) {
                if (args.contains(name) && !args.at(name).is_string()) {
                    return false;
                }
            }
            if (args.contains("timeoutMs") &&
                !args.at("timeoutMs").is_number_integer()) {
                return false;
            }
            return true;
        }
        if (command == kListModsCommand) {
            if (args.contains("gameType") && !args.at("gameType").is_string()) {
                return false;
            }
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            const bool has_working_directory =
                args.contains("workingDirectory") &&
                args.at("workingDirectory").is_string() &&
                !args.at("workingDirectory").get<std::string>().empty();
            return has_game_path || has_working_directory;
        }
        if (command == kSetPluginEnabledCommand) {
            if (
                !args.contains("id") ||
                !args.at("id").is_string() ||
                args.at("id").get<std::string>().empty()
            ) {
                return false;
            }
            if (
                args.contains("enabled") &&
                !args.at("enabled").is_boolean()
            ) {
                return false;
            }
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            const bool has_working_directory =
                args.contains("workingDirectory") &&
                args.at("workingDirectory").is_string() &&
                !args.at("workingDirectory").get<std::string>().empty();
            return has_game_path || has_working_directory;
        }
        if (command == kRevealPathCommand) {
            return args.contains("path") &&
                args.at("path").is_string() &&
                !args.at("path").get<std::string>().empty();
        }
        if (command == kPickModArchiveCommand) {
            return args.empty();
        }
        if (command == kPickModFileCommand) {
            return args.empty();
        }
        if (command == kInstallPrereqCommand) {
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            const bool has_working_directory =
                args.contains("workingDirectory") &&
                args.at("workingDirectory").is_string() &&
                !args.at("workingDirectory").get<std::string>().empty();
            if (!has_game_path && !has_working_directory) {
                return false;
            }
            if (!args.contains("keys") || !args.at("keys").is_array()) {
                return false;
            }
            return true;
        }
        if (command == kGameProcessInfoCommand || command == kTerminateGameCommand) {
            return args.contains("pid") && args.at("pid").is_number_integer();
        }
        if (command == kCollectCrashLogCommand) {
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            return has_game_path && args.contains("pid") &&
                args.at("pid").is_number_integer();
        }
        if (command == kEnsureDirectoryCommand) {
            return args.contains("path") && args.at("path").is_string() &&
                !args.at("path").get<std::string>().empty();
        }
        if (command == kReadRuntimeConfigCommand) {
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            const bool has_working_directory =
                args.contains("workingDirectory") &&
                args.at("workingDirectory").is_string() &&
                !args.at("workingDirectory").get<std::string>().empty();
            return has_game_path || has_working_directory;
        }
        if (command == kWriteRuntimeConfigCommand) {
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            const bool has_working_directory =
                args.contains("workingDirectory") &&
                args.at("workingDirectory").is_string() &&
                !args.at("workingDirectory").get<std::string>().empty();
            return (has_game_path || has_working_directory) &&
                args.contains("config") && args.at("config").is_object();
        }
        if (
            command == kImportModCommand ||
            command == kRemoveModCommand
        ) {
            const bool has_game_path =
                args.contains("gamePath") &&
                args.at("gamePath").is_string() &&
                !args.at("gamePath").get<std::string>().empty();
            const bool has_working_directory =
                args.contains("workingDirectory") &&
                args.at("workingDirectory").is_string() &&
                !args.at("workingDirectory").get<std::string>().empty();
            if (!has_game_path && !has_working_directory) {
                return false;
            }
            if (
                command == kImportModCommand &&
                (!args.contains("sourcePath") ||
                 !args.at("sourcePath").is_string() ||
                 args.at("sourcePath").get<std::string>().empty())
            ) {
                return false;
            }
            if (
                command == kRemoveModCommand &&
                (!args.contains("id") ||
                 !args.at("id").is_string() ||
                 args.at("id").get<std::string>().empty())
            ) {
                return false;
            }
            if (
                args.contains("name") && !args.at("name").is_string()
            ) {
                return false;
            }
            if (
                args.contains("gameType") &&
                !args.at("gameType").is_string()
            ) {
                return false;
            }
            return true;
        }
        if (command == kScanModSourceCommand) {
            return args.contains("sourcePath") &&
                args.at("sourcePath").is_string() &&
                !args.at("sourcePath").get<std::string>().empty();
        }
        if (command == kWriteModManifestCommand) {
            if (
                !args.contains("sourcePath") ||
                !args.at("sourcePath").is_string() ||
                args.at("sourcePath").get<std::string>().empty()
            ) {
                return false;
            }
            if (
                !args.contains("manifest") ||
                !args.at("manifest").is_object()
            ) {
                return false;
            }
            if (
                args.contains("outputPath") &&
                !args.at("outputPath").is_string()
            ) {
                return false;
            }
            return true;
        }
        if (command == kPackageModCommand) {
            if (
                !args.contains("sourcePath") ||
                !args.at("sourcePath").is_string() ||
                args.at("sourcePath").get<std::string>().empty()
            ) {
                return false;
            }
            if (
                args.contains("outputPath") &&
                !args.at("outputPath").is_string()
            ) {
                return false;
            }
            return true;
        }
        if (command == kInspectCommand || command == kLaunchCommand) {
            if (
                !args.contains("gamePath") ||
                !args.at("gamePath").is_string() ||
                args.at("gamePath").get<std::string>().empty()
            ) {
                return false;
            }
            if (
                args.contains("workingDirectory") &&
                !args.at("workingDirectory").is_string()
            ) {
                return false;
            }
            if (
                args.contains("victoryPath") &&
                !args.at("victoryPath").is_string()
            ) {
                return false;
            }
            if (
                args.contains("victorySource") &&
                !args.at("victorySource").is_string()
            ) {
                return false;
            }
            if (
                args.contains("dataDirectory") &&
                !args.at("dataDirectory").is_string()
            ) {
                return false;
            }
            if (
                args.contains("cacheDirectory") &&
                !args.at("cacheDirectory").is_string()
            ) {
                return false;
            }
            return true;
        }
        return false;
    }

    nlohmann::json Handle(
        const std::string& command,
        const nlohmann::json& args,
        const KSMPluginContext& context
    ) override {
        if (command == kInspectCommand) {
            return InspectGta6(args);
        }
        if (command == kLaunchCommand) {
            return LaunchGta6(args);
        }
        if (command == kLaunchGameCommand) {
            return LaunchGame(args);
        }
        if (command == kGameProcessInfoCommand) {
            return GameProcessInfo(args);
        }
        if (command == kTerminateGameCommand) {
            return TerminateGame(args);
        }
        if (command == kCollectCrashLogCommand) {
            return CollectCrashLog(args);
        }
        if (command == kEnsureDirectoryCommand) {
            return EnsureDirectoryCommand(args);
        }
        if (command == kReadRuntimeConfigCommand) {
            return ReadRuntimeConfig(args);
        }
        if (command == kWriteRuntimeConfigCommand) {
            return WriteRuntimeConfig(args);
        }
        if (command == kDetectPathsCommand) {
            return DetectPaths(args);
        }
        if (command == kDetectGameCommand) {
            return DetectGame(args);
        }
        if (command == kReadImageCommand) {
            return ReadImageData(args);
        }
        if (command == kPickFileCommand) {
            return PickFile(context);
        }
        if (command == kPickFolderCommand) {
            return PickFolder(context);
        }
        if (command == kLoadMenuCommand) {
            return LoadMenu(args);
        }
        if (command == kToggleMaximizeCommand) {
            return ToggleMaximize(context);
        }
        if (command == kListModsCommand) {
            return ListMods(args);
        }
        if (command == kSetPluginEnabledCommand) {
            return SetPluginEnabled(args);
        }
        if (command == kRevealPathCommand) {
            return RevealPath(context, args);
        }
        if (command == kPickModArchiveCommand) {
            return PickModArchive(context);
        }
        if (command == kPickModFileCommand) {
            return PickModFile(context);
        }
        if (command == kImportModCommand) {
            return ImportMod(args);
        }
        if (command == kRemoveModCommand) {
            return RemoveMod(args);
        }
        if (command == kInstallPrereqCommand) {
            return InstallPrerequisites(args);
        }
        if (command == kScanModSourceCommand) {
            return ScanModSource(args);
        }
        if (command == kWriteModManifestCommand) {
            return WriteModManifest(args);
        }
        if (command == kPackageModCommand) {
            return PackageMod(args);
        }
        throw KSMHostException(
            "NOT_SUPPORTED",
            "Unknown XBase command."
        );
    }
};

std::vector<std::shared_ptr<KSMPlugin>> KasumiAppPlugins() {
    return {std::make_shared<XBasePlugin>()};
}
