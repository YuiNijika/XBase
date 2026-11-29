#include <XBase/Config.h>
#include <XBase/Json.h>
#include <XBase/Log.h>
#include <XBase/Platform.h>

#include <mutex>

namespace {

struct ConfigState {
    std::string filePath;
    XBase::Json::Value root;
    bool modified = false;
    std::mutex mutex;
};

ConfigState& State() {
    static ConfigState s;
    return s;
}

std::string DefaultConfigPath() {
    return XBase::Platform::XBaseDirectory() + "config.json";
}

// 旧版本把数据放在 asi 目录下，首次运行时把配置搬到统一位置
void MigrateLegacyFile(const std::string& fileName) {
    const std::string target = XBase::Platform::XBaseDirectory() + fileName;
    if (XBase::Platform::FileExists(target)) return;

    const std::string legacy = XBase::Platform::CurrentModuleDirectory() + "XBase\\" + fileName;
    if (!XBase::Platform::FileExists(legacy)) return;

    std::string content;
    if (XBase::Platform::ReadTextFile(legacy, content)) {
        XBase::Platform::EnsureDirectory(XBase::Platform::XBaseDirectory());
        XBase::Platform::WriteTextFile(target, content);
    }
}

std::vector<std::string> SplitKey(const std::string& key) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start < key.size()) {
        auto dot = key.find('.', start);
        if (dot == std::string::npos) {
            parts.push_back(key.substr(start));
            break;
        }
        parts.push_back(key.substr(start, dot - start));
        start = dot + 1;
    }
    return parts;
}

const XBase::Json::Value* Resolve(const std::string& key) {
    auto parts = SplitKey(key);
    const XBase::Json::Value* cur = &State().root;
    for (const auto& p : parts) {
        if (!cur->IsObject()) return nullptr;
        cur = &(*cur)[p];
        if (cur->IsNull()) return nullptr;
    }
    return cur;
}

XBase::Json::Value* ResolveMutable(const std::string& key) {
    auto parts = SplitKey(key);
    XBase::Json::Value* cur = &State().root;
    for (size_t i = 0; i < parts.size(); i++) {
        if (!cur->IsObject()) {
            *cur = XBase::Json::Value();
            cur->type = XBase::Json::Value::Object;
            cur->data = std::unordered_map<std::string, XBase::Json::Value>();
        }
        auto& map = std::get<std::unordered_map<std::string, XBase::Json::Value>>(cur->data);
        if (i == parts.size() - 1) return &map[parts[i]];
        cur = &map[parts[i]];
    }
    return cur;
}

} // namespace

namespace XBase::Config {

void InitForMod(const char* modName) {
    Init(XBase::Platform::ModConfigPath(modName));
}

void Init(const std::string& filePath) {
    std::lock_guard<std::mutex> lock(State().mutex);
    if (filePath.empty()) {
        MigrateLegacyFile("config.json");
    }
    State().filePath = filePath.empty() ? DefaultConfigPath() : filePath;

    auto dirPos = State().filePath.find_last_of('\\');
    if (dirPos != std::string::npos) {
        std::string dir = State().filePath.substr(0, dirPos);
        XBase::Platform::EnsureDirectory(dir);
    }

    auto loaded = Json::Value::Load(State().filePath);
    if (!loaded.IsNull()) {
        State().root = loaded;
        Log::Info("Config loaded: " + State().filePath);
    } else {
        State().root = Json::Value();
        State().root.type = Json::Value::Object;
        State().root.data = std::unordered_map<std::string, Json::Value>();
        Log::Info("Config created: " + State().filePath);
    }
    State().modified = false;
}

void Save() {
    std::lock_guard<std::mutex> lock(State().mutex);
    if (!State().modified) return;
    Json::Value::Save(State().root, State().filePath);
    State().modified = false;
    Log::Info("Config saved: " + State().filePath);
}

const std::string& GetFilePath() {
    static thread_local std::string snapshot;
    {
        std::lock_guard<std::mutex> lock(State().mutex);
        snapshot = State().filePath;
    }
    return snapshot;
}

std::string GetString(const std::string& key, const std::string& def) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = Resolve(key);
    return v ? v->AsString(def) : def;
}

int GetInt(const std::string& key, int def) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = Resolve(key);
    return v ? v->AsInt(def) : def;
}

float GetFloat(const std::string& key, float def) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = Resolve(key);
    return v ? static_cast<float>(v->AsNumber(def)) : def;
}

bool GetBool(const std::string& key, bool def) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = Resolve(key);
    return v ? v->AsBool(def) : def;
}

void SetString(const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = ResolveMutable(key);
    if (v) { *v = Json::Value(value); State().modified = true; }
}

void SetInt(const std::string& key, int value) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = ResolveMutable(key);
    if (v) { *v = Json::Value(value); State().modified = true; }
}

void SetFloat(const std::string& key, float value) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = ResolveMutable(key);
    if (v) { *v = Json::Value(static_cast<double>(value)); State().modified = true; }
}

void SetBool(const std::string& key, bool value) {
    std::lock_guard<std::mutex> lock(State().mutex);
    auto* v = ResolveMutable(key);
    if (v) { *v = Json::Value(value); State().modified = true; }
}

bool HasKey(const std::string& key) {
    std::lock_guard<std::mutex> lock(State().mutex);
    return Resolve(key) != nullptr;
}

} // namespace XBase::Config
