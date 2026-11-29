#include "app_plugins.h"

#include <windows.h>
#include <shellapi.h>
#include <winternl.h>

#include <algorithm>
#include <cctype>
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
constexpr char kDetectPathsCommand[] = "app.xbase.detectPaths";
constexpr char kPickFileCommand[] = "app.xbase.pickFile";
constexpr char kPickFolderCommand[] = "app.xbase.pickFolder";
constexpr char kGpuSchedulingCommand[] = "app.xbase.gpuScheduling";
constexpr char kToggleMaximizeCommand[] = "app.xbase.toggleMaximize";
constexpr char kPermission[] = "app.xbase";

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
    const std::wstring folder = directory.filename().wstring();
    if (!folder.empty()) {
        return ToUtf8(folder);
    }
    return ToUtf8(executable.stem().wstring());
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
    std::filesystem::directory_iterator iterator(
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
    for (; iterator != std::filesystem::directory_iterator();
         iterator.increment(error)) {
        if (error) {
            error.clear();
            continue;
        }
        const auto path = iterator->path();
        std::error_code status_error;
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

bool IsProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const bool elevated =
        GetTokenInformation(
            token,
            TokenElevation,
            &elevation,
            size,
            &size
        ) != FALSE && elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return elevated;
}

DWORD WindowsBuildNumber() {
    HMODULE module = GetModuleHandleW(L"ntdll.dll");
    if (!module) {
        return 0;
    }
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const auto function = reinterpret_cast<RtlGetVersionFn>(
        GetProcAddress(module, "RtlGetVersion")
    );
    if (!function) {
        return 0;
    }
    RTL_OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    return function(&info) == 0 ? info.dwBuildNumber : 0;
}

bool ReadHwSchMode(DWORD& mode) {
    DWORD value = 0;
    DWORD size = sizeof(value);
    const LONG status = RegGetValueW(
        HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers",
        L"HwSchMode",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size
    );
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        mode = 0;
        return false;
    }
    if (status != ERROR_SUCCESS) {
        throw KSMHostException(
            "IO_ERROR",
            "读取 HwSchMode 失败：" + WindowsErrorMessage(status)
        );
    }
    mode = value;
    return true;
}

enum class ElevatedWriteResult {
    Ok,
    Cancelled,
    Failed
};

ElevatedWriteResult WriteHwSchModeElevated(DWORD mode) {
    wchar_t system_directory[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(
        system_directory,
        static_cast<UINT>(std::size(system_directory))
    );
    if (length == 0 || length >= std::size(system_directory)) {
        return ElevatedWriteResult::Failed;
    }
    const std::filesystem::path reg =
        std::filesystem::path(system_directory) / L"reg.exe";
    const std::wstring parameters =
        L"add \"HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\" "
        L"/v HwSchMode /t REG_DWORD /d " +
        std::to_wstring(mode) + L" /f";

    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE;
    info.lpVerb = L"runas";
    info.lpFile = reg.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) {
        return GetLastError() == ERROR_CANCELLED
            ? ElevatedWriteResult::Cancelled
            : ElevatedWriteResult::Failed;
    }
    if (!info.hProcess) {
        return ElevatedWriteResult::Failed;
    }
    WaitForSingleObject(info.hProcess, 60000);
    DWORD exit_code = 1;
    GetExitCodeProcess(info.hProcess, &exit_code);
    CloseHandle(info.hProcess);
    return exit_code == 0
        ? ElevatedWriteResult::Ok
        : ElevatedWriteResult::Failed;
}

Json GpuScheduling(const Json& args) {
    const DWORD build = WindowsBuildNumber();
    const bool supported = build == 0 || build >= 19041;
    DWORD mode = 0;
    bool key_exists = false;
    try {
        key_exists = ReadHwSchMode(mode);
    } catch (...) {
        key_exists = false;
    }

    bool enabled = key_exists && mode == 2;
    bool changed = false;
    bool cancelled = false;
    std::string message;

    if (
        args.contains("enabled") &&
        args.at("enabled").is_boolean()
    ) {
        const bool target_enabled = args.at("enabled").get<bool>();
        const DWORD target = target_enabled ? 2 : 1;
        if (!supported) {
            message = "当前 Windows 版本不支持硬件加速 GPU 计划。";
        } else if (key_exists && mode == target) {
            message = target_enabled ? "硬件加速 GPU 计划已开启。" : "硬件加速 GPU 计划已关闭。";
        } else {
            ElevatedWriteResult result = ElevatedWriteResult::Failed;
            if (IsProcessElevated()) {
                HKEY key = nullptr;
                if (
                    RegOpenKeyExW(
                        HKEY_LOCAL_MACHINE,
                        L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers",
                        0,
                        KEY_SET_VALUE,
                        &key
                    ) == ERROR_SUCCESS
                ) {
                    const LONG status = RegSetValueExW(
                        key,
                        L"HwSchMode",
                        0,
                        REG_DWORD,
                        reinterpret_cast<const BYTE*>(&target),
                        sizeof(target)
                    );
                    RegCloseKey(key);
                    result = status == ERROR_SUCCESS
                        ? ElevatedWriteResult::Ok
                        : ElevatedWriteResult::Failed;
                }
            } else {
                result = WriteHwSchModeElevated(target);
            }

            if (result == ElevatedWriteResult::Ok) {
                changed = true;
                enabled = target_enabled;
                message = target_enabled
                    ? "已开启硬件加速 GPU 计划，重启 Windows 后生效。"
                    : "已关闭硬件加速 GPU 计划，重启 Windows 后生效。";
            } else if (result == ElevatedWriteResult::Cancelled) {
                cancelled = true;
                message = "已取消管理员授权，系统设置未修改。";
            } else {
                message = "修改系统设置失败，请以管理员身份重试。";
            }
        }
    } else {
        message = enabled
            ? "硬件加速 GPU 计划已开启。"
            : "硬件加速 GPU 计划当前关闭。";
    }

    return Json{
        {"supported", supported},
        {"enabled", enabled},
        {"elevated", IsProcessElevated()},
        {"changed", changed},
        {"cancelled", cancelled},
        {"requiresRestart", changed},
        {"message", message}
    };
}

Json InspectGta6(const Json& args) {
    const auto victory = PathFromString(StringField(args, "victoryPath"));
    const auto working = PathFromString(
        StringField(args, "workingDirectory")
    );
    const auto game = PathFromString(StringField(args, "gamePath"));

    const bool victory_exists = IsExistingFile(victory);
    const bool game_exists = IsExistingFile(game);
    const bool working_exists = IsExistingDirectory(working);
    const bool victory_name_valid = IsVictoryExecutable(victory);
    const bool game_name_valid = IsGta6Executable(game);

    Json missing = Json::array();
    if (!victory_exists) {
        missing.push_back("victory.exe");
    }
    if (!game_exists) {
        missing.push_back("game_scarlett_master.exe");
    }
    if (!working_exists) {
        missing.push_back("working directory");
    }
    if (!victory_name_valid) {
        missing.push_back("victory.exe filename");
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

    std::filesystem::path victory;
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
            if (victory.empty() && name == L"victory.exe") {
                victory = path;
            }
            if (
                game.empty() &&
                name == L"game_scarlett_master.exe"
            ) {
                game = path;
            }
            if (!victory.empty() && !game.empty()) {
                break;
            }
        }

        if (visited >= 20000) {
            break;
        }
        iterator.increment(error);
    }

    const auto working = victory.empty()
        ? std::filesystem::path()
        : victory.parent_path();
    const auto cache = working.empty()
        ? std::filesystem::path()
        : working / L"cache";
    const auto data = working.empty()
        ? std::filesystem::path()
        : working / L"data";

    Json missing = Json::array();
    if (victory.empty()) {
        missing.push_back("victory.exe");
    }
    if (game.empty()) {
        missing.push_back("game_scarlett_master.exe");
    }

    return Json{
        {"found", missing.empty()},
        {"root", ToUtf8(root.wstring())},
        {"victoryPath", victory.empty() ? "" : ToUtf8(victory.wstring())},
        {"gamePath", game.empty() ? "" : ToUtf8(game.wstring())},
        {"workingDirectory",
         working.empty() ? "" : ToUtf8(working.wstring())},
        {"cacheDir", cache.empty() ? "" : ToUtf8(cache.wstring())},
        {"dataDir", data.empty() ? "" : ToUtf8(data.wstring())},
        {"missing", std::move(missing)}
    };
}

Json LaunchGta6(const Json& args) {
    const auto victory = PathFromString(StringField(args, "victoryPath"));
    const auto working = PathFromString(
        StringField(args, "workingDirectory")
    );
    const auto game = PathFromString(StringField(args, "gamePath"));

    if (!IsExistingFile(victory) || !IsVictoryExecutable(victory)) {
        throw KSMHostException(
            "NOT_FOUND",
            "victory.exe was not found at the configured path."
        );
    }
    if (!IsExistingFile(game) || !IsGta6Executable(game)) {
        throw KSMHostException(
            "NOT_FOUND",
            "game_scarlett_master.exe was not found at the configured path."
        );
    }
    if (!IsExistingDirectory(working)) {
        throw KSMHostException(
            "NOT_FOUND",
            "The configured working directory does not exist."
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

    const std::string cache_value = OptionalStringField(args, "cacheDir");
    const std::string data_value = OptionalStringField(args, "dataDir");
    auto cache = cache_value.empty()
        ? working / L"cache"
        : PathFromString(cache_value);
    auto data = data_value.empty()
        ? working / L"data"
        : PathFromString(data_value);
    EnsureDirectory(cache);
    EnsureDirectory(data);

    const std::string streamline_value =
        OptionalStringField(args, "streamlineDir");
    const std::string fidelityfx_value =
        OptionalStringField(args, "fidelityfxDir");
    auto streamline = streamline_value.empty()
        ? DefaultStreamlineDirectory()
        : PathFromString(streamline_value);
    auto fidelityfx = fidelityfx_value.empty()
        ? DefaultFidelityFxDirectory()
        : PathFromString(fidelityfx_value);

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
        return "GTA6 launcher with VIctory runtime, rendering controls, and Windows GPU scheduling.";
    }

    const std::vector<std::string>& Commands() const override {
        static const std::vector<std::string> commands = {
            kInspectCommand,
            kLaunchCommand,
            kDetectPathsCommand,
            kPickFileCommand,
            kPickFolderCommand,
            kGpuSchedulingCommand,
            kToggleMaximizeCommand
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
        if (command == kGpuSchedulingCommand) {
            return !args.contains("enabled") ||
                args.at("enabled").is_boolean();
        }
        if (command == kDetectPathsCommand) {
            return args.contains("directory") &&
                args.at("directory").is_string() &&
                !args.at("directory").get<std::string>().empty();
        }
        if (command == kInspectCommand || command == kLaunchCommand) {
            return args.contains("victoryPath") &&
                args.contains("workingDirectory") &&
                args.contains("gamePath");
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
        if (command == kDetectPathsCommand) {
            return DetectPaths(args);
        }
        if (command == kPickFileCommand) {
            return PickFile(context);
        }
        if (command == kPickFolderCommand) {
            return PickFolder(context);
        }
        if (command == kGpuSchedulingCommand) {
            return GpuScheduling(args);
        }
        if (command == kToggleMaximizeCommand) {
            return ToggleMaximize(context);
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
