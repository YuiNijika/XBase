#include <XBase/VIWebView.h>

#include <XBase/Log.h>
#include <XBase/Platform.h>

// WebView2.h 是 MIDL 生成的接口头，依赖 basetyps.h 提供的 interface/
// STDMETHOD 宏；必须在它之前引入，否则 C4430。
#include <basetyps.h>
#include "webview2/WebView2.h"

#include <Windows.h>
#include <objbase.h>
#include <objidl.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {

using CreateEnvironmentWithOptionsFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environmentCreatedHandler);
using GetBrowserVersionStringFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    LPWSTR* versionInfo);

struct Runtime {
    HMODULE loader = nullptr;
    CreateEnvironmentWithOptionsFn createEnvironment = nullptr;
    GetBrowserVersionStringFn getVersion = nullptr;
};

struct State {
    HWND hostWindow = nullptr;
    std::string pageDirectory;
    std::string pageFile = "ui.html";
    std::string pageUrl;
    std::string error;
    std::string url;
    std::string title;

    ICoreWebView2Environment* environment = nullptr;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* webview = nullptr;

    EventRegistrationToken messageToken{};
    EventRegistrationToken navigationStartingToken{};
    EventRegistrationToken navigationCompletedToken{};
    EventRegistrationToken titleToken{};
    EventRegistrationToken newWindowToken{};
    bool messageRegistered = false;
    bool navigationRegistered = false;
    bool titleRegistered = false;
    bool newWindowRegistered = false;

    bool initialized = false;
    bool ready = false;
    bool visible = false;
    bool environmentRequested = false;
    bool environmentInFlight = false;
    bool controllerInFlight = false;
    bool shutdownPending = false;
    bool failed = false;
    bool runtimeChecked = false;
    bool runtimeAvailable = false;
    double zoom = 1.0;
    XBase::VIWebView::Bounds bounds{};
    int appliedWidth = 0;
    int appliedHeight = 0;

    XBase::VIWebView::MessageHandler messageHandler;
    std::vector<std::string> scripts;
    std::vector<std::pair<std::string, std::string>> virtualHosts;
};

Runtime g_runtime;
State g_state;
thread_local bool t_comInitialized = false;

void ReleaseController();

std::wstring Wide(const std::string& value) {
    return XBase::Platform::Utf8ToWide(value);
}

std::string Utf8FromCoTaskMem(LPWSTR value) {
    if (!value) return {};
    std::string result = XBase::Platform::WideToUtf8(value);
    CoTaskMemFree(value);
    return result;
}

std::string SourceOf(ICoreWebView2* webview) {
    if (!webview) return {};
    LPWSTR source = nullptr;
    if (FAILED(webview->get_Source(&source))) return {};
    return Utf8FromCoTaskMem(source);
}

std::string TitleOf(ICoreWebView2* webview) {
    if (!webview) return {};
    LPWSTR title = nullptr;
    if (FAILED(webview->get_DocumentTitle(&title))) return {};
    return Utf8FromCoTaskMem(title);
}

void SetError(const std::string& message) {
    g_state.error = message;
    g_state.failed = true;
    XBase::Log::Error("VIWebView: " + message);
}

bool LoadRuntime() {
    if (g_runtime.loader) return true;

    const std::string base = XBase::Platform::XBaseDirectory();
    const std::string module = XBase::Platform::CurrentModuleDirectory();
    const std::string game = XBase::Platform::GameDirectory();
    std::string victoryGame;
    {
        wchar_t buffer[32768]{};
        const DWORD length = GetEnvironmentVariableW(
            L"VICTORY_GAME_DIR", buffer,
            static_cast<DWORD>(std::size(buffer)));
        if (length > 0 && length < std::size(buffer)) {
            victoryGame = XBase::Platform::WideToUtf8(
                std::wstring(buffer, length));
            if (!victoryGame.empty() &&
                victoryGame.back() != '\\' && victoryGame.back() != '/') {
                victoryGame += '\\';
            }
        }
    }
    const std::string candidates[] = {
        base + "Library\\WebView2Loader64.dll",
        module + "WebView2Loader64.dll",
        module + "WebView2Loader.dll",
        game + "WebView2Loader64.dll",
        game + "WebView2Loader.dll",
        victoryGame + "XBase\\Library\\WebView2Loader64.dll",
        victoryGame + "WebView2Loader64.dll",
    };

    HMODULE loader = nullptr;
    std::string loadedFrom;
    for (const std::string& candidate : candidates) {
        if (candidate.empty() || !XBase::Platform::FileExists(candidate)) continue;
        loader = LoadLibraryW(Wide(candidate).c_str());
        if (loader) {
            loadedFrom = candidate;
            break;
        }
    }
    if (!loader) {
        XBase::Log::Warn(
            "VIWebView: 未找到 x64 WebView2Loader，请安装 WebView2 Runtime "
            "并把 WebView2Loader64.dll 放到 XBase\\Library");
        return false;
    }

    g_runtime.loader = loader;
    g_runtime.createEnvironment = reinterpret_cast<CreateEnvironmentWithOptionsFn>(
        GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions"));
    g_runtime.getVersion = reinterpret_cast<GetBrowserVersionStringFn>(
        GetProcAddress(loader, "GetAvailableCoreWebView2BrowserVersionString"));
    if (!g_runtime.createEnvironment || !g_runtime.getVersion) {
        XBase::Log::Error("VIWebView: WebView2Loader 缺少所需导出函数");
        return false;
    }
    XBase::Log::Info("VIWebView: 已加载 x64 WebView2Loader " + loadedFrom);
    return true;
}

bool EnsureCom() {
    if (t_comInitialized) return true;
    const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(result) || result == RPC_E_CHANGED_MODE) {
        t_comInitialized = true;
        return true;
    }
    XBase::Log::Error("VIWebView: COM 初始化失败");
    return false;
}

bool EnsureUserDataFolder(std::string& folder) {
    std::string root = XBase::Platform::AppDataDirectory();
    if (root.empty()) {
        root = XBase::Platform::XBaseDirectory() + "webview2\\";
    }
    folder = root + "WebView2VI";
    return XBase::Platform::EnsureDirectory(folder);
}

void ApplyBounds() {
    if (!g_state.hostWindow || !g_state.controller) return;
    RECT client{};
    if (!GetClientRect(g_state.hostWindow, &client)) return;
    const int width = (std::max)(1L, client.right - client.left);
    const int height = (std::max)(1L, client.bottom - client.top);
    RECT bounds{0, 0, width, height};
    g_state.controller->put_Bounds(bounds);
    g_state.appliedWidth = width;
    g_state.appliedHeight = height;
    g_state.bounds = {0, 0, width, height};
}

void ApplyZoom() {
    if (!g_state.controller) return;
    g_state.controller->put_ZoomFactor(g_state.zoom);
}

void ApplyVirtualHosts() {
    if (!g_state.webview || g_state.virtualHosts.empty()) return;
    ICoreWebView2_3* webview3 = nullptr;
    if (FAILED(g_state.webview->QueryInterface(IID_PPV_ARGS(&webview3))) || !webview3) {
        XBase::Log::Warn("VIWebView: 当前 WebView2 不支持虚拟主机映射");
        return;
    }
    for (const auto& entry : g_state.virtualHosts) {
        webview3->SetVirtualHostNameToFolderMapping(
            Wide(entry.first).c_str(),
            Wide(entry.second).c_str(),
            COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
    }
    webview3->Release();
}

template <typename Interface>
class RefCounted : public Interface {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (riid == IID_IUnknown || riid == __uuidof(Interface)) {
            *object = static_cast<Interface*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refCount_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --refCount_;
        if (remaining == 0) delete this;
        return remaining;
    }

protected:
    virtual ~RefCounted() = default;

private:
    std::atomic<ULONG> refCount_{1};
};

class NavigationStartingHandler final
    : public RefCounted<ICoreWebView2NavigationStartingEventHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(
        ICoreWebView2*,
        ICoreWebView2NavigationStartingEventArgs* args) override {
        g_state.ready = false;
        g_state.error.clear();
        if (args) {
            LPWSTR uri = nullptr;
            if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                g_state.url = Utf8FromCoTaskMem(uri);
            }
        }
        return S_OK;
    }
};

class NavigationCompletedHandler final
    : public RefCounted<ICoreWebView2NavigationCompletedEventHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(
        ICoreWebView2* sender,
        ICoreWebView2NavigationCompletedEventArgs* args) override {
        COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
        BOOL success = FALSE;
        if (args) {
            args->get_IsSuccess(&success);
            args->get_WebErrorStatus(&status);
        }
        if (success) {
            g_state.ready = true;
            g_state.error.clear();
            g_state.url = SourceOf(sender);
            g_state.title = TitleOf(sender);
            XBase::Log::Info("VIWebView: 页面已就绪 " + g_state.url);
        } else {
            g_state.ready = false;
            char message[160]{};
            std::snprintf(message, sizeof(message),
                "页面导航失败，WebErrorStatus=%d", static_cast<int>(status));
            SetError(message);
        }
        return S_OK;
    }
};

class TitleChangedHandler final
    : public RefCounted<ICoreWebView2DocumentTitleChangedEventHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, IUnknown*) override {
        g_state.title = TitleOf(sender);
        return S_OK;
    }
};

class WebMessageHandler final
    : public RefCounted<ICoreWebView2WebMessageReceivedEventHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(
        ICoreWebView2*,
        ICoreWebView2WebMessageReceivedEventArgs* args) override {
        if (!args) return S_OK;
        std::string message;
        LPWSTR json = nullptr;
        if (SUCCEEDED(args->get_WebMessageAsJson(&json)) && json) {
            message = Utf8FromCoTaskMem(json);
        }
        if (!message.empty() && g_state.messageHandler) {
            g_state.messageHandler(message);
        }
        return S_OK;
    }
};

class NewWindowHandler final
    : public RefCounted<ICoreWebView2NewWindowRequestedEventHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(
        ICoreWebView2* sender,
        ICoreWebView2NewWindowRequestedEventArgs* args) override {
        if (!sender || !args) return S_OK;
        args->put_Handled(TRUE);
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
            sender->Navigate(uri);
            CoTaskMemFree(uri);
        }
        return S_OK;
    }
};

class ControllerCompletedHandler final
    : public RefCounted<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(
        HRESULT errorCode,
        ICoreWebView2Controller* controller) override {
        g_state.environmentInFlight = false;
        g_state.controllerInFlight = false;
        if (g_state.shutdownPending) {
            if (controller) controller->Close();
            g_state.shutdownPending = false;
            ReleaseController();
            return S_OK;
        }
        if (FAILED(errorCode) || !controller) {
            SetError("WebView2 控制器创建失败");
            return S_OK;
        }

        g_state.controller = controller;
        g_state.controller->AddRef();
        g_state.controller->put_IsVisible(FALSE);
        ApplyBounds();
        ApplyZoom();

        ICoreWebView2* webview = nullptr;
        if (FAILED(g_state.controller->get_CoreWebView2(&webview)) || !webview) {
            g_state.controller->Close();
            g_state.controller->Release();
            g_state.controller = nullptr;
            SetError("无法获取 WebView2 实例");
            return S_OK;
        }
        g_state.webview = webview;

        ICoreWebView2Settings* settings = nullptr;
        if (SUCCEEDED(webview->get_Settings(&settings)) && settings) {
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
            settings->Release();
        }

        auto* message = new WebMessageHandler();
        if (SUCCEEDED(webview->add_WebMessageReceived(message, &g_state.messageToken))) {
            g_state.messageRegistered = true;
        }
        message->Release();

        auto* navigationStarting = new NavigationStartingHandler();
        auto* navigationCompleted = new NavigationCompletedHandler();
        auto* titleChanged = new TitleChangedHandler();
        auto* newWindow = new NewWindowHandler();
        if (SUCCEEDED(webview->add_NavigationStarting(
                navigationStarting, &g_state.navigationStartingToken))
            && SUCCEEDED(webview->add_NavigationCompleted(
                navigationCompleted, &g_state.navigationCompletedToken))
            && SUCCEEDED(webview->add_DocumentTitleChanged(
                titleChanged, &g_state.titleToken))
            && SUCCEEDED(webview->add_NewWindowRequested(
                newWindow, &g_state.newWindowToken))) {
            g_state.navigationRegistered = true;
            g_state.titleRegistered = true;
            g_state.newWindowRegistered = true;
        }
        navigationStarting->Release();
        navigationCompleted->Release();
        titleChanged->Release();
        newWindow->Release();

        for (const std::string& script : g_state.scripts) {
            webview->AddScriptToExecuteOnDocumentCreated(Wide(script).c_str(), nullptr);
        }
        ApplyVirtualHosts();

        g_state.initialized = true;
        if (!g_state.pageUrl.empty()) {
            webview->Navigate(Wide(g_state.pageUrl).c_str());
        }
        if (g_state.visible) {
            g_state.controller->put_IsVisible(TRUE);
            g_state.controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
        XBase::Log::Info("VIWebView: 控制器已创建，正在打开 " + g_state.pageUrl);
        return S_OK;
    }
};

class EnvironmentCompletedHandler final
    : public RefCounted<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler> {
public:
    HRESULT STDMETHODCALLTYPE Invoke(
        HRESULT errorCode,
        ICoreWebView2Environment* environment) override {
        if (g_state.shutdownPending) {
            g_state.shutdownPending = false;
            g_state.environmentInFlight = false;
            g_state.controllerInFlight = false;
            g_state.environmentRequested = false;
            return S_OK;
        }
        if (FAILED(errorCode) || !environment) {
            g_state.environmentInFlight = false;
            g_state.controllerInFlight = false;
            g_state.environmentRequested = false;
            SetError("WebView2 环境创建失败，请确认已安装 WebView2 Runtime");
            return S_OK;
        }
        g_state.environment = environment;
        g_state.environment->AddRef();
        if (!g_state.hostWindow || !IsWindow(g_state.hostWindow)) {
            g_state.environmentInFlight = false;
            g_state.controllerInFlight = false;
            SetError("WebView2 宿主窗口已失效");
            if (g_state.shutdownPending) {
                g_state.shutdownPending = false;
                ReleaseController();
            }
            return S_OK;
        }
        auto* handler = new ControllerCompletedHandler();
        g_state.controllerInFlight = true;
        const HRESULT result =
            g_state.environment->CreateCoreWebView2Controller(g_state.hostWindow, handler);
        handler->Release();
        if (FAILED(result)) {
            g_state.environmentInFlight = false;
            g_state.controllerInFlight = false;
            SetError("WebView2 控制器创建请求失败");
            if (g_state.shutdownPending) {
                g_state.shutdownPending = false;
                ReleaseController();
            }
        }
        return S_OK;
    }
};

void ReleaseController() {
    if (g_state.webview && g_state.controller) {
        if (g_state.messageRegistered) {
            g_state.webview->remove_WebMessageReceived(g_state.messageToken);
            g_state.messageRegistered = false;
        }
        if (g_state.navigationRegistered) {
            g_state.webview->remove_NavigationStarting(g_state.navigationStartingToken);
            g_state.webview->remove_NavigationCompleted(g_state.navigationCompletedToken);
            g_state.navigationRegistered = false;
        }
        if (g_state.titleRegistered) {
            g_state.webview->remove_DocumentTitleChanged(g_state.titleToken);
            g_state.titleRegistered = false;
        }
        if (g_state.newWindowRegistered) {
            g_state.webview->remove_NewWindowRequested(g_state.newWindowToken);
            g_state.newWindowRegistered = false;
        }
    }
    if (g_state.webview) {
        g_state.webview->Release();
        g_state.webview = nullptr;
    }
    if (g_state.controller) {
        g_state.controller->Close();
        g_state.controller->Release();
        g_state.controller = nullptr;
    }
    if (g_state.environment) {
        g_state.environment->Release();
        g_state.environment = nullptr;
    }
    g_state.initialized = false;
    g_state.ready = false;
    g_state.visible = false;
    g_state.appliedWidth = 0;
    g_state.appliedHeight = 0;
}

} // namespace

namespace XBase::VIWebView {

bool IsRuntimeAvailable() {
    if (g_state.runtimeChecked) return g_state.runtimeAvailable;
    g_state.runtimeChecked = true;
    if (!LoadRuntime()) {
        g_state.runtimeAvailable = false;
        return false;
    }
    LPWSTR version = nullptr;
    const HRESULT result = g_runtime.getVersion(nullptr, &version);
    if (version) CoTaskMemFree(version);
    g_state.runtimeAvailable = SUCCEEDED(result);
    if (!g_state.runtimeAvailable) {
        XBase::Log::Warn("VIWebView: 未检测到 WebView2 Runtime");
    }
    return g_state.runtimeAvailable;
}

bool Initialize(
    HWND hostWindow,
    const std::string& pageDirectory,
    const std::string& pageFile) {
    if (!hostWindow || !IsWindow(hostWindow)) {
        SetError("宿主窗口无效");
        return false;
    }
    if (g_state.controller) return true;
    if (g_state.environmentInFlight || g_state.controllerInFlight) {
        // 关闭后立刻重开时，旧回调仍在路上。这里取消待关闭标记并更新
        // 页面参数，让回调继续在当前宿主上完成初始化，避免新请求与旧
        // 回调互相释放环境。
        g_state.shutdownPending = false;
        g_state.hostWindow = hostWindow;
        g_state.pageDirectory = pageDirectory;
        g_state.pageFile = pageFile.empty() ? "ui.html" : pageFile;
        g_state.pageUrl = "https://xmenu.local/" + g_state.pageFile;
        g_state.error.clear();
        g_state.failed = false;
        MapFolder("xmenu.local", pageDirectory);
        return true;
    }
    if (!IsRuntimeAvailable()) {
        SetError("WebView2 Runtime 不可用");
        return false;
    }
    if (!EnsureCom()) {
        SetError("COM 初始化失败");
        return false;
    }

    g_state.hostWindow = hostWindow;
    g_state.pageDirectory = pageDirectory;
    g_state.pageFile = pageFile.empty() ? "ui.html" : pageFile;
    g_state.pageUrl = "https://xmenu.local/" + g_state.pageFile;
    g_state.error.clear();
    g_state.failed = false;

    MapFolder("xmenu.local", pageDirectory);

    std::string userDataFolder;
    if (!EnsureUserDataFolder(userDataFolder)) {
        SetError("无法创建 WebView2 用户数据目录");
        return false;
    }

    g_state.environmentRequested = true;
    g_state.environmentInFlight = true;
    auto* handler = new EnvironmentCompletedHandler();
    const HRESULT result = g_runtime.createEnvironment(
        nullptr,
        Wide(userDataFolder).c_str(),
        nullptr,
        handler);
    handler->Release();
    if (FAILED(result)) {
        g_state.environmentInFlight = false;
        g_state.environmentRequested = false;
        SetError("WebView2 环境创建请求失败");
        return false;
    }

    XBase::Log::Info(
        "VIWebView: 正在创建 WebView2 环境，数据目录 " + userDataFolder);
    return true;
}

void Shutdown() {
    g_state.visible = false;
    g_state.shutdownPending = true;
    if (g_state.environmentInFlight || g_state.controllerInFlight) {
        // 回调可能落在同一个消息队列里。卸载时短暂泵消息，等回调自行
        // 释放控制器；否则 DLL 先被卸载，回调再进来就会崩溃。
        const ULONGLONG deadline = GetTickCount64() + 3000;
        MSG message{};
        while ((g_state.environmentInFlight || g_state.controllerInFlight) &&
            GetTickCount64() < deadline) {
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            Sleep(1);
        }
        if (g_state.environmentInFlight || g_state.controllerInFlight) {
            XBase::Log::Warn(
                "VIWebView: 等待 WebView2 回调超时，DLL 卸载可能不安全");
            return;
        }
        g_state.shutdownPending = false;
        ReleaseController();
        return;
    }
    g_state.shutdownPending = false;
    ReleaseController();
}

void Process() {
    if (!g_state.hostWindow) return;
    if (!IsWindow(g_state.hostWindow)) {
        g_state.hostWindow = nullptr;
        return;
    }
    if (!g_state.controller) return;

    RECT client{};
    if (!GetClientRect(g_state.hostWindow, &client)) return;
    const int width = (std::max)(1L, client.right - client.left);
    const int height = (std::max)(1L, client.bottom - client.top);
    if (width != g_state.appliedWidth || height != g_state.appliedHeight) {
        ApplyBounds();
    }
}

bool IsInitialized() {
    return g_state.initialized;
}

bool IsReady() {
    return g_state.initialized && g_state.ready;
}

HWND Window() {
    return g_state.hostWindow;
}

void SetBounds(const Bounds& bounds) {
    g_state.bounds = bounds;
    if (!g_state.hostWindow) return;
    SetWindowPos(
        g_state.hostWindow,
        nullptr,
        bounds.x,
        bounds.y,
        (std::max)(1, bounds.width),
        (std::max)(1, bounds.height),
        SWP_NOZORDER | SWP_NOACTIVATE);
    ApplyBounds();
}

Bounds GetBounds() {
    return g_state.bounds;
}

void SetVisible(bool visible) {
    g_state.visible = visible;
    if (!g_state.controller) return;
    g_state.controller->put_IsVisible(visible ? TRUE : FALSE);
    if (visible) {
        g_state.controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
}

bool IsVisible() {
    return g_state.visible;
}

void SetMessageHandler(MessageHandler handler) {
    g_state.messageHandler = std::move(handler);
}

bool PostJson(const std::string& json) {
    if (!g_state.webview || json.empty()) return false;
    return SUCCEEDED(g_state.webview->PostWebMessageAsJson(Wide(json).c_str()));
}

bool InjectScript(const std::string& script) {
    if (script.empty()) return false;
    g_state.scripts.push_back(script);
    if (!g_state.webview) return true;
    return SUCCEEDED(
        g_state.webview->AddScriptToExecuteOnDocumentCreated(Wide(script).c_str(), nullptr));
}

bool MapFolder(const std::string& hostName, const std::string& folderPath) {
    if (hostName.empty() || folderPath.empty()) return false;
    bool replaced = false;
    for (auto& entry : g_state.virtualHosts) {
        if (entry.first == hostName) {
            entry.second = folderPath;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        g_state.virtualHosts.emplace_back(hostName, folderPath);
    }
    ApplyVirtualHosts();
    return true;
}

bool Navigate(const std::string& url) {
    if (url.empty()) return false;
    g_state.pageUrl = url;
    if (!g_state.webview) return true;
    return SUCCEEDED(g_state.webview->Navigate(Wide(url).c_str()));
}

bool Reload() {
    if (!g_state.webview) return false;
    return SUCCEEDED(g_state.webview->Reload());
}

void SetZoom(float factor) {
    g_state.zoom = std::clamp(static_cast<double>(factor), 0.25, 4.0);
    ApplyZoom();
}

const char* LastError() {
    return g_state.error.c_str();
}

std::string CurrentUrl() {
    return g_state.url;
}

std::string CurrentTitle() {
    return g_state.title;
}

} // namespace XBase::VIWebView
