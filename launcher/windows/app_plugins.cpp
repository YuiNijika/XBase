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
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <kasumi/platform/ksm_host_services.h>

namespace {

using Json = nlohmann::json;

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
constexpr char kImportModCommand[] = "app.xbase.importMod";
constexpr char kRemoveModCommand[] = "app.xbase.removeMod";
constexpr char kPermission[] = "app.xbase";

std::filesystem::path LauncherDirectory();
std::filesystem::path BuiltinVictoryPath();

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

bool IsGta6Executable(const std::filesystem::path& path) {
    return LowerWide(path.filename().wstring()) == L"game_scarlett_master.exe";
}

struct VictorySelection {
    std::filesystem::path path;
    bool builtin = true;
};

VictorySelection ResolveVictory(const Json& args) {
    const std::string source = LowerAscii(
        OptionalStringField(args, "victorySource")
    );
    const std::string custom = OptionalStringField(args, "victoryPath");
    const bool use_custom =
        source == "custom" || (source.empty() && !custom.empty());
    if (use_custom) {
        return VictorySelection{PathFromString(custom), false};
    }
    return VictorySelection{BuiltinVictoryPath(), true};
}

bool IsExistingDirectory(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

bool IsExistingFile(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(path, error);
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
    const VictorySelection& selection,
    const std::filesystem::path& game
) {
    if (selection.builtin) {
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
    const bool victory_name_valid = IsVictoryExecutable(victory);
    const bool game_name_valid = IsGta6Executable(game);

    Json missing = Json::array();
    if (!victory_exists) {
        missing.push_back(
            selection.builtin ? "builtin victory.exe" : "victory.exe"
        );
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
    if (!victory_name_valid) {
        missing.push_back(
            selection.builtin
                ? "builtin victory.exe filename"
                : "victory.exe filename"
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
        {"executableNameValid", victory_name_valid},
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

    if (!IsExistingFile(victory) || !IsVictoryExecutable(victory)) {
        throw KSMHostException(
            "NOT_FOUND",
            selection.builtin
                ? "启动器目录中缺少内置的 victory.exe。"
                : "自定义的 victory.exe 不存在。"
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

    auto streamline = DefaultStreamlineDirectory();
    auto fidelityfx = DefaultFidelityFxDirectory();

    Environment environment = CurrentEnvironment();
    SetEnvironmentValue(environment, L"VICTORY_GAME_DIR", game.parent_path());
    SetEnvironmentValue(environment, L"VICTORY_CACHE_DIR", cache);
    SetEnvironmentValue(environment, L"VICTORY_DATA_DIR", data);
    SetEnvironmentValue(environment, L"VICTORY_STREAMLINE_DIR", streamline);
    SetEnvironmentValue(environment, L"VICTORY_FIDELITYFX_DIR", fidelityfx);
    environment[L"VICTORY_LOG"] = L"warn";

    std::vector<std::wstring> arguments = {
        L"play",
        game.wstring(),
        L"--dlss",
        ToWide(dlss_mode),
        L"--fg-type",
        ToWide(profile),
        L"--framegen",
        std::to_wstring(frame_gen)
    };
    if (OptionalBoolField(args, "seriesS", true)) {
        arguments.push_back(L"--series-s");
    }

    PrepareVictoryMenuSettings();

    std::wstring command_line = BuildCommandLine(victory, arguments);
    auto environment_block = EnvironmentBlock(environment);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNORMAL;
    PROCESS_INFORMATION process{};

    const BOOL created = CreateProcessW(
        victory.wstring().c_str(),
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

std::filesystem::path BuiltinVictoryPath() {
    const auto directory = LauncherDirectory();
    if (directory.empty()) {
        return {};
    }
    return directory / L"victory.exe";
}

std::vector<std::filesystem::path> MenuSearchDirectories(const Json& args) {
    std::vector<std::filesystem::path> directories;
    const auto add = [&](const char* name, bool parent) {
        const std::string value = OptionalStringField(args, name);
        if (value.empty()) {
            return;
        }
        const auto path = PathFromString(value);
        AddSearchDirectory(directories, parent ? path.parent_path() : path);
    };
    add("gamePath", true);
    add("victoryPath", true);
    add("workingDirectory", false);
    AddSearchDirectory(directories, LauncherDirectory());

    std::error_code error;
    const auto current = std::filesystem::current_path(error);
    if (!error) {
        AddSearchDirectory(directories, current);
    }
    return directories;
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
    const bool victory = name == L"victory.exe";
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
        L"未找到 XMenuVI.dll。请确认它与启动器或游戏主程序位于同一目录。",
        directories
    );

    std::optional<DWORD> preferred;
    if (args.contains("pid") && !args.at("pid").is_null()) {
        const int raw_pid = OptionalIntField(args, "pid", 0);
        if (raw_pid < 0) {
            throw KSMHostException("INVALID_ARGS", "pid must be positive.");
        }
        if (raw_pid > 0) {
            preferred = static_cast<DWORD>(raw_pid);
        }
    }

    bool discovered = false;
    const DWORD pid = ResolveGamePid(preferred, directories, discovered);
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

std::filesystem::path XBaseLauncherDirectory(
    const std::filesystem::path& game_root
) {
    return game_root / L"XBase" / L"Launcher";
}

std::filesystem::path LauncherModsDirectory(
    const std::filesystem::path& game_root
) {
    return XBaseLauncherDirectory(game_root) / L"mods";
}

bool IsModLoaderInstalled(const std::filesystem::path& game_root) {
    return IsExistingFile(game_root / L"modloader.asi") ||
        IsExistingFile(game_root / L"scripts" / L"modloader.asi");
}

void AppendLauncherMods(const std::filesystem::path& game_root, Json& mods) {
    const auto directory = LauncherModsDirectory(game_root);
    if (!IsExistingDirectory(directory)) {
        return;
    }
    std::vector<std::filesystem::path> records;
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
    for (const auto& record_path : records) {
        const auto parsed = ParseJsonObject(ReadFileText(record_path));
        if (!parsed) {
            continue;
        }
        const std::string id = JsonStringField(*parsed, "id");
        std::string name = JsonStringField(*parsed, "name");
        if (name.empty()) {
            name = id;
        }
        const std::string version = JsonStringField(*parsed, "version");
        const std::string author = JsonStringField(*parsed, "author");
        const std::string description = JsonStringField(*parsed, "description");
        const std::string type = JsonStringField(*parsed, "type");
        bool enabled = true;
        if (parsed->contains("enabled") && parsed->at("enabled").is_boolean()) {
            enabled = parsed->at("enabled").get<bool>();
        }
        int file_count = 0;
        if (parsed->contains("files") && parsed->at("files").is_array()) {
            file_count = static_cast<int>(parsed->at("files").size());
        }
        mods.push_back(Json{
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
            {"path", ToUtf8(game_root.wstring())},
            {"hasManifest", true}
        });
    }
}

Json ListMods(const Json& args) {
    const auto game_root = ResolveGameRoot(args);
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

    return Json{
        {"gameRoot", ToUtf8(game_root.wstring())},
        {"xbaseDirectory", ToUtf8(xbase.wstring())},
        {"xbaseExists", IsExistingDirectory(xbase)},
        {"modsDirectory", ToUtf8(mods_directory.wstring())},
        {"pluginsDirectory", ToUtf8(plugins_directory.wstring())},
        {"pluginsConfigPath", ToUtf8(settings_path.wstring())},
        {"launcherModsDirectory", ToUtf8(LauncherModsDirectory(game_root).wstring())},
        {"modLoaderInstalled", IsModLoaderInstalled(game_root)},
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
};

void InferModTarget(
    const std::string& relative,
    std::string& target_path,
    std::string& target_folder,
    bool& wrap_modloader
) {
    const std::string lower = LowerAscii(relative);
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

bool ManifestAppliesToGame(
    const std::vector<std::string>& games,
    const std::string& game_type
) {
    if (games.empty() || game_type.empty()) {
        return true;
    }
    const std::string lower_type = LowerAscii(game_type);
    for (const auto& game : games) {
        if (game == lower_type) {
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
    const auto game_root = ResolveGameRoot(args);
    if (!IsExistingDirectory(game_root)) {
        throw KSMHostException("NOT_FOUND", "游戏目录不存在。");
    }
    const std::string source_value = StringField(args, "sourcePath");
    const auto source = PathFromString(source_value);
    std::error_code error;
    if (!std::filesystem::exists(source, error)) {
        throw KSMHostException("NOT_FOUND", "MOD 来源不存在：" + source_value);
    }
    const std::string game_type = OptionalStringField(args, "gameType");
    const std::string name_override = OptionalStringField(args, "name");

    ScopedDirectory temp;
    std::filesystem::path working_root;
    if (std::filesystem::is_directory(source, error)) {
        working_root = source;
    } else if (
        std::filesystem::is_regular_file(source, error) &&
        LowerWide(source.extension().wstring()) == L".zip"
    ) {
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
        throw KSMHostException(
            "INVALID_ARGS",
            "来源必须是文件夹或 .zip 压缩包。"
        );
    }

    const OldModManifest manifest = ReadOldModManifest(working_root);
    std::vector<ModFilePlan> files;
    CollectModFiles(working_root, working_root, files);
    if (files.empty()) {
        throw KSMHostException("INVALID_ARGS", "没有可导入的文件。");
    }
    if (manifest.present) {
        ApplyManifestMappings(files, manifest, game_type);
    }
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
        throw KSMHostException(
            "INVALID_ARGS",
            "该 MOD 不适用于当前游戏。"
        );
    }

    std::string mod_name = manifest.name;
    if (mod_name.empty()) {
        mod_name = name_override;
    }
    if (mod_name.empty()) {
        mod_name = ToUtf8(working_root.filename().wstring());
    }
    if (mod_name.empty()) {
        mod_name = "Imported Mod";
    }
    WrapModloaderTargets(files, mod_name);

    for (const auto& plan : files) {
        if (plan.target_path.empty() ||
            plan.target_path.find("..") != std::string::npos) {
            throw KSMHostException(
                "INVALID_ARGS",
                "非法目标路径：" + plan.target_path
            );
        }
    }

    Json file_records = Json::array();
    int conflicts = 0;
    for (const auto& plan : files) {
        const auto target = JoinGamePath(game_root, plan.target_path);
        EnsureDirectory(target.parent_path());
        std::error_code copy_error;
        if (std::filesystem::exists(target, copy_error)) {
            ++conflicts;
        }
        std::filesystem::copy_file(
            plan.source_path,
            target,
            std::filesystem::copy_options::overwrite_existing,
            copy_error
        );
        if (copy_error) {
            throw KSMHostException(
                "IO_ERROR",
                "复制失败：" + plan.target_path + " (" +
                    copy_error.message() + ")"
            );
        }
        file_records.push_back(Json{
            {"relativePath", plan.relative_path},
            {"targetPath", plan.target_path},
            {"targetFolder", plan.target_folder}
        });
    }

    bool requires_modloader = false;
    bool has_modloader = false;
    bool has_cleo = false;
    bool has_asi = false;
    for (const auto& plan : files) {
        if (plan.target_folder == "modloader") {
            requires_modloader = true;
            has_modloader = true;
        } else if (plan.target_folder == "cleo") {
            has_cleo = true;
        } else if (plan.target_folder == "plugins") {
            has_asi = true;
        }
    }
    std::string mod_type = manifest.type;
    if (mod_type.empty()) {
        const int count =
            (has_modloader ? 1 : 0) + (has_cleo ? 1 : 0) + (has_asi ? 1 : 0);
        if (count > 1) {
            mod_type = "Mixed";
        } else if (has_modloader) {
            mod_type = "ModLoader";
        } else if (has_cleo) {
            mod_type = "CLEO";
        } else if (has_asi) {
            mod_type = "ASI";
        } else {
            mod_type = "Mixed";
        }
    }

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

    const std::string mod_id = GenerateModId();
    const bool modloader_installed = IsModLoaderInstalled(game_root);
    Json record{
        {"schema", 1},
        {"id", mod_id},
        {"name", mod_name},
        {"version", manifest.version},
        {"author", manifest.author},
        {"description", manifest.description},
        {"type", mod_type},
        {"enabled", true},
        {"requiresModLoader", requires_modloader},
        {"sourcePath", source_value},
        {"installedAt", NowMilliseconds()},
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

    const auto record_directory = LauncherModsDirectory(game_root);
    EnsureDirectory(record_directory);
    const auto record_path = record_directory / (ToWide(mod_id) + L".json");
    std::ofstream stream(
        record_path,
        std::ios::binary | std::ios::trunc
    );
    if (!stream) {
        throw KSMHostException(
            "IO_ERROR",
            "无法写入 MOD 配置文件。"
        );
    }
    stream << record.dump(2);
    stream.close();

    Json warnings = Json::array();
    if (conflicts > 0) {
        warnings.push_back(
            "有 " + std::to_string(conflicts) +
            " 个文件覆盖了游戏目录中已存在的同名文件。"
        );
    }
    if (requires_modloader && !modloader_installed) {
        warnings.push_back(
            "未检测到 ModLoader（scripts/modloader.asi），依赖 modloader 的资源可能不会加载。"
        );
    }

    return Json{
        {"id", mod_id},
        {"name", mod_name},
        {"type", mod_type},
        {"fileCount", static_cast<int>(files.size())},
        {"conflicts", conflicts},
        {"requiresModLoader", requires_modloader},
        {"modLoaderInstalled", modloader_installed},
        {"recordPath", ToUtf8(record_path.wstring())},
        {"warnings", std::move(warnings)}
    };
}

Json RemoveMod(const Json& args) {
    const auto game_root = ResolveGameRoot(args);
    const std::string id = StringField(args, "id");
    const auto record_path =
        LauncherModsDirectory(game_root) / (ToWide(id) + L".json");
    if (!IsExistingFile(record_path)) {
        throw KSMHostException("NOT_FOUND", "未找到 MOD 记录：" + id);
    }
    const auto parsed = ParseJsonObject(ReadFileText(record_path));
    int removed = 0;
    if (parsed && parsed->contains("files") && parsed->at("files").is_array()) {
        for (const auto& file : parsed->at("files")) {
            const std::string target = JsonStringField(file, "targetPath");
            if (target.empty() || target.find("..") != std::string::npos) {
                continue;
            }
            std::error_code error;
            if (std::filesystem::remove(JoinGamePath(game_root, target), error)) {
                ++removed;
            }
        }
    }
    std::error_code error;
    std::filesystem::remove(record_path, error);
    return Json{{"removed", true}, {"fileCount", removed}};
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
            kImportModCommand,
            kRemoveModCommand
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
        if (command == kImportModCommand) {
            return ImportMod(args);
        }
        if (command == kRemoveModCommand) {
            return RemoveMod(args);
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
