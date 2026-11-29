#include "PluginEngine.h"

#include <XBase/Core.h>
#include <XBase/Hooks.h>
#include <XBase/Json.h>
#include <XBase/Panel.h>
#include <XBase/Platform.h>
#include <XBase/Version.h>
#include <XBase/WebBridge.h>
#include <XBase/WebView.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#define NOMINMAX
#include <windows.h>

extern "C" {
#include "quickjs.h"
}

namespace XBase::Plugins {
namespace {

constexpr std::size_t kMemoryLimit = 32u * 1024u * 1024u;
constexpr std::size_t kStackLimit = 1024u * 1024u;
constexpr double kInitBudgetMs = 250.0;
constexpr double kFrameBudgetMs = 8.0;
constexpr double kRenderBudgetMs = 8.0;
constexpr double kTimerBudgetMs = 5.0;
constexpr std::uint32_t kApiVersion = 1;
constexpr std::uint64_t kWatchIntervalMs = 500;
constexpr std::uint64_t kDebounceMs = 300;
constexpr std::uint64_t kSnapshotIntervalMs = 100;
constexpr std::size_t kMaxTimersPerPlugin = 256;

struct FileStamp {
    std::uint64_t writeTime = 0;
    std::uint64_t size = 0;
    bool exists = false;

    bool operator==(const FileStamp& other) const {
        return writeTime == other.writeTime && size == other.size && exists == other.exists;
    }
};

struct WatchTarget {
    std::string pluginId;
    std::string path;
};

struct TimerEntry {
    int id = 0;
    double delayMs = 0.0;
    double dueMs = 0.0;
    bool repeat = false;
    bool armed = false;
    JSValue fn = JS_UNDEFINED;
};

struct BindingSlot {
    class Instance* instance = nullptr;
    std::string publicId;
    std::string panelId;
    JSValue read = JS_UNDEFINED;
    JSValue write = JS_UNDEFINED;
    JSValue textRead = JS_UNDEFINED;
    JSValue textWrite = JS_UNDEFINED;
    JSValue action = JS_UNDEFINED;
    bool applied = false;
};

struct Manifest {
    std::string id;
    std::string name;
    std::string version;
    std::string entry;
    std::string entryPath;
    std::string globalName = "XBasePlugin";
    std::vector<std::string> watch;
    std::unordered_set<std::string> permissions;
    bool hotReload = true;
};

bool StartsWith(const std::string& value, const std::string& prefix) {
    return value.size() >= prefix.size()
        && value.compare(0, prefix.size(), prefix) == 0;
}

std::string Trim(const std::string& value) {
    std::size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) ++start;
    std::size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
    return value.substr(start, end - start);
}

std::string Join(const std::string& left, const std::string& right) {
    if (left.empty()) return right;
    if (right.empty()) return left;
    std::string result = left;
    if (result.back() != '\\' && result.back() != '/') result += '\\';
    result += right;
    return result;
}

bool IsSafeRelativePath(const std::string& path) {
    if (path.empty()) return false;
    if (path.find(':') != std::string::npos) return false;
    if (path.front() == '\\' || path.front() == '/') return false;

    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = path.find_first_of("\\/", start);
        const std::string part =
            end == std::string::npos ? path.substr(start) : path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

bool IsValidPluginId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    if (!std::isalnum(static_cast<unsigned char>(id.front()))) return false;
    for (char c : id) {
        if (std::isalnum(static_cast<unsigned char>(c))) continue;
        if (c == '.' || c == '_' || c == '-') continue;
        return false;
    }
    return true;
}

FileStamp StatFile(const std::string& path) {
    FileStamp stamp;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(
            Platform::Utf8ToWide(path).c_str(),
            GetFileExInfoStandard,
            &data)) {
        return stamp;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return stamp;
    stamp.exists = true;
    stamp.writeTime =
        (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32)
        | data.ftLastWriteTime.dwLowDateTime;
    stamp.size =
        (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32)
        | data.nFileSizeLow;
    return stamp;
}

std::uint64_t NowMs() {
    return static_cast<std::uint64_t>(GetTickCount64());
}

std::string Timestamp() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    char buffer[64]{};
    std::snprintf(
        buffer,
        sizeof(buffer),
        "%04u-%02u-%02u %02u:%02u:%02u",
        time.wYear,
        time.wMonth,
        time.wDay,
        time.wHour,
        time.wMinute,
        time.wSecond);
    return buffer;
}

void AppendLog(const std::string& path, const std::string& line) {
    if (path.empty()) return;
    const FileStamp stamp = StatFile(path);
    if (stamp.exists && stamp.size > 1024u * 1024u) {
        const std::wstring wide = Platform::Utf8ToWide(path);
        MoveFileExW(wide.c_str(), (wide + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    std::ofstream stream(Platform::Utf8ToWide(path).c_str(), std::ios::app);
    if (!stream.is_open()) return;
    stream << line << '\n';
}

std::string EngineLogPath() {
    return Join(Platform::PluginsDirectory(), "plugins.log");
}

void EngineLog(const std::string& message) {
    AppendLog(EngineLogPath(), "[" + Timestamp() + "] " + message);
}

std::string PluginLogPath(const std::string& pluginId) {
    return Join(Platform::PluginDirectory(pluginId.c_str()), "plugin.log");
}

std::string GlobalSettingsPath() {
    return Join(Platform::PluginsDirectory(), "plugins.json");
}

bool SaveJsonAtomic(const std::string& path, const Json::Value& value) {
    const std::string temp = path + ".tmp";
    if (!Platform::WriteTextFile(temp, value.Serialize(true))) return false;
    const std::wstring wideTemp = Platform::Utf8ToWide(temp);
    const std::wstring wideTarget = Platform::Utf8ToWide(path);
    if (MoveFileExW(
            wideTemp.c_str(),
            wideTarget.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DeleteFileW(wideTemp.c_str());
    return false;
}

Json::Value EmptyObject() {
    Json::Value value;
    value.type = Json::Value::Object;
    value.data = std::unordered_map<std::string, Json::Value>();
    return value;
}

const Json::Value* ResolveJson(const Json::Value& root, const std::string& key) {
    const Json::Value* current = &root;
    std::size_t start = 0;
    while (start <= key.size()) {
        const std::size_t dot = key.find('.', start);
        const std::string part =
            dot == std::string::npos ? key.substr(start) : key.substr(start, dot - start);
        if (part.empty() || !current->IsObject()) return nullptr;
        current = &(*current)[part];
        if (current->IsNull()) return nullptr;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return current;
}

Json::Value* ResolveJsonMutable(Json::Value& root, const std::string& key) {
    Json::Value* current = &root;
    if (!current->IsObject()) *current = EmptyObject();

    std::size_t start = 0;
    while (start <= key.size()) {
        const std::size_t dot = key.find('.', start);
        const std::string part =
            dot == std::string::npos ? key.substr(start) : key.substr(start, dot - start);
        if (part.empty()) return nullptr;
        if (!current->IsObject()) *current = EmptyObject();
        auto& map = std::get<std::unordered_map<std::string, Json::Value>>(current->data);
        if (dot == std::string::npos) return &map[part];
        current = &map[part];
        start = dot + 1;
    }
    return nullptr;
}

JSValue JsString(JSContext* ctx, const std::string& value) {
    return JS_NewStringLen(ctx, value.data(), value.size());
}

std::string JsToString(JSContext* ctx, JSValueConst value) {
    const char* text = JS_ToCString(ctx, value);
    if (!text) return {};
    std::string result(text);
    JS_FreeCString(ctx, text);
    return result;
}

std::string TakeException(JSContext* ctx) {
    JSValue exception = JS_GetException(ctx);
    std::string message = JsToString(ctx, exception);
    if (message.empty()) message = "unknown JavaScript exception";
    JS_FreeValue(ctx, exception);
    return message;
}

bool DrainJobs(JSContext* ctx, JSRuntime* rt) {
    for (int i = 0; i < 16; ++i) {
        JSContext* jobContext = nullptr;
        const int result = JS_ExecutePendingJob(rt, &jobContext);
        if (result == 0) return true;
        if (result < 0) {
            if (jobContext) TakeException(jobContext);
            return false;
        }
    }
    return true;
}

Json::Value FromJs(JSContext* ctx, JSValueConst value, int depth = 0) {
    if (depth > 16) return Json::Value();
    if (JS_IsUndefined(value) || JS_IsNull(value)) return Json::Value();
    if (JS_IsBool(value)) {
        const int flag = JS_ToBool(ctx, value);
        return Json::Value(flag > 0);
    }
    if (JS_IsNumber(value)) {
        double number = 0.0;
        if (JS_ToFloat64(ctx, &number, value) < 0) {
            TakeException(ctx);
            return Json::Value();
        }
        return Json::Value(number);
    }
    if (JS_IsString(value)) {
        return Json::Value(JsToString(ctx, value));
    }
    if (JS_IsArray(value)) {
        Json::Value array;
        array.type = Json::Value::Array;
        array.data = std::vector<Json::Value>();
        std::int64_t length = 0;
        if (JS_GetLength(ctx, value, &length) < 0) {
            TakeException(ctx);
            return array;
        }
        for (std::int64_t i = 0; i < length && i < 4096; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, value, static_cast<std::uint32_t>(i));
            array.Push(FromJs(ctx, item, depth + 1));
            JS_FreeValue(ctx, item);
        }
        return array;
    }
    if (JS_IsObject(value)) {
        Json::Value object = EmptyObject();
        JSPropertyEnum* properties = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(
                ctx,
                &properties,
                &count,
                value,
                JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
            TakeException(ctx);
            return object;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            const char* key = JS_AtomToCString(ctx, properties[i].atom);
            if (!key) continue;
            JSValue item = JS_GetProperty(ctx, value, properties[i].atom);
            object.Set(key, FromJs(ctx, item, depth + 1));
            JS_FreeValue(ctx, item);
            JS_FreeCString(ctx, key);
        }
        JS_FreePropertyEnum(ctx, properties, count);
        return object;
    }
    return Json::Value();
}

JSValue ToJs(JSContext* ctx, const Json::Value& value) {
    switch (value.type) {
    case Json::Value::Null:
        return JS_NULL;
    case Json::Value::Bool:
        return JS_NewBool(ctx, std::get<bool>(value.data));
    case Json::Value::Number:
        return JS_NewFloat64(ctx, std::get<double>(value.data));
    case Json::Value::String:
        return JsString(ctx, std::get<std::string>(value.data));
    case Json::Value::Array: {
        JSValue array = JS_NewArray(ctx);
        const auto& items = std::get<std::vector<Json::Value>>(value.data);
        for (std::size_t i = 0; i < items.size(); ++i) {
            JS_SetPropertyUint32(ctx, array, static_cast<std::uint32_t>(i), ToJs(ctx, items[i]));
        }
        return array;
    }
    case Json::Value::Object: {
        JSValue object = JS_NewObject(ctx);
        const auto& map = std::get<std::unordered_map<std::string, Json::Value>>(value.data);
        for (const auto& [key, item] : map) {
            JS_SetPropertyStr(ctx, object, key.c_str(), ToJs(ctx, item));
        }
        return object;
    }
    }
    return JS_NULL;
}

std::string ArgString(JSContext* ctx, int argc, JSValueConst* argv, int index) {
    if (index >= argc || !ctx || !argv) return {};
    return JsToString(ctx, argv[index]);
}

double ArgNumber(JSContext* ctx, int argc, JSValueConst* argv, int index, double fallback) {
    if (index >= argc || !argv) return fallback;
    double value = fallback;
    if (JS_ToFloat64(ctx, &value, argv[index]) < 0) {
        TakeException(ctx);
        return fallback;
    }
    return value;
}

bool ArgBool(JSContext* ctx, int argc, JSValueConst* argv, int index, bool fallback) {
    if (index >= argc || !argv) return fallback;
    const int value = JS_ToBool(ctx, argv[index]);
    if (value < 0) {
        TakeException(ctx);
        return fallback;
    }
    return value != 0;
}

int InterruptHandler(JSContext*, void* opaque);

class Instance {
public:
    enum class State {
        Disabled,
        Loading,
        Loaded,
        Error,
        Reloading,
    };

    Manifest manifest;
    std::string directory;
    std::string logPath;

    JSRuntime* runtime = nullptr;
    JSContext* context = nullptr;
    JSValue pluginObject = JS_UNDEFINED;

    std::vector<TimerEntry> timers;
    int nextTimerId = 1;
    std::vector<std::unique_ptr<BindingSlot>> bindings;

    std::string panelSpecJson;
    std::string panelModId;
    bool panelMounted = false;
    bool panelUnmountRequested = false;

    Json::Value storage = EmptyObject();
    std::string storagePath;

    State state = State::Disabled;
    std::string error;
    bool enabled = true;
    bool active = false;
    bool loaded = false;
    bool rendering = false;
    bool interrupted = false;
    double deadlineMs = 0.0;
    int consecutiveErrors = 0;
    int renderErrors = 0;
    int timerErrors = 0;
    std::uint64_t overBudgetCount = 0;
    std::uint64_t memoryBytes = 0;
    double lastCallbackMs = 0.0;
    std::uint64_t lastReloadMs = 0;

    class Budget {
    public:
        Budget(Instance& instance, double budgetMs)
            : instance_(instance), previousDeadline_(instance.deadlineMs) {
            instance_.interrupted = false;
            instance_.deadlineMs = NowMs() + budgetMs;
        }

        ~Budget() {
            instance_.deadlineMs = previousDeadline_;
            instance_.interrupted = false;
        }

    private:
        Instance& instance_;
        double previousDeadline_ = 0.0;
    };

    ~Instance() {
        DisposeJs();
    }

    void SetState(State next) {
        state = next;
    }

    bool HasPermission(const std::string& permission) const {
        if (manifest.permissions.count(permission) != 0) return true;
        if (permission == "game:read" && manifest.permissions.count("game:write") != 0) return true;
        return false;
    }

    void Log(int level, const std::string& message) {
        const char* prefix = level == 2 ? "[error] " : level == 1 ? "[warn] " : "[info] ";
        AppendLog(logPath, "[" + Timestamp() + "] " + prefix + message);
    }

    bool LoadJs(const std::string& source, bool activate);
    bool Activate();
    void Deactivate();
    void DisposeJs();
    bool CallNamed(const char* name, int argc, JSValue* argv, double budgetMs, bool optional = true);
    bool CallValue(JSValue fn, int argc, JSValue* argv, double budgetMs, JSValue* result);
    void TickTimers();
    void Frame(float deltaSeconds, double frameBudgetMs);
    void Render(double budgetMs);
    bool ApplyPanel();
    void UnmountPanel();
    void BindSlot(BindingSlot& slot);
    void ConfigureApi();
    bool SaveStorage();
    void RefreshMemory();

    bool ReadNumber(BindingSlot& slot, double& value);
    bool WriteNumber(BindingSlot& slot, double value);
    bool ReadText(BindingSlot& slot, std::string& value);
    bool WriteText(BindingSlot& slot, const std::string& value);
    bool RunAction(BindingSlot& slot);

private:
    friend int InterruptHandler(JSContext*, void*);
};

std::unique_ptr<Host> g_host;
// 后注册的宿主（例如 XMenu）负责面板与渲染，但未必实现完整的游戏命令。
// 保留上一个宿主作为命令回退，避免插件在切换宿主后丢失 scene/world 等接口。
std::unique_ptr<Host> g_fallbackHost;
std::vector<std::unique_ptr<Instance>> g_instances;
std::unordered_map<std::string, bool> g_enabledSettings;
std::string g_loadedSettingsJson;
bool g_initialized = false;
bool g_managementMounted = false;
bool g_runtimeRenderHooked = false;
Hooks::DrawCallbackId g_runtimeRenderCallback{};
std::uint64_t g_lastSnapshot = 0;
std::string g_snapshotJson = "{}";
bool g_rendering = false;

std::mutex g_actionMutex;
std::vector<std::string> g_pendingReloads;
std::vector<std::pair<std::string, bool>> g_pendingEnabled;

std::thread g_watcher;
std::atomic<bool> g_watcherStop{false};
std::mutex g_watchMutex;
std::vector<WatchTarget> g_watchTargets;
std::map<std::string, std::uint64_t> g_dirtyPlugins;
std::map<std::string, FileStamp> g_watchStamps;

int InterruptHandler(JSContext*, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    if (!instance || instance->deadlineMs <= 0.0) return 0;
    if (static_cast<double>(NowMs()) > instance->deadlineMs) {
        instance->interrupted = true;
        return 1;
    }
    return 0;
}

Instance* FindInstance(const std::string& id) {
    for (auto& instance : g_instances) {
        if (instance && instance->manifest.id == id) return instance.get();
    }
    return nullptr;
}

void SetInstanceState(Instance& instance, Instance::State state, const std::string& error) {
    instance.state = state;
    if (!error.empty()) instance.error = error;
    if (state == Instance::State::Loaded || state == Instance::State::Error) {
        instance.lastReloadMs = NowMs();
    }
}

const char* RuntimeStateName(Instance::State state) {
    switch (state) {
    case Instance::State::Loading:
        return "loading";
    case Instance::State::Loaded:
        return "loaded";
    case Instance::State::Reloading:
        return "reloading";
    case Instance::State::Error:
        return "error";
    case Instance::State::Disabled:
    default:
        return "disabled";
    }
}

bool ParseManifest(
    const std::string& directory,
    const std::string& expectedId,
    Manifest& manifest,
    std::string& error) {
    const std::string path = Join(directory, "plugin.json");
    const Json::Value root = Json::Value::Load(path);
    if (!root.IsObject()) {
        error = "plugin.json missing or invalid";
        return false;
    }

    manifest.id = Trim(root["id"].AsString());
    if (!IsValidPluginId(manifest.id)) {
        error = "invalid plugin id";
        return false;
    }
    if (!expectedId.empty() && manifest.id != expectedId) {
        error = "plugin id does not match directory name";
        return false;
    }
    if (root["apiVersion"].AsInt(kApiVersion) != static_cast<int>(kApiVersion)) {
        error = "unsupported plugin apiVersion";
        return false;
    }

    manifest.name = root["name"].AsString(manifest.id);
    manifest.version = root["version"].AsString("0.0.0");
    manifest.entry = root["entry"].AsString("main.js");
    if (!IsSafeRelativePath(manifest.entry)) {
        error = "entry must be a relative path inside the plugin directory";
        return false;
    }
    manifest.entryPath = Join(directory, manifest.entry);
    if (!Platform::FileExists(manifest.entryPath)) {
        error = "entry file not found: " + manifest.entry;
        return false;
    }
    manifest.globalName = root["global"].AsString("XBasePlugin");
    if (manifest.globalName.empty()) manifest.globalName = "XBasePlugin";
    manifest.hotReload = root["hotReload"].AsBool(true);

    static const std::unordered_set<std::string> allowed = {
        "game:read", "game:write", "panel", "overlay", "storage", "input",
    };
    const Json::Value& permissions = root["permissions"];
    if (permissions.IsArray()) {
        for (std::size_t i = 0; i < permissions.Size(); ++i) {
            const std::string permission = permissions[i].AsString();
            if (allowed.count(permission) == 0) {
                error = "unknown permission: " + permission;
                return false;
            }
            manifest.permissions.insert(permission);
        }
    }

    manifest.watch.clear();
    manifest.watch.push_back("plugin.json");
    manifest.watch.push_back(manifest.entry);
    const Json::Value& watch = root["watch"];
    if (watch.IsArray()) {
        for (std::size_t i = 0; i < watch.Size() && i < 32; ++i) {
            const std::string relative = watch[i].AsString();
            if (!IsSafeRelativePath(relative)) {
                error = "watch entry must stay inside the plugin directory";
                return false;
            }
            manifest.watch.push_back(relative);
        }
    }
    std::sort(manifest.watch.begin(), manifest.watch.end());
    manifest.watch.erase(std::unique(manifest.watch.begin(), manifest.watch.end()), manifest.watch.end());
    return true;
}

std::string PermissionForApi(const std::string& domain) {
    if (domain == "game.read") return "game:read";
    if (domain == "game.write") return "game:write";
    if (domain == "panel") return "panel";
    if (domain == "overlay") return "overlay";
    if (domain == "storage") return "storage";
    if (domain == "input") return "input";
    return {};
}

JSValue ThrowPermission(JSContext* ctx, const char* permission) {
    return JS_ThrowTypeError(ctx, "PermissionDenied: %s", permission);
}

bool CheckPermission(JSContext* ctx, Instance* instance, const char* permission, JSValue* result) {
    if (!instance || !instance->HasPermission(permission)) {
        if (result) *result = ThrowPermission(ctx, permission ? permission : "unknown");
        return false;
    }
    return true;
}

void SetMethod(JSContext* ctx, JSValue object, const char* name, JSCClosure* fn, int length, void* opaque, int magic = 0) {
    JS_SetPropertyStr(
        ctx,
        object,
        name,
        JS_NewCClosure(ctx, fn, name, nullptr, length, magic, opaque));
}

// --- xbase.log ---
JSValue JsLog(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    if (!instance || argc < 1) return JS_UNDEFINED;
    instance->Log(magic, ArgString(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

// --- xbase.storage ---
JSValue JsStorageGet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue result = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "storage", &result)) return result;
    const std::string key = ArgString(ctx, argc, argv, 0);
    const Json::Value* value = ResolveJson(instance->storage, key);
    return value ? ToJs(ctx, *value) : JS_NULL;
}

JSValue JsStorageSet(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue result = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "storage", &result)) return result;
    if (argc < 2) return JS_ThrowTypeError(ctx, "storage.set requires key and value");
    const std::string key = ArgString(ctx, argc, argv, 0);
    if (key.empty()) return JS_ThrowTypeError(ctx, "storage key is empty");
    Json::Value* target = ResolveJsonMutable(instance->storage, key);
    if (!target) return JS_ThrowTypeError(ctx, "invalid storage key");
    Json::Value previous = *target;
    *target = FromJs(ctx, argv[1]);
    if (instance->storage.Serialize(false).size() > 256u * 1024u) {
        // 拒绝写入时也要回滚内存状态，否则下一次读取会拿到超限内容
        *target = std::move(previous);
        return JS_ThrowTypeError(ctx, "plugin storage exceeds 256 KB");
    }
    instance->SaveStorage();
    return JS_NULL;
}

// --- xbase.timers ---
JSValue JsSetTimer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    if (!instance || argc < 2 || !JS_IsFunction(ctx, argv[0])) {
        return JS_ThrowTypeError(ctx, "setTimer requires function and delay");
    }
    // 定时器由帧循环逐个同步执行，数量失控会直接拖垮整帧
    if (instance->timers.size() >= kMaxTimersPerPlugin) {
        return JS_ThrowRangeError(ctx, "too many timers (max %zu)", kMaxTimersPerPlugin);
    }
    const double delay = std::max(0.0, ArgNumber(ctx, argc, argv, 1, 0.0));
    TimerEntry timer;
    timer.id = instance->nextTimerId++;
    timer.delayMs = std::max(1.0, delay);
    timer.repeat = magic != 0;
    timer.armed = instance->active;
    timer.dueMs = timer.armed ? static_cast<double>(NowMs()) + timer.delayMs : 0.0;
    timer.fn = JS_DupValue(ctx, argv[0]);
    instance->timers.push_back(timer);
    return JS_NewInt32(ctx, timer.id);
}

JSValue JsClearTimer(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    if (!instance || argc < 1) return JS_UNDEFINED;
    const int id = static_cast<int>(ArgNumber(ctx, argc, argv, 0, 0.0));
    for (std::size_t i = 0; i < instance->timers.size(); ++i) {
        if (instance->timers[i].id != id) continue;
        JS_FreeValue(ctx, instance->timers[i].fn);
        instance->timers.erase(instance->timers.begin() + static_cast<std::ptrdiff_t>(i));
        break;
    }
    return JS_UNDEFINED;
}

// --- xbase.runtime ---
JSValue JsRuntimeStats(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue object = JS_NewObject(ctx);
    if (!instance) return object;
    instance->RefreshMemory();
    JS_SetPropertyStr(ctx, object, "memoryBytes", JS_NewFloat64(ctx, static_cast<double>(instance->memoryBytes)));
    JS_SetPropertyStr(ctx, object, "lastCallbackMs", JS_NewFloat64(ctx, instance->lastCallbackMs));
    JS_SetPropertyStr(ctx, object, "overBudgetCount", JS_NewFloat64(ctx, static_cast<double>(instance->overBudgetCount)));
    JS_SetPropertyStr(ctx, object, "state", JsString(ctx, RuntimeStateName(instance->state)));
    return object;
}

// --- xbase.game ---
std::string SnapshotJson() {
    if (!g_host) return "{\"worldReady\":false}";
    const std::uint64_t now = NowMs();
    if (now - g_lastSnapshot >= kSnapshotIntervalMs || g_snapshotJson == "{}") {
        g_snapshotJson = g_host->GameSnapshot();
        g_lastSnapshot = now;
    }
    return g_snapshotJson;
}

JSValue JsGameSnapshot(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue result = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "game:read", &result)) return result;
    const Json::Value snapshot = Json::Value::Parse(SnapshotJson());
    return ToJs(ctx, snapshot);
}

JSValue JsGameInvoke(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "game:write", &denied)) return denied;
    if (!g_host || argc < 1) return JS_ThrowTypeError(ctx, "game.invoke requires a command");

    const std::string command = ArgString(ctx, argc, argv, 0);
    const std::string argsJson = argc >= 2 ? FromJs(ctx, argv[1]).Serialize(false) : "{}";
    std::string output;
    std::string error;
    bool ok = g_host->GameInvoke(command, argsJson, output, error);
    if (!ok && g_fallbackHost && StartsWith(error, "UnknownCommand:")) {
        output.clear();
        error.clear();
        ok = g_fallbackHost->GameInvoke(command, argsJson, output, error);
    }
    if (!ok) {
        return JS_ThrowTypeError(ctx, "%s", error.empty() ? "game.invoke failed" : error.c_str());
    }
    return ToJs(ctx, Json::Value::Parse(output.empty() ? "{}" : output));
}

JSValue JsGameRead(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "game:read", &denied)) return denied;
    if (!g_host) return JS_NULL;
    const std::string key = ArgString(ctx, argc, argv, 0);
    const Json::Value snapshot = Json::Value::Parse(SnapshotJson());
    if (key.empty()) return ToJs(ctx, snapshot);
    return ToJs(ctx, snapshot[key]);
}

// --- xbase.input ---
JSValue JsInputDown(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "input", &denied)) return denied;
    if (!g_host || argc < 1) return JS_NewBool(ctx, false);
    return JS_NewBool(ctx, g_host->IsKeyDown(static_cast<int>(ArgNumber(ctx, argc, argv, 0, 0.0))));
}

// --- xbase.panel ---
JSValue JsPanelMount(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (argc < 1) return JS_ThrowTypeError(ctx, "panel.mount requires a spec");

    Json::Value spec;
    if (JS_IsString(argv[0])) {
        spec = Json::Value::Parse(ArgString(ctx, argc, argv, 0));
    } else {
        spec = FromJs(ctx, argv[0]);
    }
    if (!spec.IsObject()) return JS_ThrowTypeError(ctx, "panel.mount spec must be an object");

    const std::string prefix = "plugin." + instance->manifest.id + ".";
    spec.Set("modId", Json::Value("plugin." + instance->manifest.id));
    // 每个插件只拥有自己的 Sidebar，管理页属于 xplugins 自己
    spec.Set("ownerId", Json::Value("plugin." + instance->manifest.id));
    if (spec["title"].AsString().empty()) spec.Set("title", Json::Value(instance->manifest.name));
    spec.Set("version", Json::Value(instance->manifest.version));

    Json::Value& pages = spec["pages"];
    if (!pages.IsArray()) return JS_ThrowTypeError(ctx, "panel spec requires pages");
    for (std::size_t p = 0; p < pages.Size(); ++p) {
        Json::Value& page = pages[p];
        Json::Value& sections = page["sections"];
        for (std::size_t s = 0; s < sections.Size(); ++s) {
            Json::Value& section = sections[s];
            Json::Value& controls = section["controls"];
            for (std::size_t c = 0; c < controls.Size(); ++c) {
                Json::Value& control = controls[c];
                const std::string id = control["id"].AsString();
                if (id.empty() || StartsWith(id, prefix)) continue;
                // 插件只能使用自己的控件命名空间，不能复用其他插件或管理页 ID
                control.Set("id", Json::Value(prefix + id));
            }
        }
    }

    instance->panelSpecJson = spec.Serialize(false);
    instance->panelModId = "plugin." + instance->manifest.id;
    instance->panelUnmountRequested = false;
    if (instance->active && !instance->ApplyPanel()) {
        return JS_ThrowTypeError(ctx, "panel mount failed");
    }
    return JS_NULL;
}

JSValue JsPanelUnmount(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    instance->panelSpecJson.clear();
    instance->panelUnmountRequested = true;
    instance->UnmountPanel();
    return JS_UNDEFINED;
}

std::string PublicPanelId(Instance* instance, const std::string& id) {
    const std::string prefix = "plugin." + instance->manifest.id + ".";
    if (StartsWith(id, prefix)) return id;
    return prefix + id;
}

JSValue JsPanelBindValue(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (argc < 1) return JS_ThrowTypeError(ctx, "panel.bindValue requires an id");
    const std::string publicId = ArgString(ctx, argc, argv, 0);
    auto slot = std::make_unique<BindingSlot>();
    slot->instance = instance;
    slot->publicId = publicId;
    slot->panelId = PublicPanelId(instance, publicId);
    if (argc >= 2 && JS_IsFunction(ctx, argv[1])) slot->read = JS_DupValue(ctx, argv[1]);
    if (argc >= 3 && JS_IsFunction(ctx, argv[2])) slot->write = JS_DupValue(ctx, argv[2]);
    if (instance->active) instance->BindSlot(*slot);
    instance->bindings.push_back(std::move(slot));
    return JS_NULL;
}

JSValue JsPanelBindAction(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (argc < 2 || !JS_IsFunction(ctx, argv[1])) {
        return JS_ThrowTypeError(ctx, "panel.bindAction requires id and function");
    }
    auto slot = std::make_unique<BindingSlot>();
    slot->instance = instance;
    slot->publicId = ArgString(ctx, argc, argv, 0);
    slot->panelId = PublicPanelId(instance, slot->publicId);
    slot->action = JS_DupValue(ctx, argv[1]);
    if (instance->active) instance->BindSlot(*slot);
    instance->bindings.push_back(std::move(slot));
    return JS_NULL;
}

JSValue JsPanelBindText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (argc < 1) return JS_ThrowTypeError(ctx, "panel.bindText requires an id");
    auto slot = std::make_unique<BindingSlot>();
    slot->instance = instance;
    slot->publicId = ArgString(ctx, argc, argv, 0);
    slot->panelId = PublicPanelId(instance, slot->publicId);
    if (argc >= 2 && JS_IsFunction(ctx, argv[1])) slot->textRead = JS_DupValue(ctx, argv[1]);
    if (argc >= 3 && JS_IsFunction(ctx, argv[2])) slot->textWrite = JS_DupValue(ctx, argv[2]);
    if (instance->active) instance->BindSlot(*slot);
    instance->bindings.push_back(std::move(slot));
    return JS_NULL;
}

JSValue JsPanelNotify(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (!g_host || argc < 2) return JS_UNDEFINED;
    g_host->PanelNotifyChanged(
        PublicPanelId(instance, ArgString(ctx, argc, argv, 0)),
        ArgNumber(ctx, argc, argv, 1, 0.0));
    return JS_UNDEFINED;
}

JSValue JsPanelNotifyText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (!g_host || argc < 2) return JS_UNDEFINED;
    g_host->PanelNotifyTextChanged(
        PublicPanelId(instance, ArgString(ctx, argc, argv, 0)),
        ArgString(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

JSValue JsPanelShow(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (g_host) g_host->PanelShow(instance->panelModId);
    return JS_UNDEFINED;
}

JSValue JsPanelHide(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "panel", &denied)) return denied;
    if (g_host) g_host->PanelHide();
    return JS_UNDEFINED;
}

// --- xbase.overlay ---
JSValue JsOverlayText(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "overlay", &denied)) return denied;
    if (!g_host) return JS_UNDEFINED;
    if (!g_rendering) return JS_ThrowTypeError(ctx, "overlay drawing is only allowed in onRender");
    const float x = static_cast<float>(ArgNumber(ctx, argc, argv, 0, 0.0));
    const float y = static_cast<float>(ArgNumber(ctx, argc, argv, 1, 0.0));
    const std::uint32_t color = static_cast<std::uint32_t>(ArgNumber(ctx, argc, argv, 2, 0xFFFFFFFFu));
    g_host->DrawOverlayText(x, y, color, ArgString(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

JSValue JsOverlayRectFilled(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "overlay", &denied)) return denied;
    if (!g_host) return JS_UNDEFINED;
    if (!g_rendering) return JS_ThrowTypeError(ctx, "overlay drawing is only allowed in onRender");
    g_host->DrawRectFilled(
        static_cast<float>(ArgNumber(ctx, argc, argv, 0, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 1, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 2, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 3, 0.0)),
        static_cast<std::uint32_t>(ArgNumber(ctx, argc, argv, 4, 0xFFFFFFFFu)));
    return JS_UNDEFINED;
}

JSValue JsOverlayRect(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "overlay", &denied)) return denied;
    if (!g_host) return JS_UNDEFINED;
    if (!g_rendering) return JS_ThrowTypeError(ctx, "overlay drawing is only allowed in onRender");
    g_host->DrawRect(
        static_cast<float>(ArgNumber(ctx, argc, argv, 0, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 1, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 2, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 3, 0.0)),
        static_cast<std::uint32_t>(ArgNumber(ctx, argc, argv, 4, 0xFFFFFFFFu)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 5, 1.0)));
    return JS_UNDEFINED;
}

JSValue JsOverlayLine(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "overlay", &denied)) return denied;
    if (!g_host) return JS_UNDEFINED;
    if (!g_rendering) return JS_ThrowTypeError(ctx, "overlay drawing is only allowed in onRender");
    g_host->DrawLine(
        static_cast<float>(ArgNumber(ctx, argc, argv, 0, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 1, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 2, 0.0)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 3, 0.0)),
        static_cast<std::uint32_t>(ArgNumber(ctx, argc, argv, 4, 0xFFFFFFFFu)),
        static_cast<float>(ArgNumber(ctx, argc, argv, 5, 1.0)));
    return JS_UNDEFINED;
}

JSValue JsOverlayDisplaySize(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    JSValue denied = JS_UNDEFINED;
    if (!CheckPermission(ctx, instance, "overlay", &denied)) return denied;
    float width = 0.0f;
    float height = 0.0f;
    if (g_host) g_host->DisplaySize(width, height);
    JSValue object = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, object, "width", JS_NewFloat64(ctx, width));
    JS_SetPropertyStr(ctx, object, "height", JS_NewFloat64(ctx, height));
    return object;
}

JSValue JsMessage(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    if (!instance || argc < 1) return JS_UNDEFINED;
    if (g_host) g_host->QueueMessage(ArgString(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

JSValue JsLogMemory(JSContext* ctx, JSValueConst, int, JSValueConst*, int, void* opaque) {
    auto* instance = static_cast<Instance*>(opaque);
    instance->RefreshMemory();
    return JS_NewFloat64(ctx, static_cast<double>(instance->memoryBytes));
}

void Instance::ConfigureApi() {
    JSValue global = JS_GetGlobalObject(context);
    JSValue api = JS_NewObject(context);

    JS_SetPropertyStr(context, api, "version", JsString(context, XBase::GetVersionString()));
    JS_SetPropertyStr(context, api, "apiVersion", JS_NewInt32(context, static_cast<int>(kApiVersion)));

    JSValue log = JS_NewObject(context);
    SetMethod(context, log, "info", &JsLog, 1, this, 0);
    SetMethod(context, log, "warn", &JsLog, 1, this, 1);
    SetMethod(context, log, "error", &JsLog, 1, this, 2);
    JS_SetPropertyStr(context, api, "log", log);

    JSValue storage = JS_NewObject(context);
    SetMethod(context, storage, "get", &JsStorageGet, 1, this);
    SetMethod(context, storage, "set", &JsStorageSet, 2, this);
    JS_SetPropertyStr(context, api, "storage", storage);

    JSValue timers = JS_NewObject(context);
    SetMethod(context, timers, "setTimeout", &JsSetTimer, 2, this, 0);
    SetMethod(context, timers, "setInterval", &JsSetTimer, 2, this, 1);
    SetMethod(context, timers, "clearTimeout", &JsClearTimer, 1, this);
    SetMethod(context, timers, "clearInterval", &JsClearTimer, 1, this);
    JS_SetPropertyStr(context, api, "timers", timers);

    JSValue runtime = JS_NewObject(context);
    SetMethod(context, runtime, "stats", &JsRuntimeStats, 0, this);
    SetMethod(context, runtime, "memoryBytes", &JsLogMemory, 0, this);
    JS_SetPropertyStr(context, api, "runtime", runtime);

    JSValue game = JS_NewObject(context);
    SetMethod(context, game, "snapshot", &JsGameSnapshot, 0, this);
    SetMethod(context, game, "read", &JsGameRead, 1, this);
    SetMethod(context, game, "invoke", &JsGameInvoke, 2, this);
    JS_SetPropertyStr(context, api, "game", game);

    JSValue input = JS_NewObject(context);
    SetMethod(context, input, "isDown", &JsInputDown, 1, this);
    JS_SetPropertyStr(context, api, "input", input);

    JSValue panel = JS_NewObject(context);
    SetMethod(context, panel, "mount", &JsPanelMount, 1, this);
    SetMethod(context, panel, "unmount", &JsPanelUnmount, 0, this);
    SetMethod(context, panel, "bindValue", &JsPanelBindValue, 3, this);
    SetMethod(context, panel, "bindAction", &JsPanelBindAction, 2, this);
    SetMethod(context, panel, "bindText", &JsPanelBindText, 3, this);
    SetMethod(context, panel, "notify", &JsPanelNotify, 2, this);
    SetMethod(context, panel, "notifyText", &JsPanelNotifyText, 2, this);
    SetMethod(context, panel, "show", &JsPanelShow, 0, this);
    SetMethod(context, panel, "hide", &JsPanelHide, 0, this);
    JS_SetPropertyStr(context, api, "panel", panel);

    JSValue overlay = JS_NewObject(context);
    SetMethod(context, overlay, "text", &JsOverlayText, 4, this);
    SetMethod(context, overlay, "rectFilled", &JsOverlayRectFilled, 5, this);
    SetMethod(context, overlay, "rect", &JsOverlayRect, 6, this);
    SetMethod(context, overlay, "line", &JsOverlayLine, 6, this);
    SetMethod(context, overlay, "displaySize", &JsOverlayDisplaySize, 0, this);
    JS_SetPropertyStr(context, api, "overlay", overlay);

    JSValue host = JS_NewObject(context);
    SetMethod(context, host, "message", &JsMessage, 1, this);
    JS_SetPropertyStr(context, api, "host", host);

    JS_SetPropertyStr(context, global, "xbase", api);
    JS_FreeValue(context, global);
}

bool Instance::CallValue(JSValue fn, int argc, JSValue* argv, double budgetMs, JSValue* result) {
    if (!context || !JS_IsFunction(context, fn)) return true;
    Budget budget(*this, budgetMs);
    const std::uint64_t start = NowMs();
    JSValue callResult = JS_Call(context, fn, JS_UNDEFINED, argc, argv);
    lastCallbackMs = static_cast<double>(NowMs() - start);
    const bool ok = !JS_IsException(callResult);
    if (!ok) {
        error = TakeException(context);
        Log(2, error);
        ++consecutiveErrors;
    } else {
        consecutiveErrors = 0;
        if (!DrainJobs(context, runtime)) {
            error = "pending promise rejection";
            Log(2, error);
        }
    }
    if (interrupted) ++overBudgetCount;
    if (result) {
        *result = callResult;
    } else {
        JS_FreeValue(context, callResult);
    }
    return ok;
}

bool Instance::CallNamed(const char* name, int argc, JSValue* argv, double budgetMs, bool optional) {
    if (!context || !loaded) return optional;
    JSValue function = JS_GetPropertyStr(context, pluginObject, name);
    if (!JS_IsFunction(context, function)) {
        JS_FreeValue(context, function);
        return optional;
    }
    JSValue result = JS_UNDEFINED;
    const bool ok = CallValue(function, argc, argv, budgetMs, &result);
    JS_FreeValue(context, result);
    JS_FreeValue(context, function);
    return ok;
}

bool Instance::LoadJs(const std::string& source, bool activateNow) {
    DisposeJs();
    state = State::Loading;

    runtime = JS_NewRuntime();
    if (!runtime) {
        SetInstanceState(*this, State::Error, "JS_NewRuntime failed");
        return false;
    }
    JS_SetMemoryLimit(runtime, kMemoryLimit);
    JS_SetMaxStackSize(runtime, kStackLimit);
    JS_SetInterruptHandler(runtime, &InterruptHandler, this);

    context = JS_NewContext(runtime);
    if (!context) {
        SetInstanceState(*this, State::Error, "JS_NewContext failed");
        DisposeJs();
        return false;
    }
    JS_SetContextOpaque(context, this);
    ConfigureApi();

    const std::string filename = manifest.entryPath;
    JSValue evalResult = JS_Eval(
        context,
        source.data(),
        source.size(),
        filename.c_str(),
        JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(evalResult)) {
        error = TakeException(context);
        Log(2, "load failed: " + error);
        JS_FreeValue(context, evalResult);
        DisposeJs();
        SetInstanceState(*this, State::Error, error);
        return false;
    }
    JS_FreeValue(context, evalResult);

    JSValue global = JS_GetGlobalObject(context);
    pluginObject = JS_GetPropertyStr(context, global, manifest.globalName.c_str());
    if (!JS_IsObject(pluginObject)) {
        JS_FreeValue(context, pluginObject);
        pluginObject = JS_DupValue(context, global);
    }
    JS_FreeValue(context, global);
    loaded = true;

    if (!CallNamed("onLoad", 0, nullptr, kInitBudgetMs)) {
        SetInstanceState(*this, State::Error, error.empty() ? "onLoad failed" : error);
        DisposeJs();
        return false;
    }
    SetInstanceState(*this, State::Loaded, {});
    if (activateNow && !Activate()) return false;
    return true;
}

void Instance::RefreshMemory() {
    if (!runtime) {
        memoryBytes = 0;
        return;
    }
    JSMemoryUsage usage{};
    JS_ComputeMemoryUsage(runtime, &usage);
    memoryBytes = static_cast<std::uint64_t>(std::max<std::int64_t>(0, usage.malloc_size));
}

bool Instance::SaveStorage() {
    if (storagePath.empty()) return false;
    return SaveJsonAtomic(storagePath, storage);
}

bool Instance::ApplyPanel() {
    if (!g_host || panelSpecJson.empty()) return true;
    if (!g_host->PanelMount(panelSpecJson)) {
        error = "Panel mount rejected";
        Log(1, error);
        return false;
    }
    panelMounted = true;
    for (auto& slot : bindings) BindSlot(*slot);
    return true;
}

void Instance::UnmountPanel() {
    if (!g_host || !panelMounted || panelModId.empty()) return;
    g_host->PanelUnmount(panelModId);
    panelMounted = false;
    for (auto& slot : bindings) slot->applied = false;
}

double ReadNumberThunk(void* opaque);
void WriteNumberThunk(double value, void* opaque);
int ReadTextThunk(char* buffer, std::uint32_t capacity, void* opaque);
void WriteTextThunk(const char* value, void* opaque);
void RunActionThunk(void* opaque);

void Instance::BindSlot(BindingSlot& slot) {
    if (!g_host) return;
    if (slot.read != JS_UNDEFINED || slot.write != JS_UNDEFINED) {
        if (g_host->PanelBindValue(slot.panelId, &ReadNumberThunk, &WriteNumberThunk, &slot)) {
            slot.applied = true;
        }
    }
    if (slot.action != JS_UNDEFINED) {
        if (g_host->PanelBindAction(slot.panelId, &RunActionThunk, &slot)) {
            slot.applied = true;
        }
    }
    if (slot.textRead != JS_UNDEFINED || slot.textWrite != JS_UNDEFINED) {
        if (g_host->PanelBindText(slot.panelId, &ReadTextThunk, &WriteTextThunk, &slot)) {
            slot.applied = true;
        }
    }
}

bool Instance::ReadNumber(BindingSlot& slot, double& value) {
    if (slot.read == JS_UNDEFINED) return false;
    JSValue result = JS_UNDEFINED;
    if (!CallValue(slot.read, 0, nullptr, kTimerBudgetMs, &result)) return false;
    if (JS_ToFloat64(context, &value, result) < 0) {
        TakeException(context);
        JS_FreeValue(context, result);
        return false;
    }
    JS_FreeValue(context, result);
    return true;
}

bool Instance::WriteNumber(BindingSlot& slot, double value) {
    if (slot.write == JS_UNDEFINED) return false;
    JSValue argument = JS_NewFloat64(context, value);
    const bool ok = CallValue(slot.write, 1, &argument, kTimerBudgetMs, nullptr);
    JS_FreeValue(context, argument);
    return ok;
}

bool Instance::ReadText(BindingSlot& slot, std::string& value) {
    if (slot.textRead == JS_UNDEFINED) return false;
    JSValue result = JS_UNDEFINED;
    if (!CallValue(slot.textRead, 0, nullptr, kTimerBudgetMs, &result)) return false;
    value = JsToString(context, result);
    JS_FreeValue(context, result);
    return true;
}

bool Instance::WriteText(BindingSlot& slot, const std::string& value) {
    if (slot.textWrite == JS_UNDEFINED) return false;
    JSValue argument = JsString(context, value);
    const bool ok = CallValue(slot.textWrite, 1, &argument, kTimerBudgetMs, nullptr);
    JS_FreeValue(context, argument);
    return ok;
}

bool Instance::RunAction(BindingSlot& slot) {
    if (slot.action == JS_UNDEFINED) return false;
    return CallValue(slot.action, 0, nullptr, kTimerBudgetMs, nullptr);
}

double ReadNumberThunk(void* opaque) {
    auto* slot = static_cast<BindingSlot*>(opaque);
    double value = 0.0;
    if (!slot || !slot->instance || !slot->instance->ReadNumber(*slot, value)) return 0.0;
    return value;
}

void WriteNumberThunk(double value, void* opaque) {
    auto* slot = static_cast<BindingSlot*>(opaque);
    if (slot && slot->instance) slot->instance->WriteNumber(*slot, value);
}

int ReadTextThunk(char* buffer, std::uint32_t capacity, void* opaque) {
    auto* slot = static_cast<BindingSlot*>(opaque);
    std::string value;
    if (!slot || !slot->instance || !slot->instance->ReadText(*slot, value)) return 0;
    const std::size_t needed = value.size() + 1;
    if (buffer && capacity >= needed) std::memcpy(buffer, value.c_str(), needed);
    return static_cast<int>(needed);
}

void WriteTextThunk(const char* value, void* opaque) {
    auto* slot = static_cast<BindingSlot*>(opaque);
    if (slot && slot->instance) slot->instance->WriteText(*slot, value ? value : "");
}

void RunActionThunk(void* opaque) {
    auto* slot = static_cast<BindingSlot*>(opaque);
    if (slot && slot->instance) slot->instance->RunAction(*slot);
}

bool Instance::Activate() {
    if (!loaded || active) return true;
    if (!ApplyPanel()) return false;
    active = true;
    renderErrors = 0;
    timerErrors = 0;
    for (auto& timer : timers) {
        if (timer.armed) continue;
        timer.armed = true;
        timer.dueMs = static_cast<double>(NowMs()) + timer.delayMs;
    }
    if (!CallNamed("onEnable", 0, nullptr, kInitBudgetMs)) {
        active = false;
        UnmountPanel();
        SetInstanceState(*this, State::Error, error.empty() ? "onEnable failed" : error);
        return false;
    }
    SetInstanceState(*this, State::Loaded, {});
    return true;
}

void Instance::Deactivate() {
    if (!loaded) return;
    if (active) {
        CallNamed("onDisable", 0, nullptr, kInitBudgetMs, true);
    }
    active = false;
    UnmountPanel();
    for (auto& timer : timers) timer.armed = false;
}

void Instance::DisposeJs() {
    UnmountPanel();
    if (context) {
        for (auto& timer : timers) {
            if (timer.fn != JS_UNDEFINED) JS_FreeValue(context, timer.fn);
            timer.fn = JS_UNDEFINED;
        }
        for (auto& slot : bindings) {
            if (slot->read != JS_UNDEFINED) JS_FreeValue(context, slot->read);
            if (slot->write != JS_UNDEFINED) JS_FreeValue(context, slot->write);
            if (slot->textRead != JS_UNDEFINED) JS_FreeValue(context, slot->textRead);
            if (slot->textWrite != JS_UNDEFINED) JS_FreeValue(context, slot->textWrite);
            if (slot->action != JS_UNDEFINED) JS_FreeValue(context, slot->action);
            slot->read = JS_UNDEFINED;
            slot->write = JS_UNDEFINED;
            slot->textRead = JS_UNDEFINED;
            slot->textWrite = JS_UNDEFINED;
            slot->action = JS_UNDEFINED;
        }
        if (pluginObject != JS_UNDEFINED) JS_FreeValue(context, pluginObject);
        pluginObject = JS_UNDEFINED;
    }
    timers.clear();
    bindings.clear();
    if (context) {
        JS_FreeContext(context);
        context = nullptr;
    }
    if (runtime) {
        JS_FreeRuntime(runtime);
        runtime = nullptr;
    }
    loaded = false;
    active = false;
    panelMounted = false;
}

void Instance::TickTimers() {
    if (!active || !context) return;
    const double now = static_cast<double>(NowMs());
    const std::uint64_t budgetStart = NowMs();
    bool timerFailed = false;
    std::size_t index = 0;
    while (index < timers.size()) {
        // 单个定时器有 5ms 预算，但数量很多时仍会拖住整帧；到期未执行的留到下一帧
        if (NowMs() - budgetStart > kFrameBudgetMs) break;
        if (!timers[index].armed || timers[index].dueMs > now) {
            ++index;
            continue;
        }

        const int id = timers[index].id;
        const JSValue fn = timers[index].fn;
        const bool repeat = timers[index].repeat;
        const double delay = timers[index].delayMs;

        JSValue result = JS_UNDEFINED;
        if (!CallValue(fn, 0, nullptr, kTimerBudgetMs, &result)) timerFailed = true;
        JS_FreeValue(context, result);

        // 回调可能清掉自己或别的定时器，重新按 id 定位，不能继续用旧引用
        auto current = std::find_if(timers.begin(), timers.end(), [id](const TimerEntry& timer) {
            return timer.id == id;
        });
        if (current == timers.end()) {
            if (index > timers.size()) index = timers.size();
            continue;
        }
        if (repeat) {
            current->dueMs = static_cast<double>(NowMs()) + std::max(16.0, delay);
            ++index;
        } else {
            JS_FreeValue(context, current->fn);
            timers.erase(current);
        }
    }
    // onFrame 成功会清零 consecutiveErrors，定时器异常需要单独累计
    if (!timerFailed) {
        timerErrors = 0;
    } else if (++timerErrors >= 3) {
        Deactivate();
        SetInstanceState(*this, State::Error, "disabled after repeated timer errors");
    }
}

void Instance::Frame(float deltaSeconds, double frameBudget) {
    if (!active || !loaded) return;
    const std::uint64_t start = NowMs();
    JSValue argument = JS_NewFloat64(context, deltaSeconds);
    CallNamed("onFrame", 1, &argument, frameBudget);
    JS_FreeValue(context, argument);
    TickTimers();
    if (static_cast<double>(NowMs() - start) > frameBudget) {
        ++overBudgetCount;
    }
    if (consecutiveErrors >= 3) {
        Deactivate();
        SetInstanceState(*this, State::Error, "disabled after repeated callback errors");
    }
}

void Instance::Render(double budget) {
    if (!active || !loaded) return;
    rendering = true;
    const bool ok = CallNamed("onRender", 0, nullptr, budget);
    rendering = false;
    if (ok) {
        renderErrors = 0;
        return;
    }
    // onFrame 成功会把 consecutiveErrors 清零，Overlay 的持续异常需要单独计数
    if (++renderErrors >= 3) {
        Deactivate();
        SetInstanceState(*this, State::Error, "disabled after repeated onRender errors");
    }
}

enum class ManagementKind {
    Number,
    Text,
    Action,
};

struct ManagementBinding {
    ManagementKind kind = ManagementKind::Number;
    std::string pluginId;
    int action = 0;
};

std::string g_managementSignature;
std::vector<std::unique_ptr<ManagementBinding>> g_managementBindings;

std::string FormatBytes(std::uint64_t bytes) {
    char buffer[32]{};
    if (bytes >= 1024u * 1024u) {
        std::snprintf(buffer, sizeof(buffer), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024u) {
        std::snprintf(buffer, sizeof(buffer), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buffer;
}

std::string ManagementStatus(const Instance& instance) {
    const char* state = RuntimeStateName(instance.state);
    char frame[48]{};
    std::snprintf(frame, sizeof(frame), "%.1f ms", instance.lastCallbackMs);
    std::string text = std::string(state) + " · " + FormatBytes(instance.memoryBytes)
        + " · frame " + frame
        + " · over " + std::to_string(instance.overBudgetCount);
    if (!instance.error.empty()) text += " · " + instance.error;
    return text;
}

double ManagementReadNumber(void* opaque) {
    auto* binding = static_cast<ManagementBinding*>(opaque);
    Instance* instance = binding ? FindInstance(binding->pluginId) : nullptr;
    return instance && instance->enabled ? 1.0 : 0.0;
}

void ManagementWriteNumber(double value, void* opaque) {
    auto* binding = static_cast<ManagementBinding*>(opaque);
    if (!binding) return;
    std::lock_guard<std::mutex> lock(g_actionMutex);
    g_pendingEnabled.emplace_back(binding->pluginId, value >= 0.5);
}

int ManagementReadText(char* buffer, std::uint32_t capacity, void* opaque) {
    auto* binding = static_cast<ManagementBinding*>(opaque);
    Instance* instance = binding ? FindInstance(binding->pluginId) : nullptr;
    std::string text = instance ? ManagementStatus(*instance) : "not found";
    const std::size_t needed = text.size() + 1;
    if (buffer && capacity >= needed) std::memcpy(buffer, text.c_str(), needed);
    return static_cast<int>(needed);
}

void ManagementRunAction(void* opaque) {
    auto* binding = static_cast<ManagementBinding*>(opaque);
    if (!binding) return;
    if (binding->action == 1) {
        OpenLog(binding->pluginId);
        return;
    }
    std::lock_guard<std::mutex> lock(g_actionMutex);
    g_pendingReloads.push_back(binding->pluginId);
}

std::string ManagementSignature() {
    std::string signature;
    for (const auto& instance : g_instances) {
        if (!instance) continue;
        signature += instance->manifest.id + "|" + instance->manifest.name + "|"
            + instance->manifest.version + "|";
    }
    return signature;
}

Json::Value ManagementAction(const std::string& id, const char* label) {
    Json::Value control = EmptyObject();
    control.Set("kind", Json::Value("action"));
    control.Set("id", Json::Value(id));
    control.Set("label", Json::Value(label));
    return control;
}

std::string ManagementSpec() {
    Json::Value root = EmptyObject();
    root.Set("modId", Json::Value("xplugins"));
    root.Set("ownerId", Json::Value("xplugins"));
    root.Set("title", Json::Value("XPlugins"));
    root.Set("subtitle", Json::Value("XBase plugin runtime"));
    root.Set("version", Json::Value(XBase::GetVersionString()));

    Json::Value pages;
    pages.type = Json::Value::Array;
    pages.data = std::vector<Json::Value>();
    Json::Value page = EmptyObject();
    page.Set("id", Json::Value("plugins"));
    page.Set("label", Json::Value("Plugins"));
    Json::Value sections;
    sections.type = Json::Value::Array;
    sections.data = std::vector<Json::Value>();

    Json::Value header = EmptyObject();
    header.Set("id", Json::Value("xplugins.header"));
    header.Set("label", Json::Value(""));
    Json::Value headerControls;
    headerControls.type = Json::Value::Array;
    headerControls.data = std::vector<Json::Value>();
    Json::Value heading = EmptyObject();
    heading.Set("kind", Json::Value("heading"));
    heading.Set("id", Json::Value("xplugins.header.title"));
    heading.Set("label", Json::Value("XPlugins"));
    heading.Set("hint", Json::Value("XBase\\Plugins，保存即热更新"));
    headerControls.Push(heading);
    header.Set("controls", headerControls);
    sections.Push(header);

    for (const auto& instance : g_instances) {
        if (!instance) continue;
        Json::Value section = EmptyObject();
        section.Set("id", Json::Value("plugin." + instance->manifest.id));
        section.Set("label", Json::Value(instance->manifest.name + " " + instance->manifest.version));
        section.Set("hint", Json::Value(instance->manifest.id));
        Json::Value controls;
        controls.type = Json::Value::Array;
        controls.data = std::vector<Json::Value>();

        Json::Value status = EmptyObject();
        status.Set("kind", Json::Value("text"));
        status.Set("id", Json::Value("xplugins." + instance->manifest.id + ".status"));
        status.Set("label", Json::Value(""));
        status.Set("readOnly", Json::Value(true));
        controls.Push(status);

        Json::Value toggle = EmptyObject();
        toggle.Set("kind", Json::Value("toggle"));
        toggle.Set("id", Json::Value("xplugins." + instance->manifest.id + ".enabled"));
        toggle.Set("label", Json::Value("Enabled"));
        controls.Push(toggle);
        controls.Push(ManagementAction("xplugins." + instance->manifest.id + ".reload", "Reload"));
        controls.Push(ManagementAction("xplugins." + instance->manifest.id + ".log", "Open log"));

        section.Set("controls", controls);
        sections.Push(section);
    }

    page.Set("sections", sections);
    pages.Push(page);
    root.Set("pages", pages);
    return root.Serialize(false);
}

void MountManagementPanel() {
    if (!g_host) return;
    const std::string signature = ManagementSignature();
    if (g_managementMounted && signature == g_managementSignature) return;
    if (!g_host->PanelMount(ManagementSpec())) return;

    std::vector<std::unique_ptr<ManagementBinding>> next;
    for (const auto& instance : g_instances) {
        if (!instance) continue;
        const std::string& id = instance->manifest.id;

        auto toggle = std::make_unique<ManagementBinding>();
        toggle->kind = ManagementKind::Number;
        toggle->pluginId = id;
        g_host->PanelBindValue("xplugins." + id + ".enabled", &ManagementReadNumber, &ManagementWriteNumber, toggle.get());
        next.push_back(std::move(toggle));

        auto text = std::make_unique<ManagementBinding>();
        text->kind = ManagementKind::Text;
        text->pluginId = id;
        g_host->PanelBindText("xplugins." + id + ".status", &ManagementReadText, nullptr, text.get());
        next.push_back(std::move(text));

        auto reload = std::make_unique<ManagementBinding>();
        reload->kind = ManagementKind::Action;
        reload->pluginId = id;
        reload->action = 0;
        g_host->PanelBindAction("xplugins." + id + ".reload", &ManagementRunAction, reload.get());
        next.push_back(std::move(reload));

        auto log = std::make_unique<ManagementBinding>();
        log->kind = ManagementKind::Action;
        log->pluginId = id;
        log->action = 1;
        g_host->PanelBindAction("xplugins." + id + ".log", &ManagementRunAction, log.get());
        next.push_back(std::move(log));
    }

    // 新回调装好后再释放旧绑定对象，避免网页恰好读取到悬空指针
    g_managementBindings = std::move(next);
    g_managementMounted = true;
    g_managementSignature = signature;
    EngineLog("XPlugins management panel mounted: " + std::to_string(g_instances.size()) + " plugins");
}

void UnmountManagementPanel() {
    if (g_managementMounted && g_host) g_host->PanelUnmount("xplugins");
    g_managementMounted = false;
    g_managementSignature.clear();
    g_managementBindings.clear();
}

Json::Value StatusValue(const Instance& instance) {
    Json::Value value = EmptyObject();
    value.Set("id", Json::Value(instance.manifest.id));
    value.Set("name", Json::Value(instance.manifest.name));
    value.Set("version", Json::Value(instance.manifest.version));
    value.Set("enabled", Json::Value(instance.enabled));
    value.Set("loaded", Json::Value(instance.loaded));
    value.Set("active", Json::Value(instance.active));
    value.Set("state", Json::Value(RuntimeStateName(instance.state)));
    value.Set("error", Json::Value(instance.error));
    value.Set("memoryBytes", Json::Value(static_cast<double>(instance.memoryBytes)));
    value.Set("lastCallbackMs", Json::Value(instance.lastCallbackMs));
    value.Set("overBudgetCount", Json::Value(static_cast<double>(instance.overBudgetCount)));
    value.Set("lastReloadMs", Json::Value(static_cast<double>(instance.lastReloadMs)));
    return value;
}

bool LoadEnabledSettings() {
    g_enabledSettings.clear();
    const Json::Value root = Json::Value::Load(GlobalSettingsPath());
    if (root.IsObject()) {
        const Json::Value& enabled = root["enabled"];
        if (enabled.IsObject()) {
            for (const std::string& key : enabled.Keys()) {
                g_enabledSettings[key] = enabled[key].AsBool(true);
            }
        }
        g_loadedSettingsJson = root.Serialize(false);
    }
    return true;
}

bool SaveEnabledSettings() {
    Json::Value root = EmptyObject();
    root.Set("schema", Json::Value(1));
    Json::Value reload = EmptyObject();
    reload.Set("auto", Json::Value(true));
    reload.Set("debounceMs", Json::Value(static_cast<double>(kDebounceMs)));
    root.Set("reload", reload);
    Json::Value enabled = EmptyObject();
    for (const auto& [id, value] : g_enabledSettings) {
        enabled.Set(id, Json::Value(value));
    }
    root.Set("enabled", enabled);
    const std::string serialized = root.Serialize(false);
    if (serialized == g_loadedSettingsJson) return true;
    if (!SaveJsonAtomic(GlobalSettingsPath(), root)) return false;
    g_loadedSettingsJson = serialized;
    return true;
}

void RebuildWatchTargets() {
    std::lock_guard<std::mutex> lock(g_watchMutex);
    g_watchTargets.clear();
    for (const auto& instance : g_instances) {
        if (!instance || instance->manifest.watch.empty()) continue;
        for (const std::string& relative : instance->manifest.watch) {
            g_watchTargets.push_back({instance->manifest.id, Join(instance->directory, relative)});
        }
    }
}

void WatchThread() {
    while (!g_watcherStop.load()) {
        std::vector<WatchTarget> targets;
        {
            std::lock_guard<std::mutex> lock(g_watchMutex);
            targets = g_watchTargets;
        }
        const bool seedOnly = g_watchStamps.empty();
        std::map<std::string, FileStamp> next;
        for (const WatchTarget& target : targets) {
            const FileStamp stamp = StatFile(target.path);
            next[target.path] = stamp;
            if (seedOnly) continue;
            auto previous = g_watchStamps.find(target.path);
            // 新增目标只建立基线，避免插件首次加载后立刻被误判为热更新
            if (previous != g_watchStamps.end() && !(previous->second == stamp)) {
                std::lock_guard<std::mutex> lock(g_watchMutex);
                g_dirtyPlugins[target.pluginId] = NowMs();
            }
        }
        g_watchStamps.swap(next);
        Sleep(static_cast<DWORD>(kWatchIntervalMs));
    }
}

void StartWatcher() {
    if (g_watcher.joinable()) return;
    g_watcherStop = false;
    g_watcher = std::thread(WatchThread);
}

void StopWatcher() {
    g_watcherStop = true;
    if (g_watcher.joinable()) g_watcher.join();
}

void RegisterPluginWebMethods() {
    XBase::WebBridge::RegisterMethod("xplugins.list", [](const Json::Value&) {
        return Json::Value::Parse(ListJson());
    });
    XBase::WebBridge::RegisterMethod("xplugins.reload", [](const Json::Value& params) {
        QueueReload(params["id"].AsString());
        Json::Value result = EmptyObject();
        result.Set("queued", Json::Value(true));
        return result;
    });
    XBase::WebBridge::RegisterMethod("xplugins.setEnabled", [](const Json::Value& params) {
        QueueSetEnabled(params["id"].AsString(), params["enabled"].AsBool(true));
        Json::Value result = EmptyObject();
        result.Set("queued", Json::Value(true));
        return result;
    });
    XBase::WebBridge::RegisterMethod("xplugins.openLog", [](const Json::Value& params) {
        OpenLog(params["id"].AsString());
        return EmptyObject();
    });
}

bool LoadInstance(Instance& instance) {
    std::string source;
    if (!Platform::ReadTextFile(instance.manifest.entryPath, source)) {
        SetInstanceState(instance, Instance::State::Error, "failed to read entry file");
        return false;
    }
    return instance.LoadJs(source, true);
}

void ScanPlugins(bool initial) {
    if (!Platform::EnsureDirectory(Platform::PluginsDirectory())) {
        EngineLog("failed to create XBase\\Plugins");
    }
    LoadEnabledSettings();

    std::set<std::string> found;
    for (const std::string& name : Platform::ListDirectories(Platform::PluginsDirectory())) {
        const std::string directory = Platform::PluginDirectory(name.c_str());
        const std::string manifestPath = Join(directory, "plugin.json");
        if (!Platform::FileExists(manifestPath)) continue;

        Manifest manifest;
        std::string error;
        if (!ParseManifest(directory, name, manifest, error)) {
            auto instance = std::make_unique<Instance>();
            instance->manifest.id = name;
            instance->manifest.name = name;
            instance->manifest.version = "0.0.0";
            instance->directory = directory;
            instance->logPath = Join(directory, "plugin.log");
            instance->enabled = true;
            SetInstanceState(*instance, Instance::State::Error, error);
            found.insert(name);

            bool exists = false;
            for (auto& current : g_instances) {
                if (current && current->manifest.id == name) {
                    current->error = "manifest invalid; previous instance kept: " + error;
                    exists = true;
                    break;
                }
            }
            if (!exists) g_instances.push_back(std::move(instance));
            continue;
        }
        found.insert(manifest.id);

        Instance* existing = FindInstance(manifest.id);
        if (!existing) {
            auto instance = std::make_unique<Instance>();
            instance->manifest = manifest;
            instance->directory = directory;
            instance->logPath = PluginLogPath(manifest.id);
            instance->storagePath = Join(directory, "config.json");
            const Json::Value loadedStorage = Json::Value::Load(instance->storagePath);
            if (loadedStorage.IsObject()) instance->storage = loadedStorage;
            instance->enabled = g_enabledSettings.count(manifest.id) ? g_enabledSettings[manifest.id] : true;
            g_instances.push_back(std::move(instance));
            existing = g_instances.back().get();
        } else {
            existing->directory = directory;
            existing->manifest = manifest;
            existing->enabled = g_enabledSettings.count(manifest.id) ? g_enabledSettings[manifest.id] : existing->enabled;
        }

        if (existing->enabled && !existing->loaded) {
            LoadInstance(*existing);
        }
        if (!existing->enabled && existing->loaded) {
            existing->Deactivate();
            existing->DisposeJs();
            SetInstanceState(*existing, Instance::State::Disabled, {});
        }
    }

    for (auto it = g_instances.begin(); it != g_instances.end();) {
        if (!found.count((*it)->manifest.id)) {
            (*it)->Deactivate();
            (*it)->DisposeJs();
            it = g_instances.erase(it);
        } else {
            ++it;
        }
    }

    RebuildWatchTargets();
    if (initial) EngineLog("plugin scan complete: " + std::to_string(g_instances.size()) + " entries");
}

void DrainPendingActions() {
    std::vector<std::string> reloads;
    std::vector<std::pair<std::string, bool>> enabled;
    {
        std::lock_guard<std::mutex> lock(g_actionMutex);
        reloads.swap(g_pendingReloads);
        enabled.swap(g_pendingEnabled);
    }
    for (const auto& id : reloads) Reload(id);
    for (const auto& [id, value] : enabled) SetEnabled(id, value);
}

void DrainDirtyPlugins() {
    const std::uint64_t now = NowMs();
    std::vector<std::string> due;
    {
        std::lock_guard<std::mutex> lock(g_watchMutex);
        for (auto it = g_dirtyPlugins.begin(); it != g_dirtyPlugins.end();) {
            if (now - it->second >= kDebounceMs) {
                due.push_back(it->first);
                it = g_dirtyPlugins.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto& id : due) {
        Instance* instance = FindInstance(id);
        if (instance && instance->manifest.hotReload && instance->enabled) {
            Reload(id);
        }
    }
}

} // namespace

void QueueReload(const std::string& pluginId) {
    if (pluginId.empty()) return;
    std::lock_guard<std::mutex> lock(g_actionMutex);
    g_pendingReloads.push_back(pluginId);
}

void QueueSetEnabled(const std::string& pluginId, bool enabled) {
    if (pluginId.empty()) return;
    std::lock_guard<std::mutex> lock(g_actionMutex);
    g_pendingEnabled.emplace_back(pluginId, enabled);
}

bool SetHost(std::unique_ptr<Host> host) {
    if (!host) return false;

    StopWatcher();
    UnmountManagementPanel();
    if (g_initialized) {
        for (auto& instance : g_instances) {
            if (!instance) continue;
            instance->Deactivate();
            instance->DisposeJs();
        }
        g_initialized = false;
    }
    {
        std::lock_guard<std::mutex> lock(g_watchMutex);
        g_dirtyPlugins.clear();
        g_watchTargets.clear();
        g_watchStamps.clear();
    }
    if (host->HostDrivesRender()) {
        if (g_runtimeRenderCallback) {
            Hooks::UnregisterDrawCallback(g_runtimeRenderCallback);
            g_runtimeRenderCallback = {};
        }
        g_runtimeRenderHooked = false;
        // 不能关闭共享 Hooks：Panel/WebView 的回调仍在同一张表里，
        // 全局 Shutdown 会让恢复运行时宿主后丢失面板绘制。
    }

    // 保留一个与主宿主不同的命令回退宿主：
    // - 同名宿主视为重新注册，直接替换；
    // - 回退宿主重新注册时只替换回退槽，主宿主保持不变；
    // - 出现新的主宿主时，旧主宿主仅在回退槽为空时降级为回退。
    if (g_host) {
        const bool sameAsPrimary = std::strcmp(g_host->Name(), host->Name()) == 0;
        const bool sameAsFallback = g_fallbackHost
            && std::strcmp(g_fallbackHost->Name(), host->Name()) == 0;
        if (sameAsFallback && !sameAsPrimary) {
            g_fallbackHost = std::move(host);
            EngineLog(std::string("host services fallback updated: ") + g_fallbackHost->Name());
            return true;
        }
        if (!sameAsPrimary && !g_fallbackHost) {
            g_fallbackHost = std::move(g_host);
        }
    }
    g_host = std::move(host);
    EngineLog(std::string("host services: ") + g_host->Name());
    return true;
}

void ClearHost() {
    Shutdown();
    g_host.reset();
    if (g_fallbackHost) {
        g_host = std::move(g_fallbackHost);
        EngineLog(std::string("host services restored: ") + g_host->Name());
    }
}

Host* CurrentHost() {
    return g_host.get();
}

void Process(float deltaSeconds) {
    if (!g_host) return;
    static std::uint64_t lastRegistryScan = 0;
    if (!g_initialized) {
        g_initialized = true;
        RegisterPluginWebMethods();
        ScanPlugins(true);
        lastRegistryScan = NowMs();
        StartWatcher();
        if (!g_host->HostDrivesRender() && !g_runtimeRenderHooked) {
            Hooks::Init();
            g_runtimeRenderCallback = Hooks::RegisterDrawCallback([] { Render(); });
            g_runtimeRenderHooked = static_cast<bool>(g_runtimeRenderCallback);
        }
        MountManagementPanel();
    }

    // Panel/WebView 由共享运行时的 Core 域分发，插件内核不再重复驱动

    const std::uint64_t now = NowMs();
    if (now - lastRegistryScan >= 2000) {
        lastRegistryScan = now;
        ScanPlugins(false);
        MountManagementPanel();
    }

    DrainPendingActions();
    DrainDirtyPlugins();
    // 共享运行时的 Hooks 在宿主接管渲染后并未初始化，帧时间必须由宿主提供
    float delta = g_host->FrameDelta();
    if (!(delta > 0.0f)) delta = deltaSeconds;
    if (!(delta > 0.0f)) delta = 1.0f / 60.0f;
    const double frameBudget = kFrameBudgetMs;
    for (auto& instance : g_instances) {
        if (instance && instance->enabled && instance->loaded) {
            instance->Frame(delta, frameBudget);
        }
    }
}

void Render() {
    if (!g_host) return;
    g_rendering = true;
    for (auto& instance : g_instances) {
        if (instance && instance->enabled && instance->loaded && instance->active) {
            instance->Render(kRenderBudgetMs);
        }
    }
    g_rendering = false;
}

void Shutdown() {
    StopWatcher();
    UnmountManagementPanel();
    if (g_runtimeRenderCallback) {
        Hooks::UnregisterDrawCallback(g_runtimeRenderCallback);
        g_runtimeRenderCallback = {};
    }
    g_runtimeRenderHooked = false;
    for (auto& instance : g_instances) {
        if (!instance) continue;
        instance->Deactivate();
        instance->DisposeJs();
    }
    g_instances.clear();
    g_initialized = false;
    g_managementMounted = false;
    g_snapshotJson = "{}";
    {
        std::lock_guard<std::mutex> lock(g_watchMutex);
        g_dirtyPlugins.clear();
        g_watchTargets.clear();
        g_watchStamps.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_actionMutex);
        g_pendingReloads.clear();
        g_pendingEnabled.clear();
    }
    EngineLog("plugins shutdown");
}

std::string Directory() {
    return Platform::PluginsDirectory();
}

std::string ListJson() {
    Json::Value root = EmptyObject();
    root.Set("directory", Json::Value(Platform::PluginsDirectory()));
    root.Set("autoReload", Json::Value(true));
    Json::Value plugins;
    plugins.type = Json::Value::Array;
    plugins.data = std::vector<Json::Value>();
    for (const auto& instance : g_instances) {
        if (instance) plugins.Push(StatusValue(*instance));
    }
    root.Set("plugins", plugins);
    return root.Serialize(false);
}

std::string StatusJson(const std::string& pluginId) {
    const Instance* instance = FindInstance(pluginId);
    if (!instance) return "{}";
    return StatusValue(*instance).Serialize(false);
}

bool Reload(const std::string& pluginId) {
    Instance* old = FindInstance(pluginId);
    if (!old || !old->enabled) return false;

    std::string source;
    if (!Platform::ReadTextFile(old->manifest.entryPath, source)) {
        old->error = "reload failed; previous instance kept: entry file missing";
        EngineLog("reload failed, entry missing; previous instance kept: " + pluginId);
        return false;
    }

    auto candidate = std::make_unique<Instance>();
    candidate->manifest = old->manifest;
    candidate->directory = old->directory;
    candidate->logPath = old->logPath;
    candidate->storagePath = old->storagePath;
    candidate->storage = old->storage;
    candidate->enabled = old->enabled;
    candidate->state = Instance::State::Reloading;
    if (!candidate->LoadJs(source, false)) {
        old->error = "reload failed; previous instance kept: " + candidate->error;
        EngineLog("reload failed, kept previous instance: " + pluginId + " (" + candidate->error + ")");
        return false;
    }

    old->Deactivate();
    if (!candidate->Activate()) {
        candidate->Deactivate();
        candidate->DisposeJs();
        if (old->Activate()) {
            old->state = Instance::State::Loaded;
            old->error = "reload rejected; previous instance restored";
        } else {
            old->state = Instance::State::Error;
            old->error = "reload failed and previous instance could not be restored";
        }
        EngineLog("reload activation failed: " + pluginId);
        return false;
    }

    old->Deactivate();
    old->DisposeJs();
    candidate->lastReloadMs = NowMs();
    candidate->state = Instance::State::Loaded;
    candidate->error.clear();
    for (auto& current : g_instances) {
        if (current.get() == old) {
            current = std::move(candidate);
            break;
        }
    }
    RebuildWatchTargets();
    EngineLog("reloaded plugin: " + pluginId);
    return true;
}

bool SetEnabled(const std::string& pluginId, bool enabled) {
    Instance* instance = FindInstance(pluginId);
    if (!instance) return false;
    g_enabledSettings[pluginId] = enabled;
    SaveEnabledSettings();
    instance->enabled = enabled;
    if (!enabled) {
        instance->Deactivate();
        instance->DisposeJs();
        SetInstanceState(*instance, Instance::State::Disabled, {});
        return true;
    }
    if (!instance->loaded) {
        if (!LoadInstance(*instance)) return false;
    } else if (!instance->active) {
        return instance->Activate();
    }
    return true;
}

bool OpenLog(const std::string& pluginId) {
    Instance* instance = FindInstance(pluginId);
    const std::string path = instance ? instance->logPath : PluginLogPath(pluginId);
    if (!Platform::FileExists(path)) {
        Platform::WriteTextFile(path, "[" + Timestamp() + "] log created\n");
    }
    return Platform::OpenExternal(path.c_str());
}

std::string HandleWebCall(const std::string& method, const std::string& paramsJson) {
    if (method == "xplugins.list") return ListJson();
    Json::Value params = Json::Value::Parse(paramsJson);
    if (method == "xplugins.reload") {
        Reload(params["id"].AsString());
    } else if (method == "xplugins.setEnabled") {
        SetEnabled(params["id"].AsString(), params["enabled"].AsBool(true));
    } else if (method == "xplugins.openLog") {
        OpenLog(params["id"].AsString());
    }
    return "{\"ok\":true}";
}

} // namespace XBase::Plugins
