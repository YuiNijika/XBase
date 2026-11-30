#pragma once

#include <XBase/VI.h>

#include "vi/Profile.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <type_traits>
#include <utility>

namespace XBase::Detail::VI {

class CallContext {
public:
    static constexpr std::size_t MaxSlots = 32;

    CallContext() { Reset(); }
    void Reset();

    template <typename T>
    void Push(T value) {
        using Type = std::decay_t<T>;
        static_assert(sizeof(Type) <= 16, "Native argument exceeds 16 bytes");
        constexpr std::size_t slots = (sizeof(Type) + 7) / 8;
        if (static_cast<std::size_t>(count_) + slots > MaxSlots) return;
        if constexpr (std::is_same_v<Type, bool>) {
            slots_[count_++] = value ? 1 : 0;
        } else if constexpr (slots == 1) {
            std::uint64_t slot = 0;
            std::memcpy(&slot, &value, sizeof(value));
            slots_[count_++] = slot;
        } else {
            std::memset(&slots_[count_], 0, slots * sizeof(std::uint64_t));
            std::memcpy(&slots_[count_], &value, sizeof(value));
            count_ += static_cast<std::int32_t>(slots);
        }
    }

    template <typename T>
    [[nodiscard]] T Result() const {
        if constexpr (std::is_same_v<T, bool>) {
            return *static_cast<const std::uint8_t*>(returnValue_) != 0;
        }
        T value{};
        std::memcpy(&value, returnValue_, sizeof(value));
        return value;
    }

    [[nodiscard]] std::uint64_t* Arguments() { return slots_; }
    [[nodiscard]] const std::uint64_t* Arguments() const { return slots_; }
    [[nodiscard]] void* ReturnValue() { return returnValue_; }
    [[nodiscard]] const void* ReturnValue() const { return returnValue_; }
    [[nodiscard]] std::int32_t Count() const { return count_; }

private:
    // GTA VI / RDR2 的 scrNativeCallContext 布局（与 GTA V 相反）：
    //   +0x00 参数数据指针
    //   +0x08 返回值指针
    //   +0x10 参数个数
    //   +0x14 数据个数
    // handler 会直接读取 [rcx+0x10] 判断参数个数，并从 [rcx] 取参数缓冲区；
    // 布局一旦错位，handler 会把参数个数当成指针解引用并立即崩溃。
    void* arguments_ = nullptr;
    void* returnValue_ = nullptr;
    std::int32_t count_ = 0;
    std::uint32_t reserved_ = 0;
    alignas(16) std::uint64_t slots_[MaxSlots]{};
    alignas(16) std::uint64_t returnSlots_[4]{};
};

using Handler = void (*)(CallContext*);

// 在 SEH 保护下调用 handler；handler 崩溃时隔离该 hash 并返回 false。
bool CallHandler(std::uint64_t hash, Handler handler, CallContext* context) noexcept;

bool Initialize(bool allowUnknownProfile);
bool Shutdown();
[[nodiscard]] bool Ready();
// 游戏主映像（例如 victory-image-*.dll）可能晚于注入加载；启动期先等它就绪
// 再探测，避免在 exe 主模块上误判版本后必须手动重新初始化。
[[nodiscard]] bool GameImageReady();
[[nodiscard]] bool HookInstalled();
[[nodiscard]] std::uintptr_t ImageBase();
[[nodiscard]] std::size_t HandlerCount();
[[nodiscard]] const GameProfile* Profile();
[[nodiscard]] XBase::VI::RuntimeState State();
[[nodiscard]] const char* Status();
[[nodiscard]] const char* LastError();

// 探测当前脚本线程是否持有世界时钟对象。
// PAUSE_CLOCK 在时钟对象为空时会解引用空指针，调用前必须先通过此检查。
// 只能在游戏脚本线程（hooked_update_all 排队的动作）内使用。
bool WorldClockReady() noexcept;

Handler Find(std::uint64_t hash);

// 从所有已注册脚本线程中定位世界时钟对象；当前线程 TLS 不可用时仍可工作。
// 返回 nullptr 表示游戏尚未建立世界时钟（主菜单、加载、任务转场）。
void* WorldClockObject() noexcept;

// 直接同步世界时钟暂停状态：写入全局暂停标记与时钟对象暂停位。
// 不依赖当前脚本线程 TLS，因此不会触发 PAUSE_CLOCK 的空指针路径。
bool SetWorldClockPaused(bool paused) noexcept;

bool Queue(std::function<void()> callback);
bool FlushActions(std::uint32_t timeoutMs);

template <typename Return, typename... Args>
Return Invoke(std::uint64_t hash, Args&&... args) noexcept {
    thread_local CallContext context;
    context.Reset();
    (context.Push(std::forward<Args>(args)), ...);
    Handler handler = Find(hash);
    if (!handler) {
        if constexpr (std::is_void_v<Return>) {
            return;
        } else {
            return Return{};
        }
    }
    if (!CallHandler(hash, handler, &context)) {
        if constexpr (std::is_void_v<Return>) {
            return;
        } else {
            return Return{};
        }
    }
    if constexpr (std::is_void_v<Return>) {
        return;
    } else {
        return context.Result<Return>();
    }
}

// 与 Invoke 相同，但返回 handler 是否真实执行成功。用于无法通过返回值判断
// 结果、又需要知道是否被隔离/缺失的 void Native。
template <typename... Args>
bool InvokeChecked(std::uint64_t hash, Args&&... args) noexcept {
    thread_local CallContext context;
    context.Reset();
    (context.Push(std::forward<Args>(args)), ...);
    Handler handler = Find(hash);
    if (!handler) return false;
    return CallHandler(hash, handler, &context);
}

} // namespace XBase::Detail::VI
