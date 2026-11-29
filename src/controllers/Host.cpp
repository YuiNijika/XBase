#include <XBase/Host.h>
#include <XBase/Hooks.h>
#include <XBase/Log.h>
#include <XBase/Theme.h>

#include "RuntimeGuard.h"
#include "plugin.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace XBase::Host {

// 在游戏的脚本事件里发出，避免在渲染回调内调用游戏 HUD
void FlushPendingMessage();

namespace {

struct HostState {
    Callbacks callbacks;
    unsigned int activeCallbacks = 0;
    bool installed = false;
    bool acceptingCallbacks = false;
    bool gameInitSubscribed = false;
    bool processSubscribed = false;
    Hooks::DrawCallbackId notificationDrawCallback{};
};

HostState s_state;
std::mutex s_stateMutex;
std::condition_variable s_callbacksIdle;
std::mutex s_eventMutex;
std::mutex s_lifecycleMutex;
std::mutex s_messageMutex;
std::deque<std::string> s_pendingMessages;
std::atomic<bool> s_notificationRendererAvailable{false};

struct ActiveNotification {
    std::string text;
    float elapsed = 0.0f;
    float duration = 4.5f;
};

std::vector<ActiveNotification> s_activeNotifications;

constexpr std::size_t kMaxPendingMessages = 16;
constexpr std::size_t kMaxActiveNotifications = 5;
constexpr float kNotificationFadeIn = 0.15f;
constexpr float kNotificationFadeOut = 0.45f;

void DispatchProcess();

void DrawNotifications();

class CallbackLease {
public:
    explicit CallbackLease(Callback callback) : callback_(callback) {}

    CallbackLease(const CallbackLease&) = delete;
    CallbackLease& operator=(const CallbackLease&) = delete;

    ~CallbackLease() {
        if (!callback_) return;
        {
            std::lock_guard<std::mutex> lock(s_stateMutex);
            --s_state.activeCallbacks;
        }
        s_callbacksIdle.notify_all();
    }

    explicit operator bool() const { return callback_ != nullptr; }
    void Invoke() const { callback_(); }

private:
    Callback callback_ = nullptr;
};

CallbackLease AcquireCallback(Callback Callbacks::* member) {
    std::lock_guard<std::mutex> lock(s_stateMutex);
    if (!s_state.acceptingCallbacks) return CallbackLease(nullptr);

    const Callback callback = s_state.callbacks.*member;
    if (!callback) return CallbackLease(nullptr);
    ++s_state.activeCallbacks;
    return CallbackLease(callback);
}

void Invoke(Callback Callbacks::* member) {
    CallbackLease lease = AcquireCallback(member);
    if (lease) lease.Invoke();
}

void SubscribeProcess() {
    std::lock_guard<std::mutex> eventLock(s_eventMutex);
    {
        std::lock_guard<std::mutex> stateLock(s_stateMutex);
        if (!s_state.acceptingCallbacks || s_state.processSubscribed) return;
        s_state.processSubscribed = true;
    }

#if defined(XBASE_BACKEND_III)
    plugin::Events::gameProcessEvent += DispatchProcess;
#else
    plugin::Events::processScriptsEvent += DispatchProcess;
#endif
}

void DispatchGameInit() {
    Invoke(&Callbacks::onGameInit);
    SubscribeProcess();
}

void DispatchProcess() {
    FlushPendingMessage();
    Invoke(&Callbacks::onProcess);
}

void SubscribeGameInit() {
    std::lock_guard<std::mutex> eventLock(s_eventMutex);
    {
        std::lock_guard<std::mutex> stateLock(s_stateMutex);
        if (!s_state.acceptingCallbacks || s_state.gameInitSubscribed) return;
        s_state.gameInitSubscribed = true;
    }
    plugin::Events::initGameEvent.after += DispatchGameInit;
}

void UnsubscribeGameInit() {
    std::lock_guard<std::mutex> eventLock(s_eventMutex);
    bool subscribed = false;
    {
        std::lock_guard<std::mutex> stateLock(s_stateMutex);
        subscribed = s_state.gameInitSubscribed;
        s_state.gameInitSubscribed = false;
    }
    if (subscribed) plugin::Events::initGameEvent.after -= DispatchGameInit;
}

void UnsubscribeProcess() {
    std::lock_guard<std::mutex> eventLock(s_eventMutex);
    bool subscribed = false;
    {
        std::lock_guard<std::mutex> stateLock(s_stateMutex);
        subscribed = s_state.processSubscribed;
        s_state.processSubscribed = false;
    }
    if (!subscribed) return;

#if defined(XBASE_BACKEND_III)
    plugin::Events::gameProcessEvent -= DispatchProcess;
#else
    plugin::Events::processScriptsEvent -= DispatchProcess;
#endif
}

void AppendNotificationsLocked() {
    while (!s_pendingMessages.empty()) {
        ActiveNotification notification;
        notification.text = std::move(s_pendingMessages.front());
        s_pendingMessages.pop_front();

        if (s_activeNotifications.size() >= kMaxActiveNotifications) {
            s_activeNotifications.erase(s_activeNotifications.begin());
        }
        s_activeNotifications.push_back(std::move(notification));
    }
}

ImU32 AccentColor(const Theme::ColorSet& colors, float alpha) {
    const int red = static_cast<int>(std::clamp(colors.primary.r, 0.0f, 1.0f) * 255.0f);
    const int green = static_cast<int>(std::clamp(colors.primary.g, 0.0f, 1.0f) * 255.0f);
    const int blue = static_cast<int>(std::clamp(colors.primary.b, 0.0f, 1.0f) * 255.0f);
    const int opacity = static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
    return IM_COL32(red, green, blue, opacity);
}

// 通知只绘制在 ImGui 画布上，绝不调用游戏 HUD/字体接口。
// VC 的 CHud::SetHelpMessage 无法处理中文，会在字体宽度计算里死循环。
void DrawNotifications() {
    if (!s_notificationRendererAvailable.load(std::memory_order_acquire)) return;
    if (!ImGui::GetCurrentContext()) return;

    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;
    if (display.x < 64.0f || display.y < 64.0f) {
        return;
    }

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    if (!drawList || !font) return;

    const Theme::ColorSet colors = Theme::GetColors();
    const float fontSize = ImGui::GetFontSize();
    const float paddingX = 12.0f;
    const float paddingY = 9.0f;
    const float margin = 18.0f;
    const float gap = 8.0f;
    const float maxWidth = std::max(160.0f, std::min(460.0f, display.x - margin * 2.0f));
    const float wrapWidth = std::max(80.0f, maxWidth - paddingX * 2.0f);
    const float deltaTime = std::clamp(io.DeltaTime, 0.0f, 0.1f);

    std::lock_guard<std::mutex> lock(s_messageMutex);
    AppendNotificationsLocked();

    for (auto it = s_activeNotifications.begin(); it != s_activeNotifications.end();) {
        it->elapsed += deltaTime;
        if (it->elapsed >= it->duration) {
            it = s_activeNotifications.erase(it);
        } else {
            ++it;
        }
    }

    if (s_activeNotifications.empty()) {
        Hooks::SetNotificationRenderActive(false);
        return;
    }

    float positionY = margin;
    for (auto it = s_activeNotifications.rbegin(); it != s_activeNotifications.rend(); ++it) {
        const float remaining = std::max(0.0f, it->duration - it->elapsed);
        float alpha = 1.0f;
        if (it->elapsed < kNotificationFadeIn) {
            alpha = it->elapsed / kNotificationFadeIn;
        }
        if (remaining < kNotificationFadeOut) {
            alpha = std::min(alpha, remaining / kNotificationFadeOut);
        }
        alpha = std::clamp(alpha, 0.0f, 1.0f);

        const ImVec2 textSize = font->CalcTextSizeA(
            fontSize, FLT_MAX, wrapWidth, it->text.c_str(), nullptr, nullptr);
        const float boxWidth = std::min(maxWidth, std::max(textSize.x + paddingX * 2.0f, 180.0f));
        const float boxHeight = textSize.y + paddingY * 2.0f;
        const float positionX = std::max(margin, display.x - boxWidth - margin);
        const ImVec2 boxMin(positionX, positionY);
        const ImVec2 boxMax(positionX + boxWidth, positionY + boxHeight);

        const int backgroundAlpha = static_cast<int>(alpha * 235.0f);
        const int textAlpha = static_cast<int>(alpha * 245.0f);
        const ImU32 accent = AccentColor(colors, alpha);

        drawList->AddRectFilled(boxMin, boxMax, IM_COL32(16, 18, 24, backgroundAlpha), 7.0f);
        drawList->AddRect(boxMin, boxMax, AccentColor(colors, alpha * 0.75f), 7.0f, 0, 1.0f);
        drawList->AddRectFilled(
            boxMin, ImVec2(boxMin.x + 3.0f, boxMax.y), accent, 7.0f);
        drawList->AddText(
            font,
            fontSize,
            ImVec2(boxMin.x + paddingX, boxMin.y + paddingY),
            IM_COL32(238, 241, 248, textAlpha),
            it->text.c_str(),
            nullptr,
            wrapWidth);

        const float progress = std::clamp(remaining / it->duration, 0.0f, 1.0f);
        if (progress > 0.0f) {
            drawList->AddRectFilled(
                ImVec2(boxMin.x, boxMax.y - 2.0f),
                ImVec2(boxMin.x + boxWidth * progress, boxMax.y),
                accent,
                0.0f);
        }

        positionY += boxHeight + gap;
    }

    Hooks::SetNotificationRenderActive(true);
}

} // namespace

bool Install(const Callbacks& callbacks) {
    if (!callbacks.onGameInit || !callbacks.onProcess) return false;
    std::lock_guard<std::mutex> lifecycleLock(s_lifecycleMutex);

    bool subscribe = false;
    {
        std::lock_guard<std::mutex> lock(s_stateMutex);
        s_state.callbacks = callbacks;
        s_state.acceptingCallbacks = true;
        if (!s_state.installed) {
            s_state.installed = true;
            subscribe = true;
        }
    }

    if (subscribe) SubscribeGameInit();
    Hooks::DrawCallbackId notificationDrawCallback{};
    {
        std::lock_guard<std::mutex> lock(s_stateMutex);
        if (!s_state.notificationDrawCallback) {
            s_state.notificationDrawCallback = Hooks::RegisterDrawCallback(DrawNotifications);
        }
        notificationDrawCallback = s_state.notificationDrawCallback;
    }
    s_notificationRendererAvailable.store(
        static_cast<bool>(notificationDrawCallback), std::memory_order_release);
    if (!notificationDrawCallback) {
        Log::Warn("Host: 通知渲染回调不可用，提示消息只会保留在日志和队列中");
    }
    Detail::RuntimeGuard::Init();
    return true;
}

void Shutdown() {
    std::lock_guard<std::mutex> lifecycleLock(s_lifecycleMutex);
    bool unsubscribeGameInit = false;
    {
        std::lock_guard<std::mutex> lock(s_stateMutex);
        s_state.acceptingCallbacks = false;
        unsubscribeGameInit = s_state.installed;
        s_state.installed = false;
    }

    if (unsubscribeGameInit) UnsubscribeGameInit();
    UnsubscribeProcess();

    Hooks::DrawCallbackId notificationDrawCallback{};
    {
        std::lock_guard<std::mutex> lock(s_stateMutex);
        notificationDrawCallback = s_state.notificationDrawCallback;
        s_state.notificationDrawCallback = {};
    }
    if (notificationDrawCallback) Hooks::UnregisterDrawCallback(notificationDrawCallback);
    s_notificationRendererAvailable.store(false, std::memory_order_release);
    Hooks::SetNotificationRenderActive(false);

    {
        std::lock_guard<std::mutex> lock(s_messageMutex);
        s_pendingMessages.clear();
        s_activeNotifications.clear();
    }

    std::unique_lock<std::mutex> lock(s_stateMutex);
    s_callbacksIdle.wait(lock, [] {
        return s_state.activeCallbacks == 0;
    });
    s_state.callbacks = {};
    Detail::RuntimeGuard::Shutdown();
}

bool IsInstalled() {
    std::lock_guard<std::mutex> lock(s_stateMutex);
    return s_state.installed;
}

bool QueueMessage(const char* message) {
    if (!message || !message[0]) return false;

    {
        std::lock_guard<std::mutex> lock(s_messageMutex);
        if (!s_pendingMessages.empty() && s_pendingMessages.back() == message) {
            if (s_notificationRendererAvailable.load(std::memory_order_acquire)) {
                Hooks::SetNotificationRenderActive(true);
            }
            return true;
        }
        if (s_pendingMessages.size() >= kMaxPendingMessages) {
            s_pendingMessages.pop_front();
        }
        s_pendingMessages.emplace_back(message);
    }

    if (s_notificationRendererAvailable.load(std::memory_order_acquire)) {
        Hooks::SetNotificationRenderActive(true);
    }
    return true;
}

// 保留旧接口供宿主调用。提示现在由渲染回调直接消费，不再经过游戏脚本事件。
void FlushPendingMessage() {
    {
        std::lock_guard<std::mutex> lock(s_messageMutex);
        if (s_pendingMessages.empty() && s_activeNotifications.empty()) return;
    }
    if (s_notificationRendererAvailable.load(std::memory_order_acquire)) {
        Hooks::SetNotificationRenderActive(true);
    }
}

bool ShowMessage(const char* message) {
    if (!message || !message[0]) return false;
    // 任意调用线程都安全：这里只入队，由渲染回调在 ImGui 帧内绘制。
    return QueueMessage(message);
}

} // namespace XBase::Host
