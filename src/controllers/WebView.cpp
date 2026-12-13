#include <XBase/WebView.h>

#include <XBase/Hooks.h>
#include <XBase/Log.h>
#include <XBase/Platform.h>

#include "HooksInternal.h"
#include "InputInternal.h"
#include "webview2/WebView2.h"

#include <Windows.h>
#include <objbase.h>
#include <objidl.h>

#include "imgui.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "ole32.lib")

namespace {

using XBase::Rect;

using CreateEnvironmentWithOptionsFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environmentCreatedHandler);
using GetBrowserVersionStringFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    LPWSTR* versionInfo);

constexpr const wchar_t* kHostWindowClass = L"XBaseWebViewHost";
constexpr const wchar_t* kHostWindowMarker = L"XBase.WebView.Host";

// 抓帧模式参数，包括空闲与交互时的抓帧间隔、全屏状态检测间隔和交互判定阈值。
// 交互期 33 毫秒约等于 30 帧，再往上加帧率编码解码的开销就会吃满一个核
constexpr unsigned long long kCaptureIdleIntervalMs = 500;
constexpr unsigned long long kCaptureActiveIntervalMs = 33;
constexpr unsigned long long kCaptureActiveWindowMs = 1500;
constexpr unsigned long long kCaptureModeCheckMs = 250;
constexpr unsigned long long kMoveForwardIntervalMs = 60;
constexpr float kInteractionMoveThreshold = 8.0f;

struct Runtime {
    HMODULE loader = nullptr;
    CreateEnvironmentWithOptionsFn createEnvironment = nullptr;
    GetBrowserVersionStringFn getVersion = nullptr;
};

struct WebViewState {
    std::mutex mutex;
    HWND gameWindow = nullptr;
    HWND hostWindow = nullptr;
    ICoreWebView2Environment* environment = nullptr;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* webview = nullptr;
    EventRegistrationToken navigationStartingToken{};
    EventRegistrationToken navigationCompletedToken{};
    EventRegistrationToken documentTitleToken{};
    EventRegistrationToken newWindowToken{};
    EventRegistrationToken acceleratorKeyToken{};
    bool tokensRegistered = false;
    bool acceleratorKeyRegistered = false;

    bool initRequested = false;
    bool createRequested = false;
    bool createInFlight = false;
    bool shutdownPending = false;
    bool initialized = false;
    bool visible = false;
    bool loading = false;
    bool canGoBack = false;
    bool canGoForward = false;
    int lastError = 0;
    int runtimeState = -1;  // -1 未检测，0 不可用，1 可用
    std::string url;
    std::string title;
    std::string pendingUrl;
    std::string pendingHtml;
    // 关闭控制器后仍要保留最后一次导航请求，下一次显示时才能重建同一页面。
    std::string sourceUrl;
    std::string sourceHtml;
    Rect bounds{};
    bool boundsApplied = false;
    // 记录真正落到宿主窗口上的客户区尺寸，游戏最小化或改分辨率后要能发现并重算
    int appliedLeft = 0;
    int appliedTop = 0;
    int appliedWidth = 0;
    int appliedHeight = 0;
    int appliedClientWidth = 0;
    int appliedClientHeight = 0;
    bool windowSuspended = false;
    bool hiddenByInactive = false;
    unsigned long long lastPlacementAt = 0;
    float zoom = 1.0f;
    XBase::WebView::StateCallback stateCallback = nullptr;
    XBase::WebView::MessageHandler messageHandler = nullptr;
    // 文档级脚本登记一次就要在之后每个新建的控制器上重新注入，
    // 点叉关闭会销毁控制器再重建，这里不能跟着控制器一起清掉
    std::vector<std::string> documentScripts;

    // 本地页面用虚拟主机映射成 https 源，file 协议下子资源会被当作跨源拦下
    std::vector<std::pair<std::string, std::string>> virtualHosts;
    EventRegistrationToken webMessageToken{};
    bool webMessageRegistered = false;

    // 独占全屏下改用抓帧贴图呈现
    bool previewReady = false;
    bool previewLogged = false;
    bool captureErrorLogged = false;
    bool captureMode = false;
    bool menuWasVisible = false;
    bool captureActive = false;
    IDirect3DTexture9* texture = nullptr;
    int textureWidth = 0;
    int textureHeight = 0;
    bool textureDynamic = false;
    IStream* captureStream = nullptr;
    bool captureInFlight = false;
unsigned long long lastCaptureAt = 0;
unsigned long long lastInteractionAt = 0;
unsigned long long lastModeCheckAt = 0;
unsigned long long lastForwardedMoveAt = 0;
float lastForwardedMoveX = 0.0f;
float lastForwardedMoveY = 0.0f;
bool forwardedMoveValid = false;
bool previousMouseDown = false;
// 贴图模式下网页拿不到系统键盘，按键与文字统一通过 DevTools 协议注入
bool panelTextFocused = false;
unsigned long long lastFocusPollAt = 0;
bool focusPollInFlight = false;
bool devToolsUnavailable = false;
int cursorShows = 0;
};

Runtime s_runtime;
WebViewState s_defaultState;
std::unordered_map<XBase::WebView::WebViewId, std::unique_ptr<WebViewState>> s_instances;
XBase::WebView::WebViewId s_nextInstanceId = 1;
thread_local WebViewState* t_activeState = nullptr;
thread_local XBase::WebView::WebViewId t_activeInstance = XBase::WebView::DefaultInstance;
std::unordered_map<HWND, WebViewState*> s_hostStates;

WebViewState& ActiveState() {
    return t_activeState ? *t_activeState : s_defaultState;
}

XBase::WebView::WebViewId ActiveInstance() {
    return t_activeState ? t_activeInstance : XBase::WebView::DefaultInstance;
}

class ScopedState {
public:
    explicit ScopedState(WebViewState* state, XBase::WebView::WebViewId id)
        : previousState_(t_activeState), previousId_(t_activeInstance) {
        t_activeState = state;
        t_activeInstance = id;
    }
    ~ScopedState() {
        t_activeState = previousState_;
        t_activeInstance = previousId_;
    }
private:
    WebViewState* previousState_;
    XBase::WebView::WebViewId previousId_;
};

WebViewState* FindState(XBase::WebView::WebViewId id) {
    if (id == XBase::WebView::DefaultInstance) return &s_defaultState;
    const auto found = s_instances.find(id);
    return found == s_instances.end() ? nullptr : found->second.get();
}

XBase::WebView::WebViewId FindInstanceId(WebViewState* state) {
    if (state == &s_defaultState) return XBase::WebView::DefaultInstance;
    for (const auto& entry : s_instances) {
        if (entry.second.get() == state) return entry.first;
    }
    return XBase::WebView::DefaultInstance;
}

WebViewState* StateForActive() {
    return &ActiveState();
}

LRESULT CALLBACK HostWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
void DestroyHostWindow();
void ApplyVirtualHostsLocked(ICoreWebView2* webview);

std::wstring HostWindowClassName() {
    static const std::wstring name = [] {
        wchar_t buffer[96]{};
        std::swprintf(
            buffer,
            sizeof(buffer) / sizeof(buffer[0]),
            L"%ls_%p",
            kHostWindowClass,
            reinterpret_cast<const void*>(&HostWindowProc));
        return std::wstring(buffer);
    }();
    return name;
}

UINT HostCloseMessage() {
    static const UINT message = RegisterWindowMessageW(L"XBase.WebView.Close");
    return message;
}

std::string ModuleFilePath(const char* fileName) {
    return XBase::Platform::CurrentModuleDirectory() + fileName;
}

// 加载器属于公用二进制，统一放在 XBase 目录下的 Library 子目录
// 旧安装可能放在 XBase 根目录或跟着 asi 一起分发，所以先搬过去再加载
std::string RuntimeLoaderPath() {
    return XBase::Platform::XBaseDirectory() + "Library\\WebView2Loader.dll";
}

void MigrateLegacyRuntimeLoader() {
    const std::string target = RuntimeLoaderPath();
    if (XBase::Platform::FileExists(target)) return;

    const std::string candidates[] = {
        XBase::Platform::XBaseDirectory() + "WebView2Loader.dll",  // 旧版直接放 XBase 根目录
        ModuleFilePath("WebView2Loader.dll"),                      // 更早的版本随 asi 附带
    };

    for (const std::string& legacy : candidates) {
        if (!XBase::Platform::FileExists(legacy)) continue;

        std::string content;
        if (!XBase::Platform::ReadBinaryFile(legacy, content)) continue;

        XBase::Platform::EnsureDirectory(XBase::Platform::XBaseDirectory() + "Library\\");
        if (XBase::Platform::WriteBinaryFile(target, content)) {
            XBase::Log::Info("WebView: WebView2Loader.dll 已迁移到 XBase\\Library 目录");
            return;
        }
    }
}

bool LoadRuntime() {
    if (s_runtime.loader) return true;

    MigrateLegacyRuntimeLoader();

    const std::wstring sharedPath = XBase::Platform::Utf8ToWide(RuntimeLoaderPath());
    HMODULE loader = LoadLibraryW(sharedPath.c_str());
    if (!loader) {
        // 兼容仍有自带加载器的旧安装
        loader = LoadLibraryW(XBase::Platform::Utf8ToWide(ModuleFilePath("WebView2Loader.dll")).c_str());
    }
    if (!loader) {
        loader = LoadLibraryW(L"WebView2Loader.dll");
    }
    if (!loader) {
        XBase::Log::Warn("WebView: WebView2Loader.dll 未找到，网页视图不可用");
        return false;
    }

    s_runtime.loader = loader;
    s_runtime.createEnvironment = reinterpret_cast<CreateEnvironmentWithOptionsFn>(
        GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions"));
    s_runtime.getVersion = reinterpret_cast<GetBrowserVersionStringFn>(
        GetProcAddress(loader, "GetAvailableCoreWebView2BrowserVersionString"));
    if (!s_runtime.createEnvironment || !s_runtime.getVersion) {
        XBase::Log::Warn("WebView: WebView2Loader 缺少所需导出函数");
        return false;
    }
    return true;
}

std::wstring WideFrom(const std::string& value) {
    return XBase::Platform::Utf8ToWide(value);
}

void ApplyVirtualHostsLocked(ICoreWebView2* webview) {
    if (!webview || ActiveState().virtualHosts.empty()) return;
    ICoreWebView2_3* webview3 = nullptr;
    if (FAILED(webview->QueryInterface(IID_PPV_ARGS(&webview3))) || !webview3) return;
    for (const auto& entry : ActiveState().virtualHosts) {
        webview3->SetVirtualHostNameToFolderMapping(
            WideFrom(entry.first).c_str(),
            WideFrom(entry.second).c_str(),
            COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
    }
    webview3->Release();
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

void RefreshHistoryFlags(ICoreWebView2* webview, bool& canGoBack, bool& canGoForward) {
    canGoBack = false;
    canGoForward = false;
    if (!webview) return;
    BOOL value = FALSE;
    canGoBack = SUCCEEDED(webview->get_CanGoBack(&value)) && value != FALSE;
    value = FALSE;
    canGoForward = SUCCEEDED(webview->get_CanGoForward(&value)) && value != FALSE;
}

void NotifyStateChanged() {
    XBase::WebView::StateCallback callback = nullptr;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        callback = ActiveState().stateCallback;
    }
    if (callback) {
        callback();
    }
}

bool ReadSwapChainParameters(D3DPRESENT_PARAMETERS& parameters) {
    IDirect3DDevice9* device = XBase::Detail::Hooks::GetD3D9Device();
    if (!device) return false;
    IDirect3DSwapChain9* chain = nullptr;
    if (FAILED(device->GetSwapChain(0, &chain)) || !chain) return false;
    const bool ok = SUCCEEDED(chain->GetPresentParameters(&parameters));
    chain->Release();
    return ok;
}

// 独占全屏下 DWM 不合成子窗口，HWND 覆盖层只会在任务栏缩略图里出现
bool IsExclusiveFullscreen() {
    D3DPRESENT_PARAMETERS parameters{};
    if (ReadSwapChainParameters(parameters) && !parameters.Windowed) return true;
    // d3d8to9 等转换层会把全屏交换链报告成窗口模式，但游戏本身仍按全屏呈现；
    // 此时原生子窗口不会出现在显示器上，必须继续走抓帧回显
    return XBase::Detail::Hooks::IsGameFullscreen();
}

// 独占全屏时窗口叠层不可见，必须改用抓帧贴图；窗口模式下仍保留原生窗口输入。
// 需要强制验证贴图通路时可设置环境变量 XBASE_WEBVIEW_TEXTURE=1。
bool TexturePresentationRequested() {
    static const bool texture = [] {
        wchar_t value[16]{};
        const DWORD length = GetEnvironmentVariableW(L"XBASE_WEBVIEW_TEXTURE", value, 16);
        if (length == 0 || length >= 16) return false;
        return value[0] != L'0' && value[0] != L'\0';
    }();
    return texture;
}

bool UseTexturePresentation() {
    // 仅在独占全屏、或该环境的原生 HWND 覆盖层无法合成（检测到外部窗口过程接管）时，
    // 才改用抓帧回显。d3d8to9 等呈现层下原生覆盖层会空白，必须走回显。
    return TexturePresentationRequested() || IsExclusiveFullscreen()
        || XBase::Detail::Hooks::IsExternalWindowManagerActive();
}

// 最小化或窗口过小时不能按缩略尺寸摆放宿主，否则恢复后网页面板会缩成一个小块
bool GameWindowCanHost() {
    const HWND window = ActiveState().gameWindow;
    if (!window || !IsWindow(window) || IsIconic(window)) return false;
    RECT client{};
    if (!GetClientRect(window, &client)) return false;
    return client.right - client.left >= 320 && client.bottom - client.top >= 240;
}

void ApplyBoundsLocked() {
    if (!ActiveState().hostWindow || !ActiveState().gameWindow) return;
    if (!IsWindow(ActiveState().hostWindow) || !IsWindow(ActiveState().gameWindow)) return;

    RECT client{};
    if (!GetClientRect(ActiveState().gameWindow, &client)) return;
    const int clientWidth = client.right - client.left;
    const int clientHeight = client.bottom - client.top;

    if (!GameWindowCanHost()) {
        if (!ActiveState().windowSuspended) {
            ActiveState().windowSuspended = true;
            XBase::Log::Info("WebView: 游戏窗口最小化或过小，暂停宿主窗口布局");
        }
        if (IsWindowVisible(ActiveState().hostWindow)) {
            ShowWindow(ActiveState().hostWindow, SW_HIDE);
        }
        ActiveState().boundsApplied = false;
        ActiveState().appliedClientWidth = 0;
        ActiveState().appliedClientHeight = 0;
        return;
    }
    if (ActiveState().windowSuspended) {
        ActiveState().windowSuspended = false;
        XBase::Log::Info("WebView: 游戏窗口已恢复，重新布局宿主窗口");
    }

    float displayWidth = 0.0f;
    float displayHeight = 0.0f;
    XBase::Detail::Hooks::GetDisplaySize(displayWidth, displayHeight);

    // 宿主使用 ImGui 显示坐标传入矩形，按客户区比例换算成子窗口坐标
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    if (displayWidth > 1.0f && displayHeight > 1.0f && clientWidth > 0 && clientHeight > 0) {
        scaleX = static_cast<float>(clientWidth) / displayWidth;
        scaleY = static_cast<float>(clientHeight) / displayHeight;
    }

    int left = static_cast<int>(ActiveState().bounds.left * scaleX);
    int top = static_cast<int>(ActiveState().bounds.top * scaleY);
    int width = static_cast<int>((ActiveState().bounds.right - ActiveState().bounds.left) * scaleX);
    int height = static_cast<int>((ActiveState().bounds.bottom - ActiveState().bounds.top) * scaleY);
    if (width <= 0) width = 1;
    if (height <= 0) height = 1;

    const bool capture = ActiveState().captureMode;
    // WS_CHILD 子窗口：坐标相对游戏客户区，无需 ClientToScreen / 挪到屏幕外
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (left + width > clientWidth) width = clientWidth - left;
    if (top + height > clientHeight) height = clientHeight - top;
    if (width <= 0) width = 1;
    if (height <= 0) height = 1;
    const int screenLeft = left;
    const int screenTop = top;

    const bool geometryUnchanged =
        ActiveState().boundsApplied
        && screenLeft == ActiveState().appliedLeft
        && screenTop == ActiveState().appliedTop
        && width == ActiveState().appliedWidth
        && height == ActiveState().appliedHeight
        && clientWidth == ActiveState().appliedClientWidth
        && clientHeight == ActiveState().appliedClientHeight;
    const bool hostVisible = IsWindowVisible(ActiveState().hostWindow) != FALSE;
    if (geometryUnchanged && ActiveState().visible == hostVisible) {
        return;
    }

    // 抓帧模式下宿主窗只用于离屏渲染：设鼠标穿透(WS_EX_TRANSPARENT)，避免它在游戏窗口里
    // “吃掉”点击；这样点击走 游戏 WndProc → ImGui → ForwardPanelInput 正常进入网页
    LONG_PTR exStyle = GetWindowLongPtrW(ActiveState().hostWindow, GWL_EXSTYLE);
    if (capture) exStyle |= (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    else exStyle &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    SetWindowLongPtrW(ActiveState().hostWindow, GWL_EXSTYLE, exStyle);

    // 子窗口随父窗口一起合成
    SetWindowPos(
        ActiveState().hostWindow, HWND_TOP,
        screenLeft, screenTop, width, height,
        SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);

    if (ActiveState().controller) {
        RECT bounds{0, 0, width, height};
        ActiveState().controller->put_Bounds(bounds);
        RECT actual{};
        if (SUCCEEDED(ActiveState().controller->get_Bounds(&actual))) {
            char diag[160]{};
            std::snprintf(diag, sizeof(diag),
                "WebView: 控制器实际 bounds=%ldx%ld (期望 %dx%d) dpi=%u capture=%d",
                actual.right - actual.left, actual.bottom - actual.top, width, height,
                static_cast<unsigned>(GetDpiForWindow(ActiveState().gameWindow)),
                capture ? 1 : 0);
            XBase::Log::Info(diag);
        }
    }
    ActiveState().boundsApplied = true;
    ActiveState().appliedLeft = screenLeft;
    ActiveState().appliedTop = screenTop;
    ActiveState().appliedWidth = width;
    ActiveState().appliedHeight = height;
    ActiveState().appliedClientWidth = clientWidth;
    ActiveState().appliedClientHeight = clientHeight;

    char message[224]{};
    std::snprintf(message, sizeof(message),
        "WebView bounds client=%dx%d display=%.0fx%.0f rect=%d,%d %dx%d capture=%d",
        clientWidth, clientHeight, displayWidth, displayHeight, screenLeft, screenTop, width, height,
        capture ? 1 : 0);
    XBase::Log::Info(message);
}

void ApplyVisibleLocked() {
    if (!ActiveState().hostWindow) return;
    // 贴图回显模式不接受焦点，否则游戏会失去键盘输入
    const bool captureMode = UseTexturePresentation();
    if (ActiveState().controller) {
        ActiveState().controller->put_IsVisible(ActiveState().visible ? TRUE : FALSE);
    }
    const bool canShow = ActiveState().visible && GameWindowCanHost();
    const bool wasVisible = IsWindowVisible(ActiveState().hostWindow) != FALSE;
    ShowWindow(ActiveState().hostWindow, canShow ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (canShow != wasVisible) {
        XBase::Log::Info(canShow ? "WebView: 宿主窗口显示（原生覆盖层）"
                                 : "WebView: 宿主窗口隐藏");
    }
    if (canShow) {
        SetWindowPos(
            ActiveState().hostWindow, HWND_TOPMOST,
            0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
    if (ActiveState().visible) {
        if (!captureMode) {
            // 子窗口宿主：焦点仍在游戏窗口，直接给子窗口 SetFocus 即可拿到键鼠
            SetFocus(ActiveState().hostWindow);
            if (ActiveState().controller) {
                ActiveState().controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            }
        } else if (ActiveState().gameWindow) {
            SetFocus(ActiveState().gameWindow);
        }
    } else if (ActiveState().gameWindow) {
        SetFocus(ActiveState().gameWindow);
    }
}

void ApplyZoomLocked() {
    if (ActiveState().controller) {
        ActiveState().controller->put_ZoomFactor(static_cast<double>(ActiveState().zoom));
    }
}

// 调用方需持有状态锁，异步创建结束后才允许销毁宿主窗口
void ReleaseControllerLocked() {
    if (ActiveState().webview && ActiveState().tokensRegistered) {
        ActiveState().webview->remove_NavigationStarting(ActiveState().navigationStartingToken);
        ActiveState().webview->remove_NavigationCompleted(ActiveState().navigationCompletedToken);
        ActiveState().webview->remove_DocumentTitleChanged(ActiveState().documentTitleToken);
        ActiveState().webview->remove_NewWindowRequested(ActiveState().newWindowToken);
        if (ActiveState().webMessageRegistered) {
            ActiveState().webview->remove_WebMessageReceived(ActiveState().webMessageToken);
            ActiveState().webMessageRegistered = false;
        }
        ActiveState().tokensRegistered = false;
    }
    if (ActiveState().controller) {
        if (ActiveState().acceleratorKeyRegistered) {
            ActiveState().controller->remove_AcceleratorKeyPressed(ActiveState().acceleratorKeyToken);
            ActiveState().acceleratorKeyRegistered = false;
        }
        ActiveState().controller->Close();
        ActiveState().controller->Release();
        ActiveState().controller = nullptr;
    }
    if (ActiveState().webview) {
        ActiveState().webview->Release();
        ActiveState().webview = nullptr;
    }
    if (ActiveState().environment) {
        ActiveState().environment->Release();
        ActiveState().environment = nullptr;
    }
    if (ActiveState().captureStream) {
        ActiveState().captureStream->Release();
        ActiveState().captureStream = nullptr;
    }
    if (ActiveState().texture) {
        ActiveState().texture->Release();
        ActiveState().texture = nullptr;
    }
    ActiveState().captureInFlight = false;
    ActiveState().previewReady = false;
    ActiveState().previewLogged = false;
    ActiveState().captureErrorLogged = false;
    ActiveState().textureWidth = 0;
    ActiveState().textureHeight = 0;
    ActiveState().previousMouseDown = false;
    ActiveState().lastForwardedMoveAt = 0;
    ActiveState().lastForwardedMoveX = 0.0f;
    ActiveState().lastForwardedMoveY = 0.0f;
    ActiveState().forwardedMoveValid = false;
    ActiveState().panelTextFocused = false;
    ActiveState().lastFocusPollAt = 0;
    ActiveState().focusPollInFlight = false;

    // 销毁异步宿主时，焦点/鼠标捕获不一定会随子窗口同步回到游戏窗口。
    // 清掉 WebView 注入的输入状态与 ShowCursor 计数，避免下一次回到游戏鼠标失效。
    if (GetCapture() == ActiveState().hostWindow) {
        ReleaseCapture();
    }
    while (ActiveState().cursorShows > 0) {
        ShowCursor(FALSE);
        --ActiveState().cursorShows;
    }
    if (ActiveState().hostWindow
        && GetForegroundWindow() == ActiveState().hostWindow
        && ActiveState().gameWindow
        && IsWindow(ActiveState().gameWindow)) {
        SetForegroundWindow(ActiveState().gameWindow);
    }
    DestroyHostWindow();
    if (ActiveState().gameWindow && IsWindow(ActiveState().gameWindow)
        && GetFocus() != ActiveState().gameWindow) {
        SetFocus(ActiveState().gameWindow);
    }
    XBase::Detail::Input::Reset();
    ActiveState().initialized = false;
    ActiveState().loading = false;
    ActiveState().canGoBack = false;
    ActiveState().canGoForward = false;
    ActiveState().boundsApplied = false;
    ActiveState().appliedClientWidth = 0;
    ActiveState().appliedClientHeight = 0;
    ActiveState().windowSuspended = false;
    ActiveState().hiddenByInactive = false;
    ActiveState().lastPlacementAt = 0;
}

// 同一个 XBase WebView 运行时只允许一个可见/创建中的视图。
// 切换页面时释放旧控制器，避免多个 HWND 与 WebView2 实例争抢输入和焦点。
void CloseOtherInstances(XBase::WebView::WebViewId keepId) {
    HWND keepWindow = nullptr;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        keepWindow = ActiveState().hostWindow;
    }

    // XMenu 与 XBaseRuntime.dll 可能各自带有一份静态 WebView 代码，
    // 通过进程内窗口消息把另一份实现持有的宿主也关闭掉。
    struct CloseContext {
        HWND keep;
    } context{keepWindow};
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL {
            auto* context = reinterpret_cast<CloseContext*>(parameter);
            if (window == context->keep) {
                return TRUE;
            }
            DWORD processId = 0;
            GetWindowThreadProcessId(window, &processId);
            if (processId != GetCurrentProcessId() || !GetPropW(window, kHostWindowMarker)) {
                return TRUE;
            }
            SendMessageW(window, HostCloseMessage(), 0, 0);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&context));

    std::vector<XBase::WebView::WebViewId> ids;
    if (keepId != XBase::WebView::DefaultInstance) {
        ids.push_back(XBase::WebView::DefaultInstance);
    }
    for (const auto& entry : s_instances) {
        if (entry.first != keepId) {
            ids.push_back(entry.first);
        }
    }

    for (const XBase::WebView::WebViewId id : ids) {
        WebViewState* state = FindState(id);
        if (!state) continue;

        ScopedState scope(state, id);
        bool shouldClose = false;
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            shouldClose = ActiveState().visible
                || ActiveState().initialized
                || ActiveState().createRequested
                || ActiveState().createInFlight;
        }
        if (!shouldClose) continue;

        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().visible = false;
            ActiveState().createRequested = false;
            if (ActiveState().createInFlight) {
                ActiveState().shutdownPending = true;
            } else {
                ReleaseControllerLocked();
            }
        }
        XBase::Log::Info(
            "WebView: 新视图显示前已关闭旧 WebView 实例 " + std::to_string(id));
    }
}

void ExecuteScript(const std::string& script) {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (!ActiveState().webview) return;
    ActiveState().webview->ExecuteScript(WideFrom(script).c_str(), nullptr);
}

std::string JsonEscape(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char character : value) {
        switch (character) {
        case '\\': escaped += "\\\\"; break;
        case '"': escaped += "\\\""; break;
        case '\n': escaped += "\\n"; break;
        case '\r': escaped += "\\r"; break;
        case '\t': escaped += "\\t"; break;
        default:
            if (static_cast<unsigned char>(character) < 0x20) {
                char buffer[8]{};
                std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                    static_cast<unsigned int>(static_cast<unsigned char>(character)));
                escaped += buffer;
            } else {
                escaped += character;
            }
            break;
        }
    }
    return escaped;
}

// DevTools 协议注入的是浏览器可信输入，能触发 React 的 pointer/keyboard 默认行为，
// 比手工 dispatchEvent 更接近真实键鼠，滑杆、输入框和焦点都能正常工作。
bool CallDevToolsProtocol(const char* method, const std::string& parameters) {
    ICoreWebView2* webview = nullptr;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (!ActiveState().webview || ActiveState().devToolsUnavailable) return false;
        webview = ActiveState().webview;
        webview->AddRef();
    }
    const HRESULT hr = webview->CallDevToolsProtocolMethod(
        WideFrom(method).c_str(), WideFrom(parameters).c_str(), nullptr);
    webview->Release();
    if (FAILED(hr)) {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (!ActiveState().devToolsUnavailable) {
            ActiveState().devToolsUnavailable = true;
            char message[160]{};
            std::snprintf(message, sizeof(message),
                "WebView: DevTools 输入通道不可用 hr=0x%08X，改用脚本注入",
                static_cast<unsigned int>(hr));
            XBase::Log::Warn(message);
        }
        return false;
    }
    return true;
}

void DispatchMouseToPage(
    const char* type, float x, float y, const char* button, int buttons, int clickCount) {
    char parameters[256]{};
    std::snprintf(parameters, sizeof(parameters),
        "{\"type\":\"%s\",\"x\":%.2f,\"y\":%.2f,\"button\":\"%s\",\"buttons\":%d,\"clickCount\":%d}",
        type, static_cast<double>(x), static_cast<double>(y), button, buttons, clickCount);
    CallDevToolsProtocol("Input.dispatchMouseEvent", parameters);
}

void InsertTextToPage(const std::string& text) {
    if (text.empty()) return;
    const std::string parameters = "{\"text\":\"" + JsonEscape(text) + "\"}";
    CallDevToolsProtocol("Input.insertText", parameters);
}

void DispatchKeyToPage(
    int virtualKey, const char* key, const char* code, int modifiers, const char* text) {
    char parameters[384]{};
    std::snprintf(parameters, sizeof(parameters),
        "{\"type\":\"%s\",\"windowsVirtualKeyCode\":%d,\"nativeVirtualKeyCode\":%d,"
        "\"key\":\"%s\",\"code\":\"%s\",\"modifiers\":%d%s%s}",
        text ? "keyDown" : "rawKeyDown", virtualKey, virtualKey, key, code, modifiers,
        text ? ",\"text\":\"" : "", text ? text : "");
    CallDevToolsProtocol("Input.dispatchKeyEvent", parameters);
    std::snprintf(parameters, sizeof(parameters),
        "{\"type\":\"keyUp\",\"windowsVirtualKeyCode\":%d,\"nativeVirtualKeyCode\":%d,"
        "\"key\":\"%s\",\"code\":\"%s\",\"modifiers\":%d}",
        virtualKey, virtualKey, key, code, modifiers);
    CallDevToolsProtocol("Input.dispatchKeyEvent", parameters);
}

bool DecodeImageToRgba(const std::vector<unsigned char>& data, unsigned char*& pixels, int& width, int& height) {
    if (data.empty() || data.size() > static_cast<std::size_t>(INT_MAX)) return false;

    int channels = 0;
    unsigned char* decoded = stbi_load_from_memory(
        data.data(), static_cast<int>(data.size()), &width, &height, &channels, 4);
    if (!decoded || width <= 0 || height <= 0) {
        if (decoded) stbi_image_free(decoded);
        width = 0;
        height = 0;
        return false;
    }

    // 图像库输出 RGBA，通道交换放到上传时顺手做，省一次全图遍历
    pixels = decoded;
    return true;
}

bool UploadTextureLocked(const unsigned char* pixels, int width, int height) {
    IDirect3DDevice9* device = XBase::Detail::Hooks::GetD3D9Device();
    if (!device || !pixels || width <= 0 || height <= 0) return false;

    if (!ActiveState().texture || ActiveState().textureWidth != width || ActiveState().textureHeight != height) {
        if (ActiveState().texture) {
            ActiveState().texture->Release();
            ActiveState().texture = nullptr;
        }
        IDirect3DTexture9* texture = nullptr;
        // 动态纹理配合 DISCARD 整块上传，一次到位；设备不支持再退回托管池
        if (SUCCEEDED(device->CreateTexture(
                static_cast<UINT>(width), static_cast<UINT>(height), 1,
                D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &texture, nullptr)) && texture) {
            ActiveState().textureDynamic = true;
        } else {
            texture = nullptr;
            if (FAILED(device->CreateTexture(
                    static_cast<UINT>(width), static_cast<UINT>(height), 1,
                    0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr)) || !texture) {
                return false;
            }
            ActiveState().textureDynamic = false;
        }
        ActiveState().texture = texture;
        ActiveState().textureWidth = width;
        ActiveState().textureHeight = height;
    }

    D3DLOCKED_RECT locked{};
    if (FAILED(ActiveState().texture->LockRect(0, &locked, nullptr, ActiveState().textureDynamic ? D3DLOCK_DISCARD : 0))) {
        ActiveState().texture->Release();
        ActiveState().texture = nullptr;
        ActiveState().textureWidth = 0;
        ActiveState().textureHeight = 0;
        ActiveState().previewReady = false;
        return false;
    }
    // 解出来是 RGBA，纹理要 BGRA，逐行边换边拷，读写各过一遍就够
    const std::size_t sourceStride = static_cast<std::size_t>(width) * 4;
    for (int row = 0; row < height; ++row) {
        const unsigned char* source = pixels + static_cast<std::size_t>(row) * sourceStride;
        auto* target = static_cast<unsigned char*>(locked.pBits) + static_cast<std::size_t>(row) * locked.Pitch;
        for (int column = 0; column < width; ++column) {
            const std::size_t offset = static_cast<std::size_t>(column) * 4;
            target[offset + 0] = source[offset + 2];
            target[offset + 1] = source[offset + 1];
            target[offset + 2] = source[offset + 0];
            target[offset + 3] = 255;
        }
    }
    ActiveState().texture->UnlockRect(0);
    ActiveState().previewReady = true;
    return true;
}

void StartCapture();

#define XBASE_WEBVIEW_HANDLER_BODY(InterfaceName)                                      \
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {    \
        if (!object) return E_POINTER;                                                 \
        *object = nullptr;                                                             \
        if (riid == IID_IUnknown || riid == __uuidof(InterfaceName)) {                 \
            *object = static_cast<InterfaceName*>(this);                               \
            AddRef();                                                                  \
            return S_OK;                                                               \
        }                                                                              \
        return E_NOINTERFACE;                                                          \
    }                                                                                  \
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refCount_; }                  \
    ULONG STDMETHODCALLTYPE Release() override {                                       \
        const ULONG remaining = --refCount_;                                           \
        if (remaining == 0) delete this;                                               \
        return remaining;                                                              \
    }                                                                                  \
    std::atomic<ULONG> refCount_{1};

class CaptureCompletedHandler final : public ICoreWebView2CapturePreviewCompletedHandler {
public:
    explicit CaptureCompletedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2CapturePreviewCompletedHandler)

    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode) override {
        ScopedState scope(state_, FindInstanceId(state_));
        std::vector<unsigned char> data;
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            IStream* stream = ActiveState().captureStream;
            ActiveState().captureStream = nullptr;
            ActiveState().captureInFlight = false;
            ActiveState().lastCaptureAt = static_cast<unsigned long long>(XBase::Platform::MonotonicMilliseconds());

            if (stream && SUCCEEDED(errorCode)) {
                STATSTG stat{};
                if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME))) {
                    const ULONGLONG size = stat.cbSize.QuadPart;
                    if (size > 0 && size < 64ull * 1024ull * 1024ull) {
                        data.resize(static_cast<std::size_t>(size));
                        LARGE_INTEGER origin{};
                        stream->Seek(origin, STREAM_SEEK_SET, nullptr);
                        ULONG read = 0;
                        if (FAILED(stream->Read(data.data(), static_cast<ULONG>(size), &read)) || read != size) {
                            data.clear();
                        }
                    }
                }
            }
            if (stream) stream->Release();
        }

        if (!data.empty()) {
            unsigned char* pixels = nullptr;
            int width = 0;
            int height = 0;
            if (DecodeImageToRgba(data, pixels, width, height)) {
                std::lock_guard<std::mutex> lock(ActiveState().mutex);
                if (UploadTextureLocked(pixels, width, height) && !ActiveState().previewLogged) {
                    ActiveState().previewLogged = true;
                    XBase::Log::Info(
                        "WebView: 抓帧回显已就绪，画面 "
                        + std::to_string(width) + "x" + std::to_string(height));
                }
                stbi_image_free(pixels);
            }
        }
        if (FAILED(errorCode) && !ActiveState().captureErrorLogged) {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().captureErrorLogged = true;
            char message[128]{};
            std::snprintf(message, sizeof(message),
                "WebView: 抓帧失败 hr=0x%08X", static_cast<unsigned int>(errorCode));
            XBase::Log::Warn(message);
        }
        return S_OK;
    }
private:
    WebViewState* state_;
};

// 贴图模式下系统键盘留在游戏窗口，页面拿不到输入焦点状态，
// 这里低频查询一次，供热键判断“用户正在输入文字”并让路。
class FocusPollHandler final : public ICoreWebView2ExecuteScriptCompletedHandler {
public:
    explicit FocusPollHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2ExecuteScriptCompletedHandler)

    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, LPCWSTR result) override {
        ScopedState scope(state_, FindInstanceId(state_));
        bool focused = false;
        if (SUCCEEDED(errorCode) && result) {
            const std::wstring text(result);
            focused = text.find(L"true") != std::wstring::npos;
        }
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        ActiveState().panelTextFocused = focused;
        ActiveState().focusPollInFlight = false;
        return S_OK;
    }
private:
    WebViewState* state_;
};

void StartCapture() {
    ICoreWebView2* webview = nullptr;
    bool captureActive = false;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (ActiveState().captureInFlight || !ActiveState().webview || !ActiveState().visible) return;
        webview = ActiveState().webview;
        webview->AddRef();
        ActiveState().captureInFlight = true;
        captureActive = ActiveState().captureActive;
    }

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || !stream) {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        ActiveState().captureInFlight = false;
        webview->Release();
        return;
    }

    auto* handler = new CaptureCompletedHandler(&ActiveState());
    // 静止时用 PNG 保证清晰度，交互期用 JPEG 压低编码与解码开销
    const COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT format =
        captureActive ? COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_JPEG
                      : COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG;
    const HRESULT hr = webview->CapturePreview(format, stream, handler);
    handler->Release();
    webview->Release();

    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (FAILED(hr)) {
        stream->Release();
        ActiveState().captureInFlight = false;
        return;
    }
    ActiveState().captureStream = stream;
}

void PollPanelTextFocus() {
    ICoreWebView2* webview = nullptr;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (!ActiveState().webview || !ActiveState().visible || !ActiveState().captureMode
            || ActiveState().focusPollInFlight) {
            return;
        }
        const unsigned long long now =
            static_cast<unsigned long long>(XBase::Platform::MonotonicMilliseconds());
        if (ActiveState().lastFocusPollAt != 0
            && now - ActiveState().lastFocusPollAt < 150) {
            return;
        }
        ActiveState().lastFocusPollAt = now;
        ActiveState().focusPollInFlight = true;
        webview = ActiveState().webview;
        webview->AddRef();
    }

    static const wchar_t* kFocusScript =
        L"(function(){var e=document.activeElement;"
        L"return !!(e&&(e.tagName==='INPUT'||e.tagName==='TEXTAREA'||e.isContentEditable));})()";
    auto* handler = new FocusPollHandler(&ActiveState());
    const HRESULT hr = webview->ExecuteScript(kFocusScript, handler);
    handler->Release();
    webview->Release();
    if (FAILED(hr)) {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        ActiveState().focusPollInFlight = false;
    }
}

// 网页子窗口持有焦点时按键不会到达游戏窗口，转发给 XBase 输入系统以便菜单热键继续工作
class AcceleratorKeyPressedHandler final : public ICoreWebView2AcceleratorKeyPressedEventHandler {
public:
    explicit AcceleratorKeyPressedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2AcceleratorKeyPressedEventHandler)

    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2Controller* sender, ICoreWebView2AcceleratorKeyPressedEventArgs* args) override {
        ScopedState scope(state_, FindInstanceId(state_));
        if (!args) return S_OK;
        COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
        if (FAILED(args->get_KeyEventKind(&kind))) return S_OK;
        UINT virtualKey = 0;
        if (FAILED(args->get_VirtualKey(&virtualKey))) return S_OK;

        const bool down = kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN
            || kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN;
        XBase::Detail::Input::HandleVirtualKey(static_cast<std::uint32_t>(virtualKey), down, false);
        return S_OK;
    }
private:
    WebViewState* state_;
};

class NavigationStartingHandler final : public ICoreWebView2NavigationStartingEventHandler {
public:
    explicit NavigationStartingHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2NavigationStartingEventHandler)

    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args) override {
        ScopedState scope(state_, FindInstanceId(state_));
        std::string url;
        if (args) {
            LPWSTR uri = nullptr;
            if (SUCCEEDED(args->get_Uri(&uri))) {
                url = Utf8FromCoTaskMem(uri);
            }
        }
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().loading = true;
            ActiveState().lastError = 0;
            if (!url.empty()) ActiveState().url = url;
        }
        NotifyStateChanged();
        return S_OK;
    }
private:
    WebViewState* state_;
};

class NavigationCompletedHandler final : public ICoreWebView2NavigationCompletedEventHandler {
public:
    explicit NavigationCompletedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2NavigationCompletedEventHandler)

    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args) override {
        ScopedState scope(state_, FindInstanceId(state_));
        bool canGoBack = false;
        bool canGoForward = false;
        RefreshHistoryFlags(sender, canGoBack, canGoForward);
        const std::string url = SourceOf(sender);

        int error = 0;
        if (args) {
            COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            if (SUCCEEDED(args->get_WebErrorStatus(&status))) {
                error = static_cast<int>(status);
            }
        }

        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().loading = false;
            ActiveState().canGoBack = canGoBack;
            ActiveState().canGoForward = canGoForward;
            ActiveState().lastError = error;
            if (!url.empty()) ActiveState().url = url;
            // 页面加载完成后置脏，让游戏线程的 ProcessPlacement 再推一次面板尺寸，
            // 避免首帧尺寸未及时传递导致比例错/偏小
            ActiveState().boundsApplied = false;
        }
        NotifyStateChanged();
        return S_OK;
    }
private:
    WebViewState* state_;
};

class DocumentTitleChangedHandler final : public ICoreWebView2DocumentTitleChangedEventHandler {
public:
    explicit DocumentTitleChangedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2DocumentTitleChangedEventHandler)

    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, IUnknown*) override {
        ScopedState scope(state_, FindInstanceId(state_));
        const std::string title = TitleOf(sender);
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().title = title;
        }
        NotifyStateChanged();
        return S_OK;
    }
private:
    WebViewState* state_;
};

// 网页用 postMessage 发来的 JSON 原样转给宿主注册的处理函数
class WebMessageReceivedHandler final : public ICoreWebView2WebMessageReceivedEventHandler {
public:
    explicit WebMessageReceivedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2WebMessageReceivedEventHandler)

    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) override {
        ScopedState scope(state_, FindInstanceId(state_));
        if (!args) return S_OK;

        std::string message;
        LPWSTR json = nullptr;
        if (SUCCEEDED(args->get_WebMessageAsJson(&json)) && json) {
            message = Utf8FromCoTaskMem(json);
        }
        if (message.empty()) return S_OK;

        XBase::WebView::MessageHandler handler = nullptr;
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            handler = ActiveState().messageHandler;
        }
        if (handler) {
            handler(message);
        }
        return S_OK;
    }
private:
    WebViewState* state_;
};

class NewWindowRequestedHandler final : public ICoreWebView2NewWindowRequestedEventHandler {
public:
    explicit NewWindowRequestedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2NewWindowRequestedEventHandler)

    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args) override {
        ScopedState scope(state_, FindInstanceId(state_));
        if (!sender || !args) return S_OK;
        args->put_Handled(TRUE);
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
            sender->Navigate(uri);
            CoTaskMemFree(uri);
        }
        return S_OK;
    }
private:
    WebViewState* state_;
};

class ControllerCompletedHandler final : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
public:
    explicit ControllerCompletedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)

    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Controller* controller) override {
        ScopedState scope(state_, FindInstanceId(state_));
        bool ready = false;
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().createInFlight = false;

            if (ActiveState().shutdownPending || !ActiveState().hostWindow || !IsWindow(ActiveState().hostWindow)) {
                ActiveState().shutdownPending = false;
                if (controller) {
                    controller->Close();
                }
                ReleaseControllerLocked();
            } else if (FAILED(errorCode) || !controller) {
                XBase::Log::Error("WebView: WebView2 控制器创建失败");
            } else {
                ActiveState().controller = controller;
                ActiveState().controller->AddRef();
                ActiveState().controller->put_IsVisible(FALSE);
                // 新建控制器后必须强制重新应用面板尺寸：创建前 boundsApplied 已为 true，
                // 若不清零，ApplyBoundsLocked 会因“几何未变”直接 early-return，从不对新控制器
                // 执行 put_Bounds → 网页用默认尺寸渲染（比例错/偏小），直到用户拖拽触发 WM_SIZE 才纠正。
                ActiveState().boundsApplied = false;
                ApplyBoundsLocked();
                ApplyZoomLocked();

                auto* acceleratorKey = new AcceleratorKeyPressedHandler(state_);
                if (SUCCEEDED(ActiveState().controller->add_AcceleratorKeyPressed(
                        acceleratorKey, &ActiveState().acceleratorKeyToken))) {
                    ActiveState().acceleratorKeyRegistered = true;
                }
                acceleratorKey->Release();

                ICoreWebView2* webview = nullptr;
                if (SUCCEEDED(ActiveState().controller->get_CoreWebView2(&webview)) && webview) {
                    ActiveState().webview = webview;
                    ICoreWebView2Settings* settings = nullptr;
                    if (SUCCEEDED(webview->get_Settings(&settings)) && settings) {
                        settings->put_IsStatusBarEnabled(FALSE);
                        settings->put_AreDevToolsEnabled(TRUE);
                        settings->Release();
                    }

                    auto* navigationStarting = new NavigationStartingHandler(state_);
                    auto* navigationCompleted = new NavigationCompletedHandler(state_);
                    auto* titleChanged = new DocumentTitleChangedHandler(state_);
                    auto* newWindow = new NewWindowRequestedHandler(state_);
                    if (SUCCEEDED(webview->add_NavigationStarting(navigationStarting, &ActiveState().navigationStartingToken))
                        && SUCCEEDED(webview->add_NavigationCompleted(navigationCompleted, &ActiveState().navigationCompletedToken))
                        && SUCCEEDED(webview->add_DocumentTitleChanged(titleChanged, &ActiveState().documentTitleToken))
                        && SUCCEEDED(webview->add_NewWindowRequested(newWindow, &ActiveState().newWindowToken))) {
                        ActiveState().tokensRegistered = true;
                    }
                    navigationStarting->Release();
                    navigationCompleted->Release();
                    titleChanged->Release();
                    newWindow->Release();

                    auto* webMessage = new WebMessageReceivedHandler(state_);
                    if (SUCCEEDED(webview->add_WebMessageReceived(webMessage, &ActiveState().webMessageToken))) {
                        ActiveState().webMessageRegistered = true;
                    }
                    webMessage->Release();

                    // 页面脚本注入要等控制器就绪，这里把登记过的全部补上，不清空，
                    // 之后再重建控制器时还要用同一份清单
                    for (const std::string& script : ActiveState().documentScripts) {
                        webview->AddScriptToExecuteOnDocumentCreated(WideFrom(script).c_str(), nullptr);
                    }

                    ApplyVirtualHostsLocked(webview);

                    ActiveState().canGoBack = false;
                    ActiveState().canGoForward = false;
                    ActiveState().url = SourceOf(webview);
                    ActiveState().title = TitleOf(webview);

                    const std::string html = !ActiveState().pendingHtml.empty()
                        ? ActiveState().pendingHtml
                        : ActiveState().sourceHtml;
                    const std::string url = !ActiveState().pendingUrl.empty()
                        ? ActiveState().pendingUrl
                        : ActiveState().sourceUrl;
                    if (!html.empty()) {
                        webview->NavigateToString(WideFrom(html).c_str());
                        ActiveState().pendingHtml.clear();
                    } else if (!url.empty()) {
                        webview->Navigate(WideFrom(url).c_str());
                        ActiveState().pendingUrl.clear();
                    }
                }
                ActiveState().initialized = true;
                if (ActiveState().visible) {
                    ApplyVisibleLocked();
                }
                ready = true;
            }
        }

        if (ready) {
            XBase::Log::Info("WebView: WebView2 控制器就绪");
        }
        NotifyStateChanged();
        return S_OK;
    }
private:
    WebViewState* state_;
};

class EnvironmentCompletedHandler final : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
public:
    explicit EnvironmentCompletedHandler(WebViewState* state) : state_(state) {}
    XBASE_WEBVIEW_HANDLER_BODY(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)

    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Environment* environment) override {
        ScopedState scope(state_, FindInstanceId(state_));
        if (FAILED(errorCode) || !environment) {
            {
                std::lock_guard<std::mutex> lock(ActiveState().mutex);
                ActiveState().createInFlight = false;
                ActiveState().createRequested = false;
            }
            XBase::Log::Error("WebView: WebView2 环境创建失败");
            NotifyStateChanged();
            return S_OK;
        }

        ICoreWebView2Environment* storedEnvironment = nullptr;
        HWND hostWindow = nullptr;
        bool cancelled = false;
        {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            cancelled = ActiveState().shutdownPending || !ActiveState().createRequested;
            if (!cancelled) {
                ActiveState().environment = environment;
                ActiveState().environment->AddRef();
                storedEnvironment = ActiveState().environment;
                hostWindow = ActiveState().hostWindow;
            }
        }
        if (cancelled) {
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().createInFlight = false;
            ActiveState().createRequested = false;
            ActiveState().shutdownPending = false;
            return S_OK;
        }
        if (!hostWindow || !IsWindow(hostWindow)) {
            XBase::Log::Error("WebView: 宿主窗口缺失，无法创建控制器");
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().createInFlight = false;
            ReleaseControllerLocked();
            return S_OK;
        }
        auto* handler = new ControllerCompletedHandler(state_);
        const HRESULT hr = storedEnvironment->CreateCoreWebView2Controller(hostWindow, handler);
        handler->Release();
        if (FAILED(hr)) {
            XBase::Log::Error("WebView: 控制器创建请求失败");
        }
        return S_OK;
    }
private:
    WebViewState* state_;
};

bool EnsureHostWindow() {
    if (ActiveState().hostWindow) return true;
    if (!ActiveState().gameWindow) return false;

    static bool classRegistered = false;
    if (!classRegistered) {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = &HostWindowProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        const std::wstring className = HostWindowClassName();
        windowClass.lpszClassName = className.c_str();
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            XBase::Log::Error("WebView: 宿主窗口类注册失败");
            return false;
        }
        classRegistered = true;
    }

    // 与 v0.1.0-rc 一致：以游戏窗口为父的 WS_CHILD 子窗口做宿主（原生网页直接叠在游戏窗口客户区内）
    ActiveState().hostWindow = CreateWindowExW(
        0,
        HostWindowClassName().c_str(), L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 1, 1,
        ActiveState().gameWindow, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!ActiveState().hostWindow) {
        XBase::Log::Error("WebView: 宿主窗口创建失败");
        return false;
    }
    SetPropW(ActiveState().hostWindow, kHostWindowMarker, reinterpret_cast<HANDLE>(1));
    s_hostStates[ActiveState().hostWindow] = &ActiveState();
    return true;
}

void DestroyHostWindow() {
    if (!ActiveState().hostWindow) return;
    RemovePropW(ActiveState().hostWindow, kHostWindowMarker);
    s_hostStates.erase(ActiveState().hostWindow);
    DestroyWindow(ActiveState().hostWindow);
    ActiveState().hostWindow = nullptr;
}

LRESULT CALLBACK HostWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    WebViewState* windowState = nullptr;
    const auto stateIt = s_hostStates.find(window);
    if (stateIt != s_hostStates.end()) {
        windowState = stateIt->second;
    }
    ScopedState scope(windowState, windowState ? FindInstanceId(windowState) : XBase::WebView::DefaultInstance);
    if (message == HostCloseMessage()) {
        if (windowState) {
            XBase::Log::Info("WebView: 收到新视图请求，关闭当前跨模块宿主");
            // 旧模块的 ReactUi 会在下一帧按菜单状态自动重显；
            // 关闭宿主时同步收起它，避免与新面板互相抢占。
            XBase::Hooks::SetBackgroundInputActive(false);
            XBase::Hooks::SetBackgroundRenderActive(false);
            XBase::Hooks::SetMenuVisible(false);
            std::lock_guard<std::mutex> lock(ActiveState().mutex);
            ActiveState().visible = false;
            ActiveState().createRequested = false;
            if (ActiveState().createInFlight) {
                ActiveState().shutdownPending = true;
                ApplyVisibleLocked();
            } else {
                ReleaseControllerLocked();
            }
        }
        return 0;
    }
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        XBase::Detail::Input::HandleVirtualKey(
            static_cast<std::uint32_t>(wParam), true, (lParam & (1LL << 30)) != 0);
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        XBase::Detail::Input::HandleVirtualKey(static_cast<std::uint32_t>(wParam), false, false);
        break;
    case WM_SIZE:
        // 不再用窗口 lParam(客户区) 覆盖控制器尺寸：网页尺寸统一由面板 ApplyBounds 决定，
        // 否则 WebView2 会按窗口客户区渲染，导致网页尺寸/比例和面板不一致（被拉伸或缩小）
        if (ActiveState().controller) {
            RECT bounds{0, 0,
                static_cast<LONG>(ActiveState().bounds.right - ActiveState().bounds.left),
                static_cast<LONG>(ActiveState().bounds.bottom - ActiveState().bounds.top)};
            ActiveState().controller->put_Bounds(bounds);
        }
        return 0;
    case WM_CLOSE:
    case WM_DESTROY:
    case WM_SETFOCUS:
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

namespace XBase::WebView {

WebViewId Create() {
    const WebViewId id = s_nextInstanceId++;
    s_instances.emplace(id, std::make_unique<WebViewState>());
    return id;
}

void Destroy(WebViewId id) {
    if (id == DefaultInstance) {
        Shutdown(id);
        return;
    }
    auto found = s_instances.find(id);
    if (found == s_instances.end()) return;
    {
        ScopedState scope(found->second.get(), id);
        Shutdown(id);
    }
    // 异步环境/控制器回调可能仍然持有状态指针，保留槽位直到进程退出，
    // 避免销毁实例后回调访问悬空内存。后续创建会使用新的 ID。
}

WebViewId CurrentInstance() {
    return ActiveInstance();
}

bool IsRuntimeAvailable(WebViewId id) {
#if defined(XBASE_BACKEND_III)
    // GTA III 独占全屏时交换链会永久盖住覆盖窗口，只有窗口化/无边框模式
    // 才允许加载 WebView2，避免创建浏览器进程后仍然看不到面板。
    if (XBase::Hooks::GetWindowMode() == XBase::Hooks::WindowMode::Fullscreen) {
        static bool notified = false;
        if (!notified) {
            notified = true;
            XBase::Log::Info(
                "WebView: GTA III 需要窗口化或无边框模式才能使用 WebView2，"
                "当前为独占全屏，界面回退 ImGui");
        }
        return false;
    }
#endif
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (ActiveState().runtimeState >= 0) {
        return ActiveState().runtimeState == 1;
    }
    if (!LoadRuntime()) {
        ActiveState().runtimeState = 0;
        return false;
    }
    LPWSTR version = nullptr;
    const HRESULT hr = s_runtime.getVersion(nullptr, &version);
    if (version) {
        CoTaskMemFree(version);
    }
    ActiveState().runtimeState = SUCCEEDED(hr) ? 1 : 0;
    return ActiveState().runtimeState == 1;
}

bool IsRuntimeAvailable() {
    return IsRuntimeAvailable(ActiveInstance());
}

bool Init(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    // 只登记请求。真正的创建延迟到宿主请求页面后的 Process 安全点执行，
    // 避免在渲染钩子里重入消息循环，也避免未使用网页时启动源码进程。
    if (!IsRuntimeAvailable()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().initRequested = true;
    return true;
}

bool Init() {
    return Init(ActiveInstance());
}

bool IsInitialized(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    return ActiveState().initRequested || ActiveState().initialized;
}

bool IsInitialized() {
    return IsInitialized(ActiveInstance());
}

void NotifyGameInit() {
    SetVisible(DefaultInstance, false);
    std::vector<WebViewId> ids;
    for (const auto& entry : s_instances) ids.push_back(entry.first);
    for (const WebViewId id : ids) {
        SetVisible(id, false);
    }
}

void ProcessCreation();

// 菜单关闭后网页面板失去宿主，自动隐藏，避免覆盖层残留并持续抢占焦点
void ProcessMenuTransition() {
    const bool menuVisible = XBase::Hooks::IsMenuVisible();

    bool shouldHide = false;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (menuVisible) {
            ActiveState().menuWasVisible = true;
        } else if (ActiveState().menuWasVisible) {
            ActiveState().menuWasVisible = false;
            shouldHide = ActiveState().visible;
        }
    }
    if (shouldHide) {
        SetVisible(false);
    }
}

// 独占全屏下 HWND 覆盖层不可见，改为定时抓帧供宿主以贴图绘制
void ProcessCapture() {
    const unsigned long long now = static_cast<unsigned long long>(Platform::MonotonicMilliseconds());

    const bool menuVisible = XBase::Hooks::IsMenuVisible();
    bool wantCapture = false;
    bool modeChanged = false;
    bool captureMode = false;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (ActiveState().lastModeCheckAt == 0 || now - ActiveState().lastModeCheckAt >= kCaptureModeCheckMs) {
            ActiveState().lastModeCheckAt = now;
            // 独占全屏或显式请求时改走贴图回显
            const bool exclusive = UseTexturePresentation();
            if (exclusive != ActiveState().captureMode) {
                ActiveState().captureMode = exclusive;
                modeChanged = true;
            }
        }
        captureMode = ActiveState().captureMode;
        if (ActiveState().captureMode && ActiveState().initialized && ActiveState().visible && !ActiveState().captureInFlight) {
            // 菜单开着就按交互期算，否则用户停下来看面板，画面就停在几秒前的样子
            const bool active = menuVisible
                || now - ActiveState().lastInteractionAt < kCaptureActiveWindowMs;
            ActiveState().captureActive = active;
            const unsigned long long interval = active ? kCaptureActiveIntervalMs : kCaptureIdleIntervalMs;
            wantCapture = ActiveState().lastCaptureAt == 0 || now - ActiveState().lastCaptureAt >= interval;
        }
        if (modeChanged && ActiveState().hostWindow && ActiveState().gameWindow) {
            // 抓帧模式改变渲染表面大小，重新应用一次边界
            ActiveState().boundsApplied = false;
            ApplyBoundsLocked();
        }
    }
    if (modeChanged) {
        D3DPRESENT_PARAMETERS parameters{};
        const bool hasPresent = ReadSwapChainParameters(parameters);
        char message[224]{};
        std::snprintf(message, sizeof(message),
            "WebView: 呈现模式切换 capture=%d windowed=%d gameFullscreen=%d",
            captureMode ? 1 : 0,
            hasPresent ? static_cast<int>(parameters.Windowed) : -1,
            XBase::Detail::Hooks::IsGameFullscreen() ? 1 : 0);
        XBase::Log::Info(message);
    }
    if (wantCapture) {
        StartCapture();
    }
    if (captureMode) {
        PollPanelTextFocus();
    }
}

// 面板获得焦点期间按键只到达网页子窗口，用系统状态补齐输入，保证菜单热键仍可关闭菜单
void ProcessKeyboardFallback() {
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (!ActiveState().initialized || !ActiveState().visible) return;
    }
    XBase::Detail::Input::PollFromSystem();
}

// 游戏窗口尺寸、最小化状态或句柄变化后重新摆放宿主，避免面板停在旧尺寸或缩略尺寸上
void ProcessPlacement() {
    if (!ActiveState().hostWindow) return;
    if (!IsWindow(ActiveState().hostWindow)) return;

    const HWND gameWindow = XBase::Detail::Hooks::GetGameWindow();
    if (gameWindow && gameWindow != ActiveState().gameWindow) {
        if (ActiveState().gameWindow) {
            XBase::Log::Info("WebView: 游戏窗口句柄变化，迁移宿主窗口");
        }
        SetWindowLongPtrW(
            ActiveState().hostWindow, GWLP_HWNDPARENT,
            reinterpret_cast<LONG_PTR>(gameWindow));
        ActiveState().gameWindow = gameWindow;
        ActiveState().boundsApplied = false;
        ActiveState().appliedClientWidth = 0;
        ActiveState().appliedClientHeight = 0;
    }
    if (!ActiveState().gameWindow || !IsWindow(ActiveState().gameWindow)) return;

    if (!GameWindowCanHost()) {
        if (IsWindowVisible(ActiveState().hostWindow)) {
            ShowWindow(ActiveState().hostWindow, SW_HIDE);
        }
        ActiveState().boundsApplied = false;
        ActiveState().appliedClientWidth = 0;
        ActiveState().appliedClientHeight = 0;
        return;
    }

    RECT client{};
    if (!GetClientRect(ActiveState().gameWindow, &client)) return;
    const int clientWidth = client.right - client.left;
    const int clientHeight = client.bottom - client.top;
    if (!ActiveState().boundsApplied
        || clientWidth != ActiveState().appliedClientWidth
        || clientHeight != ActiveState().appliedClientHeight) {
        ApplyBoundsLocked();
    }

    if (!ActiveState().visible) {
        ActiveState().hiddenByInactive = false;
        return;
    }

    // 游戏被其他程序切到后台时收起置顶窗口，回到游戏后再恢复，避免浮在别的应用之上
    const HWND foreground = GetForegroundWindow();
    const bool gameActive = foreground == ActiveState().gameWindow
        || foreground == ActiveState().hostWindow;
    if (!gameActive) {
        if (IsWindowVisible(ActiveState().hostWindow)) {
            ShowWindow(ActiveState().hostWindow, SW_HIDE);
        }
        ActiveState().hiddenByInactive = true;
        return;
    }
    ActiveState().hiddenByInactive = false;

    if (!IsWindowVisible(ActiveState().hostWindow)) {
        ShowWindow(ActiveState().hostWindow, SW_SHOWNOACTIVATE);
    }

    // 定期重新确认置顶，避免被其他置顶窗口压住
    const unsigned long long now = static_cast<unsigned long long>(Platform::MonotonicMilliseconds());
    if (ActiveState().lastPlacementAt == 0 || now - ActiveState().lastPlacementAt >= 500) {
        ActiveState().lastPlacementAt = now;
        SetWindowPos(
            ActiveState().hostWindow, HWND_TOPMOST,
            0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

// 游戏在游玩状态会隐藏系统光标，面板以原生窗口显示时需要把光标重新显示出来，
// 独占全屏抓帧预览不占屏幕，保持游戏自己的光标状态
void ProcessCursorVisibility() {
    bool panelShown = false;
    HWND hostWindow = nullptr;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        // 贴图回显时游戏已经隐藏了系统光标，面板仍需要一个可点击的指针
        panelShown = ActiveState().initialized && ActiveState().visible;
        hostWindow = ActiveState().hostWindow;
    }

    if (panelShown) {
        CURSORINFO info{};
        info.cbSize = sizeof(info);
        if (GetCursorInfo(&info) && info.flags == 0 && ShowCursor(TRUE) >= 0) {
            ++ActiveState().cursorShows;
        }

        // 游戏在游玩状态会把光标形状设成空，落在面板上时补回箭头形状。
        // 贴图模式下宿主窗口在屏幕外，命中区域必须按面板矩形换算，不能用宿主窗口。
        if (hostWindow && IsWindow(hostWindow) && ActiveState().gameWindow) {
            POINT cursor{};
            RECT client{};
            if (GetCursorPos(&cursor) && GetClientRect(ActiveState().gameWindow, &client)) {
                const int clientWidth = client.right - client.left;
                const int clientHeight = client.bottom - client.top;
                float displayWidth = 0.0f;
                float displayHeight = 0.0f;
                XBase::Detail::Hooks::GetDisplaySize(displayWidth, displayHeight);
                float scaleX = 1.0f;
                float scaleY = 1.0f;
                if (displayWidth > 1.0f && displayHeight > 1.0f
                    && clientWidth > 0 && clientHeight > 0) {
                    scaleX = static_cast<float>(clientWidth) / displayWidth;
                    scaleY = static_cast<float>(clientHeight) / displayHeight;
                }
                POINT origin{0, 0};
                if (ClientToScreen(ActiveState().gameWindow, &origin)) {
                    const RECT panelRect{
                        origin.x + static_cast<LONG>(ActiveState().bounds.left * scaleX),
                        origin.y + static_cast<LONG>(ActiveState().bounds.top * scaleY),
                        origin.x + static_cast<LONG>(ActiveState().bounds.right * scaleX),
                        origin.y + static_cast<LONG>(ActiveState().bounds.bottom * scaleY)};
                    if (PtInRect(&panelRect, cursor)) {
                        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
                    }
                }
            }
        }
        return;
    }

    if (ActiveState().cursorShows > 0) {
        for (int index = 0; index < ActiveState().cursorShows; ++index) {
            ShowCursor(FALSE);
        }
        ActiveState().cursorShows = 0;
    }
}

void Process() {
    ProcessMenuTransition();
    ProcessCreation();
    ProcessCapture();
    ProcessPlacement();
    ProcessKeyboardFallback();
    ProcessCursorVisibility();

    std::vector<WebViewId> ids;
    ids.reserve(s_instances.size());
    for (const auto& entry : s_instances) ids.push_back(entry.first);
    for (const WebViewId id : ids) {
        WebViewState* state = FindState(id);
        if (!state) continue;
        ScopedState scope(state, id);
        ProcessMenuTransition();
        ProcessCreation();
        ProcessCapture();
        ProcessPlacement();
        ProcessKeyboardFallback();
        ProcessCursorVisibility();
    }
}

void ProcessCreation() {
    if (!ActiveState().createRequested || ActiveState().initialized || ActiveState().createInFlight
        || ActiveState().shutdownPending) {
        return;
    }

    const HWND gameWindow = Detail::Hooks::GetGameWindow();
    const HWND fallbackWindow = gameWindow ? gameWindow : GetForegroundWindow();
    if (!fallbackWindow) {
        return;
    }

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
        Log::Error("WebView: COM 初始化失败");
        return;
    }

    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (!ActiveState().createRequested || ActiveState().initialized || ActiveState().createInFlight) {
            return;
        }
        ActiveState().gameWindow = fallbackWindow;
        if (!EnsureHostWindow()) {
            ActiveState().createRequested = false;
            Log::Error("WebView: 宿主窗口创建失败");
            return;
        }
    }

    // 网页视图用户数据放用户应用数据下 com.yuinijika.xbase 的 webview2 目录，不落在游戏目录，
    // 游戏目录常被整体打包分享，EBWebView 里的缓存与登录态不该跟着一起走
    std::string dataFolder = XBase::Platform::AppDataDirectory();
    if (!dataFolder.empty()) {
        // EnsureDirectory 只建最后一级，先把 com.yuinijika.xbase 建出来
        Platform::EnsureDirectory(dataFolder);
        const std::string sharedFolder = dataFolder + "webview2\\";
        Platform::EnsureDirectory(sharedFolder);
        dataFolder = sharedFolder + "instance_" + std::to_string(ActiveInstance());
    }
    if (dataFolder.empty() || !Platform::EnsureDirectory(dataFolder)) {
        // AppData 不可用时退回游戏目录，至少保证网页视图可用
        const std::string sharedFolder = XBase::Platform::XBaseDirectory() + "webview2\\";
        Platform::EnsureDirectory(sharedFolder);
        dataFolder = sharedFolder + "instance_" + std::to_string(ActiveInstance());
        Platform::EnsureDirectory(dataFolder);
    }

    static bool legacyDataFolderWarned = false;
    if (!legacyDataFolderWarned) {
        legacyDataFolderWarned = true;
        const std::string legacy = XBase::Platform::XBaseDirectory() + "webview2";
        if (Platform::DirectoryExists(legacy)) {
            Log::Warn("WebView: 检测到旧用户数据目录 <游戏目录>\\XBase\\webview2，已改用 AppData，旧目录可手动删除");
        }
    }

    auto* handler = new EnvironmentCompletedHandler(&ActiveState());
    const HRESULT hr = s_runtime.createEnvironment(
        nullptr,
        WideFrom(dataFolder).c_str(),
        nullptr,
        handler);
    handler->Release();

    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (FAILED(hr)) {
        ActiveState().createRequested = false;
        Log::Error("WebView: WebView2 环境创建请求失败");
        return;
    }
    ActiveState().createInFlight = true;
}

// 关闭面板会释放浏览器与宿主窗口，之后再次设为可见会重新创建
bool Close() {
    if (!IsRuntimeAvailable()) return false;

    SetVisible(false);

    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().initRequested = true;
    ActiveState().createRequested = false;
    if (ActiveState().createInFlight) {
        ActiveState().shutdownPending = true;
        return true;
    }
    ReleaseControllerLocked();
    return true;
}

void Shutdown() {
    if (!t_activeState) {
        Shutdown(DefaultInstance);
        std::vector<WebViewId> ids;
        for (const auto& entry : s_instances) ids.push_back(entry.first);
        for (const WebViewId id : ids) {
            Shutdown(id);
        }
        return;
    }
    SetVisible(false);

    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().initRequested = false;
    ActiveState().createRequested = false;
    if (ActiveState().createInFlight) {
        // 创建中的控制器到达后自行释放并销毁窗口，避免父窗口句柄被复用
        ActiveState().shutdownPending = true;
        return;
    }
    ReleaseControllerLocked();
}

bool Navigate(const std::string& url) {
    if (url.empty()) return false;
    if (!IsRuntimeAvailable()) return false;
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().initRequested = true;
    ActiveState().createRequested = true;
    ActiveState().sourceUrl = url;
    ActiveState().sourceHtml.clear();
    if (!ActiveState().webview) {
        ActiveState().pendingUrl = url;
        ActiveState().pendingHtml.clear();
        return true;
    }
    return SUCCEEDED(ActiveState().webview->Navigate(WideFrom(url).c_str()));
}

bool SetHtml(const std::string& html) {
    if (html.empty()) return false;
    if (!IsRuntimeAvailable()) return false;
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().initRequested = true;
    ActiveState().createRequested = true;
    ActiveState().sourceHtml = html;
    ActiveState().sourceUrl.clear();
    if (!ActiveState().webview) {
        ActiveState().pendingHtml = html;
        ActiveState().pendingUrl.clear();
        return true;
    }
    return SUCCEEDED(ActiveState().webview->NavigateToString(WideFrom(html).c_str()));
}

void Reload() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (ActiveState().webview) {
        ActiveState().webview->Reload();
    }
}

bool GoBack() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (!ActiveState().webview || !ActiveState().canGoBack) return false;
    return SUCCEEDED(ActiveState().webview->GoBack());
}

bool GoForward() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (!ActiveState().webview || !ActiveState().canGoForward) return false;
    return SUCCEEDED(ActiveState().webview->GoForward());
}

void SetZoom(float factor) {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (factor < 0.25f) factor = 0.25f;
    if (factor > 4.0f) factor = 4.0f;
    ActiveState().zoom = factor;
    ApplyZoomLocked();
}

void SetVisible(bool visible) {
    const XBase::WebView::WebViewId currentId = ActiveInstance();
    if (visible) {
        CloseOtherInstances(currentId);
    }

    // 显示面板即视为请求懒创建，创建在 Process 的安全点执行
    const bool runtimeAvailable = visible ? IsRuntimeAvailable() : false;
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (ActiveState().visible == visible) return;
    ActiveState().visible = visible;
    if (!visible) {
        ActiveState().panelTextFocused = false;
    }
    if (visible) {
        if (!runtimeAvailable) {
            ActiveState().visible = false;
            return;
        }
        ActiveState().initRequested = true;
        ActiveState().createRequested = true;
        // 打开时丢弃上一轮/预热阶段的旧帧，并立刻强制重新抓帧，
        // 避免先显示 WebView2 尚未按面板尺寸重排前的“老样式”画面
        ActiveState().previewReady = false;
        ActiveState().lastCaptureAt = 0;
        if (!ActiveState().boundsApplied) {
            ApplyBoundsLocked();
        }
    }
    ApplyVisibleLocked();
}

bool IsVisible() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    return ActiveState().visible;
}

void SetBounds(const Rect& bounds) {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (ActiveState().boundsApplied
        && ActiveState().bounds.left == bounds.left
        && ActiveState().bounds.top == bounds.top
        && ActiveState().bounds.right == bounds.right
        && ActiveState().bounds.bottom == bounds.bottom) {
        return;
    }
    ActiveState().bounds = bounds;
    ApplyBoundsLocked();
}

State GetState() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    State state;
    state.initialized = ActiveState().initialized;
    state.visible = ActiveState().visible;
    state.loading = ActiveState().loading;
    state.canGoBack = ActiveState().canGoBack;
    state.canGoForward = ActiveState().canGoForward;
    state.lastError = ActiveState().lastError;
    state.url = ActiveState().url;
    state.title = ActiveState().title;
    return state;
}

void SetStateCallback(StateCallback callback) {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().stateCallback = callback;
}

void SetMessageHandler(MessageHandler handler) {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    ActiveState().messageHandler = std::move(handler);
}

bool MapFolder(const std::string& hostName, const std::string& folderPath) {
    if (hostName.empty() || folderPath.empty()) return false;
    std::lock_guard<std::mutex> lock(ActiveState().mutex);

    bool replaced = false;
    for (auto& entry : ActiveState().virtualHosts) {
        if (entry.first == hostName) {
            entry.second = folderPath;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        ActiveState().virtualHosts.emplace_back(hostName, folderPath);
    }

    if (ActiveState().webview) {
        ApplyVirtualHostsLocked(ActiveState().webview);
    }
    return true;
}

bool PostJson(const std::string& json) {
    if (json.empty()) return false;
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    if (!ActiveState().webview) return false;
    return SUCCEEDED(ActiveState().webview->PostWebMessageAsJson(WideFrom(json).c_str()));
}

bool InjectScript(const std::string& script) {
    if (script.empty()) return false;
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    // 先进持久清单，之后无论控制器重建多少次都会重新注入
    ActiveState().documentScripts.push_back(script);
    if (!ActiveState().webview) {
        return true;
    }
    return SUCCEEDED(ActiveState().webview->AddScriptToExecuteOnDocumentCreated(WideFrom(script).c_str(), nullptr));
}

bool UsesCaptureMode() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    return ActiveState().initialized && ActiveState().captureMode;
}

bool IsTextInputFocused() {
    std::lock_guard<std::mutex> lock(ActiveState().mutex);
    return ActiveState().initialized && ActiveState().panelTextFocused;
}

// 贴图模式下键盘仍由游戏窗口接收，这里把 ImGui 收到的字符和编辑键转进网页。
// 面板显示期间游戏输入已被背景输入模式拦下，不会同时操作游戏角色。
void ForwardCaptureKeyboard() {
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (!ActiveState().captureMode || !ActiveState().visible || !ActiveState().webview) {
            return;
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    const int modifiers = (io.KeyAlt ? 1 : 0) | (io.KeyCtrl ? 2 : 0)
        | (io.KeySuper ? 4 : 0) | (io.KeyShift ? 8 : 0);

    if (io.KeyCtrl) {
        // 浏览器默认的编辑快捷键由可信按键事件触发，不在这里手工改 value
        if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            const char* clipboard = ImGui::GetClipboardText();
            if (clipboard) InsertTextToPage(clipboard);
        } else if (ImGui::IsKeyPressed(ImGuiKey_A, false)) {
            DispatchKeyToPage(65, "a", "KeyA", modifiers, nullptr);
        } else if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            DispatchKeyToPage(67, "c", "KeyC", modifiers, nullptr);
        } else if (ImGui::IsKeyPressed(ImGuiKey_X, false)) {
            DispatchKeyToPage(88, "x", "KeyX", modifiers, nullptr);
        } else if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            DispatchKeyToPage(90, "z", "KeyZ", modifiers, nullptr);
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            DispatchKeyToPage(89, "y", "KeyY", modifiers, nullptr);
        }
        return;
    }
    if (io.KeyAlt) return;

    if (!io.InputQueueCharacters.empty()) {
        std::wstring characters;
        characters.reserve(io.InputQueueCharacters.Size);
        for (const ImWchar character : io.InputQueueCharacters) {
            if (character >= 0x20 && character != 0x7F) {
                characters.push_back(static_cast<wchar_t>(character));
            }
        }
        if (!characters.empty()) {
            InsertTextToPage(XBase::Platform::WideToUtf8(characters));
        }
    }

    struct KeyMapping {
        ImGuiKey key;
        int virtualKey;
        const char* name;
        const char* code;
        bool repeat;
        const char* text;
    };
    static const KeyMapping mappings[] = {
        {ImGuiKey_Backspace, 8, "Backspace", "Backspace", true, nullptr},
        {ImGuiKey_Delete, 46, "Delete", "Delete", true, nullptr},
        {ImGuiKey_Enter, 13, "Enter", "Enter", false, "\r"},
        {ImGuiKey_KeypadEnter, 13, "Enter", "NumpadEnter", false, "\r"},
        {ImGuiKey_Tab, 9, "Tab", "Tab", false, nullptr},
        {ImGuiKey_Escape, 27, "Escape", "Escape", false, nullptr},
        {ImGuiKey_LeftArrow, 37, "ArrowLeft", "ArrowLeft", true, nullptr},
        {ImGuiKey_UpArrow, 38, "ArrowUp", "ArrowUp", true, nullptr},
        {ImGuiKey_RightArrow, 39, "ArrowRight", "ArrowRight", true, nullptr},
        {ImGuiKey_DownArrow, 40, "ArrowDown", "ArrowDown", true, nullptr},
        {ImGuiKey_Home, 36, "Home", "Home", false, nullptr},
        {ImGuiKey_End, 35, "End", "End", false, nullptr},
        {ImGuiKey_PageUp, 33, "PageUp", "PageUp", false, nullptr},
        {ImGuiKey_PageDown, 34, "PageDown", "PageDown", false, nullptr},
    };
    for (const KeyMapping& mapping : mappings) {
        if (ImGui::IsKeyPressed(mapping.key, mapping.repeat)) {
            DispatchKeyToPage(
                mapping.virtualKey, mapping.name, mapping.code, modifiers, mapping.text);
        }
    }
}

// 按纹理真实像素比例等比贴合到面板矩形内（居中），避免把网页画面非等比拉伸
XBase::Rect FitContentRect(const Rect& bounds, float contentWidth, float contentHeight) {
    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    if (width <= 0.0f || height <= 0.0f || contentWidth <= 0.0f || contentHeight <= 0.0f) {
        return bounds;
    }
    const float scale = (std::min)(width / contentWidth, height / contentHeight);
    const float drawWidth = contentWidth * scale;
    const float drawHeight = contentHeight * scale;
    XBase::Rect rect{};
    rect.left = bounds.left + (width - drawWidth) * 0.5f;
    rect.top = bounds.top + (height - drawHeight) * 0.5f;
    rect.right = rect.left + drawWidth;
    rect.bottom = rect.top + drawHeight;
    return rect;
}

void DrawPanel(const Rect& bounds) {
    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    if (width <= 0.0f || height <= 0.0f) return;

    bool hasPreview = false;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        if (ActiveState().texture && ActiveState().previewReady) {
            const XBase::Rect content = FitContentRect(
                bounds,
                static_cast<float>(ActiveState().textureWidth),
                static_cast<float>(ActiveState().textureHeight));
            ImGui::SetCursorScreenPos(ImVec2(content.left, content.top));
            ImGui::Image(
                reinterpret_cast<ImTextureID>(ActiveState().texture),
                ImVec2(content.right - content.left, content.bottom - content.top));
            hasPreview = true;
        }
    }
    if (!hasPreview) {
        // 尚未抓到第一帧（WebView2 冷启动/首帧重排）时，用 ImGui 画居中“等待初始化”占位，
        // 避免先显示旧样式或空洞
        ImGui::SetCursorScreenPos(ImVec2(bounds.left, bounds.top));
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 minimum(bounds.left, bounds.top);
        const ImVec2 maximum(bounds.left + width, bounds.top + height);
        drawList->AddRectFilled(minimum, maximum, IM_COL32(18, 20, 26, 235));
        const char* title = "WebView2 正在初始化…";
        const char* hint = "首次加载需要几秒，请稍候";
        const ImVec2 titleSize = ImGui::CalcTextSize(title);
        const ImVec2 hintSize = ImGui::CalcTextSize(hint);
        const float centerX = (minimum.x + maximum.x) * 0.5f;
        const float centerY = (minimum.y + maximum.y) * 0.5f;
        drawList->AddText(ImVec2(centerX - titleSize.x * 0.5f, centerY - titleSize.y),
            IM_COL32(230, 234, 240, 255), title);
        drawList->AddText(ImVec2(centerX - hintSize.x * 0.5f, centerY + 6.0f),
            IM_COL32(150, 156, 168, 255), hint);
        ImGui::Dummy(ImVec2(width, height));
    }
    ForwardCaptureKeyboard();
}

void ForwardPanelInput(const Rect& bounds, Vec2 mouse, bool mouseDown, float wheelDelta) {
    const float width = bounds.right - bounds.left;
    const float height = bounds.bottom - bounds.top;
    if (width <= 0.0f || height <= 0.0f) return;

    int pageWidth = 0;
    int pageHeight = 0;
    {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        pageWidth = ActiveState().textureWidth;
        pageHeight = ActiveState().textureHeight;
    }
    if (pageWidth <= 0 || pageHeight <= 0) return;

    // 与 DrawPanel 使用同一等比贴合矩形，保证点击/滚轮坐标和画面一致
    const XBase::Rect content = FitContentRect(
        bounds, static_cast<float>(pageWidth), static_cast<float>(pageHeight));
    const float contentWidth = content.right - content.left;
    const float contentHeight = content.bottom - content.top;
    if (contentWidth <= 0.0f || contentHeight <= 0.0f) return;

    const float x = std::clamp(
        (mouse.x - content.left) * pageWidth / contentWidth, 0.0f, pageWidth - 1.0f);
    const float y = std::clamp(
        (mouse.y - content.top) * pageHeight / contentHeight, 0.0f, pageHeight - 1.0f);

    const bool clickEdge = mouseDown && !ActiveState().previousMouseDown;
    const bool releaseEdge = !mouseDown && ActiveState().previousMouseDown;
    ActiveState().previousMouseDown = mouseDown;

    const unsigned long long now = static_cast<unsigned long long>(Platform::MonotonicMilliseconds());
    const bool movedEnough = !ActiveState().forwardedMoveValid
        || std::abs(x - ActiveState().lastForwardedMoveX) >= kInteractionMoveThreshold
        || std::abs(y - ActiveState().lastForwardedMoveY) >= kInteractionMoveThreshold;
    const bool moved = movedEnough && now - ActiveState().lastForwardedMoveAt >= kMoveForwardIntervalMs;
    if (moved) {
        ActiveState().lastForwardedMoveX = x;
        ActiveState().lastForwardedMoveY = y;
        ActiveState().lastForwardedMoveAt = now;
        ActiveState().forwardedMoveValid = true;
        if (ActiveState().devToolsUnavailable) {
            char script[512]{};
            std::snprintf(script, sizeof(script),
                "(function(){var e=document.elementFromPoint(%.1f,%.1f);if(!e)return;"
                "e.dispatchEvent(new MouseEvent('mousemove',{bubbles:true,cancelable:true,clientX:%.1f,clientY:%.1f,view:window}));})()",
                x, y, x, y);
            ExecuteScript(script);
        } else {
            DispatchMouseToPage("mouseMoved", x, y, "none", mouseDown ? 1 : 0, 0);
        }
    }

    if (clickEdge && ActiveState().devToolsUnavailable) {
        char script[512]{};
        std::snprintf(script, sizeof(script),
            "(function(){var e=document.elementFromPoint(%.1f,%.1f);if(!e)return;"
            "var o={bubbles:true,cancelable:true,clientX:%.1f,clientY:%.1f,view:window};"
            "e.focus&&e.focus();"
            "e.dispatchEvent(new MouseEvent('mousedown',o));"
            "e.dispatchEvent(new MouseEvent('mouseup',o));"
            "e.dispatchEvent(new MouseEvent('click',o));})()",
            x, y, x, y);
        ExecuteScript(script);
    }
    if (!ActiveState().devToolsUnavailable) {
        if (clickEdge) {
            DispatchMouseToPage("mousePressed", x, y, "left", 1, 1);
            // 点击可能把焦点移到输入框，立刻重新探测，避免热键误判
            ActiveState().lastFocusPollAt = 0;
        }
        if (releaseEdge) {
            DispatchMouseToPage("mouseReleased", x, y, "left", 0, 1);
        }
    }
    if (wheelDelta != 0.0f) {
        // 直接滚动光标下最近的可滚动祖先：XMenu 的滚动容器是内层 main，
        // 仅靠 window.scrollBy 或 CDP 滚轮事件在部分环境下滚不动
        char script[640]{};
        std::snprintf(script, sizeof(script),
            "(function(){var x=%.1f,y=%.1f,d=%.0f;var e=document.elementFromPoint(x,y);"
            "while(e){var s=getComputedStyle(e);"
            "if((s.overflowY==='auto'||s.overflowY==='scroll')&&e.scrollHeight>e.clientHeight+1){"
            "e.scrollTop+=d;return;}e=e.parentElement;}"
            "window.scrollBy(0,d);})()",
            static_cast<double>(x), static_cast<double>(y),
            static_cast<double>(-wheelDelta * 120.0f));
        ExecuteScript(script);
    }

    if (moved || clickEdge || wheelDelta != 0.0f) {
        std::lock_guard<std::mutex> lock(ActiveState().mutex);
        ActiveState().lastInteractionAt = now;
        if (clickEdge || wheelDelta != 0.0f) {
            ActiveState().lastCaptureAt = 0;
        }
    }
}

bool Close(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return Close();
}

void Shutdown(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    Shutdown();
}

bool Navigate(WebViewId id, const std::string& url) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return Navigate(url);
}

bool SetHtml(WebViewId id, const std::string& html) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return SetHtml(html);
}

void Reload(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    Reload();
}

bool GoBack(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return GoBack();
}

bool GoForward(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return GoForward();
}

void SetZoom(WebViewId id, float factor) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    SetZoom(factor);
}

void SetVisible(WebViewId id, bool visible) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    SetVisible(visible);
}

bool IsVisible(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return IsVisible();
}

void SetBounds(WebViewId id, const Rect& bounds) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    SetBounds(bounds);
}

State GetState(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return {};
    ScopedState scope(state, id);
    return GetState();
}

void SetStateCallback(WebViewId id, StateCallback callback) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    SetStateCallback(callback);
}

void SetMessageHandler(WebViewId id, MessageHandler handler) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    SetMessageHandler(std::move(handler));
}

bool PostJson(WebViewId id, const std::string& json) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return PostJson(json);
}

bool InjectScript(WebViewId id, const std::string& script) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return InjectScript(script);
}

bool MapFolder(WebViewId id, const std::string& hostName, const std::string& folderPath) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return MapFolder(hostName, folderPath);
}

bool UsesCaptureMode(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return UsesCaptureMode();
}

bool IsTextInputFocused(WebViewId id) {
    WebViewState* state = FindState(id);
    if (!state) return false;
    ScopedState scope(state, id);
    return IsTextInputFocused();
}

void DrawPanel(WebViewId id, const Rect& bounds) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    DrawPanel(bounds);
}

void ForwardPanelInput(WebViewId id, const Rect& bounds, Vec2 mouse, bool mouseDown, float wheelDelta) {
    WebViewState* state = FindState(id);
    if (!state) return;
    ScopedState scope(state, id);
    ForwardPanelInput(bounds, mouse, mouseDown, wheelDelta);
}

} // namespace XBase::WebView
