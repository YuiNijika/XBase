#include <XBase/Config.h>
#include <XBase/Json.h>
#include <XBase/Log.h>
#include <XBase/Platform.h>

#include <map>
#include <mutex>
#include <vector>

#include "ConfigInternal.h"

namespace {

struct Store {
    std::string filePath;
    XBase::Json::Value root;
    bool loaded = false;
    bool modified = false;
    std::mutex mutex;
};

struct ConfigRegistry {
    std::map<std::string, Store*> stores;
    std::map<HMODULE, Store*> byModule;
    Store* defaultStore = nullptr;
    std::mutex mutex;
};

ConfigRegistry& GetRegistry() {
    // 常驻不析构：避免退出阶段 CRT 析构顺序导致配置访问崩溃。
    static ConfigRegistry* registry = new ConfigRegistry();
    return *registry;
}

std::string DefaultConfigPath() {
    return XBase::Platform::XBaseDirectory() + "config.json";
}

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
    std::size_t start = 0;
    while (start < key.size()) {
        const std::size_t dot = key.find('.', start);
        if (dot == std::string::npos) {
            parts.push_back(key.substr(start));
            break;
        }
        parts.push_back(key.substr(start, dot - start));
        start = dot + 1;
    }
    return parts;
}

const XBase::Json::Value* Resolve(Store* store, const std::string& key) {
    const auto parts = SplitKey(key);
    const XBase::Json::Value* cur = &store->root;
    for (const auto& p : parts) {
        if (!cur->IsObject()) return nullptr;
        cur = &(*cur)[p];
        if (cur->IsNull()) return nullptr;
    }
    return cur;
}

XBase::Json::Value* ResolveMutable(Store* store, const std::string& key) {
    const auto parts = SplitKey(key);
    XBase::Json::Value* cur = &store->root;
    for (size_t i = 0; i < parts.size(); ++i) {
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

// Store 常驻不 delete；每个 Store 只从磁盘加载一次，避免多调用方重复 InitForMod 抹掉内存改动。
void EnsureStoreLoaded(Store* store, bool migrateLegacy) {
    std::lock_guard<std::mutex> lock(store->mutex);
    if (store->loaded) return;
    if (migrateLegacy) MigrateLegacyFile("config.json");

    const auto sep = store->filePath.find_last_of("\\/");
    if (sep != std::string::npos) {
        XBase::Platform::EnsureDirectory(store->filePath.substr(0, sep));
    }

    auto loaded = XBase::Json::Value::Load(store->filePath);
    if (!loaded.IsNull()) {
        store->root = loaded;
        XBase::Log::Info("Config loaded: " + store->filePath);
    } else {
        store->root = XBase::Json::Value();
        store->root.type = XBase::Json::Value::Object;
        store->root.data = std::unordered_map<std::string, XBase::Json::Value>();
        XBase::Log::Info("Config created: " + store->filePath);
    }
    store->modified = false;
    store->loaded = true;
}

Store* GetOrCreateStore(const std::string& filePath, bool migrateLegacy) {
    Store* store = nullptr;
    {
        ConfigRegistry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        auto it = reg.stores.find(filePath);
        if (it != reg.stores.end()) {
            store = it->second;
        } else {
            store = new Store();
            store->filePath = filePath;
            reg.stores[filePath] = store;
        }
    }
    EnsureStoreLoaded(store, migrateLegacy);
    return store;
}

Store* DefaultOrAutoStore() {
    {
        ConfigRegistry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        if (reg.defaultStore) return reg.defaultStore;
    }
    XBase::Config::Init("");
    ConfigRegistry& reg = GetRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    return reg.defaultStore;
}

Store* StoreForCaller(HMODULE caller) {
    {
        ConfigRegistry& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        const auto it = reg.byModule.find(caller);
        if (it != reg.byModule.end()) return it->second;
    }
    return DefaultOrAutoStore();
}

void SaveStore(Store* store) {
    if (!store) return;
    std::lock_guard<std::mutex> lock(store->mutex);
    if (!store->modified) return;
    XBase::Json::Value::Save(store->root, store->filePath);
    store->modified = false;
    XBase::Log::Info("Config saved: " + store->filePath);
}

} // namespace

namespace XBase::Config {

void InitForMod(const char* modName) {
    Init(Platform::ModConfigPath((modName && modName[0]) ? modName : "Common"));
}

void Init(const std::string& filePath) {
    const std::string path = filePath.empty() ? DefaultConfigPath() : filePath;
    Store* store = GetOrCreateStore(path, filePath.empty());
    ConfigRegistry& reg = GetRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    reg.defaultStore = store;
}

void Save() {
    SaveStore(DefaultOrAutoStore());
}

const std::string& GetFilePath() {
    static thread_local std::string snapshot;
    Store* store = DefaultOrAutoStore();
    if (store) {
        std::lock_guard<std::mutex> lock(store->mutex);
        snapshot = store->filePath;
    }
    return snapshot;
}

std::string GetString(const std::string& key, const std::string& def) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? v->AsString(def) : def;
}

int GetInt(const std::string& key, int def) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? v->AsInt(def) : def;
}

float GetFloat(const std::string& key, float def) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? static_cast<float>(v->AsNumber(def)) : def;
}

bool GetBool(const std::string& key, bool def) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? v->AsBool(def) : def;
}

void SetString(const std::string& key, const std::string& value) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(value); store->modified = true; }
}

void SetInt(const std::string& key, int value) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(value); store->modified = true; }
}

void SetFloat(const std::string& key, float value) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(static_cast<double>(value)); store->modified = true; }
}

void SetBool(const std::string& key, bool value) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(value); store->modified = true; }
}

bool HasKey(const std::string& key) {
    Store* store = DefaultOrAutoStore();
    std::lock_guard<std::mutex> lock(store->mutex);
    return Resolve(store, key) != nullptr;
}

namespace Detail {

void InitForModule(HMODULE caller, const char* modName) {
    const std::string path = Platform::ModConfigPath((modName && modName[0]) ? modName : "Common");
    Store* store = GetOrCreateStore(path, false);
    ConfigRegistry& reg = GetRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    reg.byModule[caller] = store;
    if (!reg.defaultStore) reg.defaultStore = store;
}

std::string GetStringForModule(HMODULE caller, const std::string& key, const std::string& def) {
    Store* store = StoreForCaller(caller);
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? v->AsString(def) : def;
}

void SetStringForModule(HMODULE caller, const std::string& key, const std::string& value) {
    Store* store = StoreForCaller(caller);
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(value); store->modified = true; }
}

int GetIntForModule(HMODULE caller, const std::string& key, int def) {
    Store* store = StoreForCaller(caller);
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? v->AsInt(def) : def;
}

void SetIntForModule(HMODULE caller, const std::string& key, int value) {
    Store* store = StoreForCaller(caller);
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(value); store->modified = true; }
}

bool GetBoolForModule(HMODULE caller, const std::string& key, bool def) {
    Store* store = StoreForCaller(caller);
    std::lock_guard<std::mutex> lock(store->mutex);
    const auto* v = Resolve(store, key);
    return v ? v->AsBool(def) : def;
}

void SetBoolForModule(HMODULE caller, const std::string& key, bool value) {
    Store* store = StoreForCaller(caller);
    std::lock_guard<std::mutex> lock(store->mutex);
    auto* v = ResolveMutable(store, key);
    if (v) { *v = Json::Value(value); store->modified = true; }
}

void SaveForModule(HMODULE caller) {
    SaveStore(StoreForCaller(caller));
}

} // namespace Detail

} // namespace XBase::Config
