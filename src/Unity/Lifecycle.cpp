#include "../../include/SxIL2CPP/Unity/Lifecycle.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Event.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Core/UnityDispatcher.hpp"
#include "../../include/SxIL2CPP/Hooking/VTableHook.hpp"
#include "../../include/SxIL2CPP/Platform/Platform.hpp"
#include "../../include/SxIL2CPP/System/Delegate.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Sx::Unity::Lifecycle {

namespace {

constexpr std::string_view kLogTag = "UnityLifecycle";

// Matches UnityEngine.SceneManagement.Scene value-type ABI (single int32_t m_Handle).
struct UnitySceneValue {
    int32_t handle = 0;
};
static_assert(sizeof(UnitySceneValue) == sizeof(int32_t), "UnitySceneValue must match Unity Scene ABI");

struct SubscriberEntry {
    uint64_t             id       = 0u;
    Detail::CallbackSlot slot     = Detail::CallbackSlot::Frame;
    void*                invoke   = nullptr;
    void*                userData = nullptr;
    Detail::DestroyFn    destroy  = nullptr;
    std::atomic<bool>    active{true};

    ~SubscriberEntry() noexcept {
        if (destroy && userData) {
            destroy(userData);
        }
    }
};

struct PlayerLoopInjection {
    bool                        attached = false;
    Sx::System::ManagedCallback callback{};
    std::string                 phaseName;
    std::string                 altPhaseName;
};

struct PlayerLoopLayout {
    Sx::Class  playerLoopCls{};
    Sx::Class  systemCls{};
    Sx::Class  updateFnCls{};
    Sx::Method getCurrent{};
    Sx::Method setLoop{};
    size_t     elemSize       = 0u;
    size_t     typeOff        = RuntimeLayout::kInvalidOffset;
    size_t     subSystemsOff  = RuntimeLayout::kInvalidOffset;
    size_t     updateDelOff   = RuntimeLayout::kInvalidOffset;
    size_t     updateFnOff    = RuntimeLayout::kInvalidOffset;
    size_t     loopCondOff    = RuntimeLayout::kInvalidOffset;
    bool       valid          = false;
};

struct LifecycleState {
    // Lock hierarchy:
    //   attachMutex serializes Start() / Stop() / lazy attach mutations.
    //   subMutex ONLY guards subscribers[] (never held across callbacks or IL2CPP calls).
    std::mutex                                    attachMutex;
    std::mutex                                    subMutex;
    std::vector<std::shared_ptr<SubscriberEntry>> subscribers;
    std::atomic<uint64_t>                         nextTokenId{1u};

    std::atomic<bool>        running{false};
    std::atomic<uint8_t>     mode{static_cast<uint8_t>(AttachMode::Detached)};
    std::atomic<uint32_t>    dispatchBudget{64u};
    std::atomic<bool>        shutdownHookRegistered{false};

    // Cached UnityEngine.Time & Scene helpers (reset on Stop())
    std::atomic<const MethodInfo*> timeDeltaMethod{nullptr};
    std::atomic<const MethodInfo*> timeFixedDeltaMethod{nullptr};
    std::atomic<const MethodInfo*> sceneGetNameMethod{nullptr};
    std::atomic<const MethodInfo*> sceneGetNameInternalMethod{nullptr};

    // Tier 1A: Zero-HW-slot VTableHooks
    Sx::Hook::VTableHook executeTasksHook{};
    Sx::Hook::VTableHook sceneLoadedHook{};
    Sx::Hook::VTableHook sceneUnloadedHook{};

    // Original function pointers populated BEFORE VTableHook::Install and never nulled
    // during Stop() so in-flight main-thread calls always forward cleanly to the engine.
    std::atomic<void*> origExecuteTasks{nullptr};
    std::atomic<void*> origSceneLoaded{nullptr};
    std::atomic<void*> origSceneUnloaded{nullptr};

    // Tier 1B (LAZY ONLY): PlayerLoop injections for FixedUpdate / LateUpdate
    PlayerLoopInjection fixedUpdateLoop{};
    PlayerLoopInjection lateUpdateLoop{};

    // Tier 1C / OnBeforeRender: Application.onBeforeRender event subscription
    Sx::System::EventSubscription beforeRenderSub{};
    Sx::System::ManagedCallback   beforeRenderFallbackCb{};
    Sx::Method                    beforeRenderRemoveMethod{};
    bool                          beforeRenderIsPrimary = false;
};

LifecycleState& State() noexcept {
    static LifecycleState st;
    return st;
}

template <typename FnPtr>
[[nodiscard]] void* FnToVoid(FnPtr fn) noexcept {
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(fn));
}

template <typename FnPtr>
[[nodiscard]] FnPtr VoidToFn(void* p) noexcept {
    void* signedPtr = SX_SIGN_PAC_FN(p);
    return reinterpret_cast<FnPtr>(reinterpret_cast<uintptr_t>(signedPtr));
}

Sx::Class FindUnityClass(std::string_view ns, std::string_view name) {
    if (!Sx::IsInitialized()) return {};
    if (const Sx::Image core = Sx::Image::UnityCore(); core.Valid()) {
        if (const Sx::Class cls = core.GetClass(ns, name); cls.Valid()) {
            return cls;
        }
    }
    for (const Sx::Image& img : Sx::Image::All()) {
        if (const Sx::Class cls = img.GetClass(ns, name); cls.Valid()) {
            return cls;
        }
    }
    return {};
}

bool HasActiveSubscribers(Detail::CallbackSlot slot) noexcept {
    auto& st = State();
    std::lock_guard<std::mutex> lock(st.subMutex);
    for (const auto& entry : st.subscribers) {
        if (entry && entry->slot == slot && entry->active.load(std::memory_order_acquire)) {
            return true;
        }
    }
    return false;
}

std::vector<std::shared_ptr<SubscriberEntry>> SnapshotSubscribers(Detail::CallbackSlot slot) {
    auto& st = State();
    std::vector<std::shared_ptr<SubscriberEntry>> snapshot;
    std::lock_guard<std::mutex> lock(st.subMutex);
    snapshot.reserve(st.subscribers.size());
    for (const auto& entry : st.subscribers) {
        if (entry && entry->slot == slot && entry->active.load(std::memory_order_acquire)) {
            snapshot.push_back(entry);
        }
    }
    return snapshot;
}

float QueryTimeMethod(const MethodInfo* mi) noexcept {
    if (!mi || !Sx::IsInitialized()) return 0.0f;
    SX_TRY {
        return Sx::Method(mi).Invoke<float>();
    } SX_CATCH_ALL {
        return 0.0f;
    }
}

float QueryDeltaTime() noexcept {
    return QueryTimeMethod(State().timeDeltaMethod.load(std::memory_order_acquire));
}

float QueryFixedDeltaTime() noexcept {
    const float fdt = QueryTimeMethod(State().timeFixedDeltaMethod.load(std::memory_order_acquire));
    return fdt != 0.0f ? fdt : QueryDeltaTime();
}

std::string ResolveSceneName(UnitySceneValue scene) noexcept {
    if (!Sx::IsInitialized()) return {};
    auto& st = State();
    SX_TRY {
        if (const MethodInfo* getName = st.sceneGetNameMethod.load(std::memory_order_acquire)) {
            Il2CppString* s = Sx::Method(getName).Invoke<Il2CppString*>(&scene);
            if (s) {
                return Sx::System::String(s).ToUtf8();
            }
        }
        if (const MethodInfo* getNameInt = st.sceneGetNameInternalMethod.load(std::memory_order_acquire)) {
            Il2CppString* s = Sx::Method(getNameInt).Invoke<Il2CppString*>(scene.handle);
            if (s) {
                return Sx::System::String(s).ToUtf8();
            }
        }
    } SX_CATCH_ALL {
    }
    return {};
}

void DispatchFrameSlot(Detail::CallbackSlot slot, float deltaTime) noexcept {
    auto& st = State();
    if (!st.running.load(std::memory_order_acquire)) {
        return;
    }

    std::vector<std::shared_ptr<SubscriberEntry>> snapshot;
    SX_TRY {
        snapshot = SnapshotSubscribers(slot);
    } SX_CATCH_ALL {
        return;
    }

    for (const auto& entry : snapshot) {
        if (!st.running.load(std::memory_order_acquire)) {
            break;
        }
        if (!entry->active.load(std::memory_order_acquire)) {
            continue;
        }
        auto fn = VoidToFn<FrameCallback>(entry->invoke);
        if (!fn) continue;
        SX_TRY {
            fn(deltaTime, entry->userData);
        } SX_CATCH_ALL {
            SX_LOG_ERROR(kLogTag, "Unhandled exception inside Unity::Lifecycle frame callback.");
        }
    }
}

void DispatchSceneLoaded(std::string_view sceneName, int loadMode) noexcept {
    auto& st = State();
    if (!st.running.load(std::memory_order_acquire)) {
        return;
    }

    std::vector<std::shared_ptr<SubscriberEntry>> snapshot;
    SX_TRY {
        snapshot = SnapshotSubscribers(Detail::CallbackSlot::SceneLoaded);
    } SX_CATCH_ALL {
        return;
    }

    for (const auto& entry : snapshot) {
        if (!st.running.load(std::memory_order_acquire)) {
            break;
        }
        if (!entry->active.load(std::memory_order_acquire)) {
            continue;
        }
        auto fn = VoidToFn<SceneLoadedCallback>(entry->invoke);
        if (!fn) continue;
        SX_TRY {
            fn(sceneName, loadMode, entry->userData);
        } SX_CATCH_ALL {
            SX_LOG_ERROR(kLogTag, "Unhandled exception inside Unity::Lifecycle OnSceneLoaded callback.");
        }
    }
}

void DispatchSceneUnloaded(std::string_view sceneName) noexcept {
    auto& st = State();
    if (!st.running.load(std::memory_order_acquire)) {
        return;
    }

    std::vector<std::shared_ptr<SubscriberEntry>> snapshot;
    SX_TRY {
        snapshot = SnapshotSubscribers(Detail::CallbackSlot::SceneUnloaded);
    } SX_CATCH_ALL {
        return;
    }

    for (const auto& entry : snapshot) {
        if (!st.running.load(std::memory_order_acquire)) {
            break;
        }
        if (!entry->active.load(std::memory_order_acquire)) {
            continue;
        }
        auto fn = VoidToFn<SceneUnloadedCallback>(entry->invoke);
        if (!fn) continue;
        SX_TRY {
            fn(sceneName, entry->userData);
        } SX_CATCH_ALL {
            SX_LOG_ERROR(kLogTag, "Unhandled exception inside Unity::Lifecycle OnSceneUnloaded callback.");
        }
    }
}

void RunFrameTick(float deltaTime) noexcept {
    auto& st = State();
    if (!st.running.load(std::memory_order_acquire)) {
        return;
    }

    // Auto-record the Unity main thread and drain queued Dispatcher tasks within budget.
    Sx::Dispatcher::AttachMainThread();
    const uint32_t budget = st.dispatchBudget.load(std::memory_order_relaxed);
    (void)Sx::Dispatcher::Tick(budget);

    if (!st.running.load(std::memory_order_acquire)) {
        return;
    }

    DispatchFrameSlot(Detail::CallbackSlot::Frame, deltaTime);
}

void OnEngineFrameTick() noexcept {
    if (!State().running.load(std::memory_order_acquire)) {
        return;
    }
    RunFrameTick(QueryDeltaTime());
}

void OnBeforeRenderEventFired() noexcept {
    auto& st = State();
    if (!st.running.load(std::memory_order_acquire)) {
        return;
    }
    const float dt = QueryDeltaTime();
    if (st.beforeRenderIsPrimary &&
        static_cast<AttachMode>(st.mode.load(std::memory_order_acquire)) == AttachMode::BeforeRenderEvent) {
        RunFrameTick(dt);
    }
    DispatchFrameSlot(Detail::CallbackSlot::BeforeRender, dt);
}

// -----------------------------------------------------------------------------
// Tier 1A Detours: UnitySynchronizationContext.ExecuteTasks() & SceneManager
// -----------------------------------------------------------------------------
void DetourExecuteTasksModern(const MethodInfo* method) noexcept {
    auto orig = VoidToFn<void (*)(const MethodInfo*)>(
        State().origExecuteTasks.load(std::memory_order_acquire));
    if (orig) {
        orig(method);
    }
    OnEngineFrameTick();
}

void DetourExecuteTasksDummyThis(void* dummyThis, const MethodInfo* method) noexcept {
    auto orig = VoidToFn<void (*)(void*, const MethodInfo*)>(
        State().origExecuteTasks.load(std::memory_order_acquire));
    if (orig) {
        orig(dummyThis, method);
    }
    OnEngineFrameTick();
}

void DetourSceneLoadedModern(UnitySceneValue scene, int32_t loadMode, const MethodInfo* method) noexcept {
    auto orig = VoidToFn<void (*)(UnitySceneValue, int32_t, const MethodInfo*)>(
        State().origSceneLoaded.load(std::memory_order_acquire));
    if (orig) {
        orig(scene, loadMode, method);
    }
    if (State().running.load(std::memory_order_acquire) &&
        HasActiveSubscribers(Detail::CallbackSlot::SceneLoaded)) {
        const std::string name = ResolveSceneName(scene);
        DispatchSceneLoaded(name, static_cast<int>(loadMode));
    }
}

void DetourSceneLoadedDummyThis(void* dummyThis,
                                UnitySceneValue scene,
                                int32_t loadMode,
                                const MethodInfo* method) noexcept {
    auto orig = VoidToFn<void (*)(void*, UnitySceneValue, int32_t, const MethodInfo*)>(
        State().origSceneLoaded.load(std::memory_order_acquire));
    if (orig) {
        orig(dummyThis, scene, loadMode, method);
    }
    if (State().running.load(std::memory_order_acquire) &&
        HasActiveSubscribers(Detail::CallbackSlot::SceneLoaded)) {
        const std::string name = ResolveSceneName(scene);
        DispatchSceneLoaded(name, static_cast<int>(loadMode));
    }
}

void DetourSceneUnloadedModern(UnitySceneValue scene, const MethodInfo* method) noexcept {
    std::string name;
    const bool notify = State().running.load(std::memory_order_acquire) &&
                        HasActiveSubscribers(Detail::CallbackSlot::SceneUnloaded);
    if (notify) {
        name = ResolveSceneName(scene);
    }

    auto orig = VoidToFn<void (*)(UnitySceneValue, const MethodInfo*)>(
        State().origSceneUnloaded.load(std::memory_order_acquire));
    if (orig) {
        orig(scene, method);
    }

    if (notify) {
        DispatchSceneUnloaded(name);
    }
}

void DetourSceneUnloadedDummyThis(void* dummyThis, UnitySceneValue scene, const MethodInfo* method) noexcept {
    std::string name;
    const bool notify = State().running.load(std::memory_order_acquire) &&
                        HasActiveSubscribers(Detail::CallbackSlot::SceneUnloaded);
    if (notify) {
        name = ResolveSceneName(scene);
    }

    auto orig = VoidToFn<void (*)(void*, UnitySceneValue, const MethodInfo*)>(
        State().origSceneUnloaded.load(std::memory_order_acquire));
    if (orig) {
        orig(dummyThis, scene, method);
    }

    if (notify) {
        DispatchSceneUnloaded(name);
    }
}

// -----------------------------------------------------------------------------
// Engine Binding & Tier 1A / 1B / 1C Attachment Helpers (called under attachMutex)
// -----------------------------------------------------------------------------
void CacheTimeAndSceneHelpersLocked() noexcept {
    auto& st = State();
    st.timeDeltaMethod.store(nullptr, std::memory_order_release);
    st.timeFixedDeltaMethod.store(nullptr, std::memory_order_release);
    st.sceneGetNameMethod.store(nullptr, std::memory_order_release);
    st.sceneGetNameInternalMethod.store(nullptr, std::memory_order_release);

    if (!Sx::IsInitialized()) return;

    if (const Sx::Class timeCls = FindUnityClass("UnityEngine", "Time"); timeCls.Valid()) {
        if (const Sx::Method m = timeCls.Method("get_deltaTime", 0); m.Valid()) {
            st.timeDeltaMethod.store(m.Raw(), std::memory_order_release);
        }
        if (const Sx::Method m = timeCls.Method("get_fixedDeltaTime", 0); m.Valid()) {
            st.timeFixedDeltaMethod.store(m.Raw(), std::memory_order_release);
        }
    }

    if (const Sx::Class sceneCls = FindUnityClass("UnityEngine.SceneManagement", "Scene"); sceneCls.Valid()) {
        if (const Sx::Method m = sceneCls.Method("get_name", 0); m.Valid()) {
            st.sceneGetNameMethod.store(m.Raw(), std::memory_order_release);
        }
        if (const Sx::Method m = sceneCls.Method("GetNameInternal", 1); m.Valid()) {
            st.sceneGetNameInternalMethod.store(m.Raw(), std::memory_order_release);
        }
    }
}

bool TryAttachExecuteTasksLocked() noexcept {
    auto& st = State();
    if (!Sx::IsInitialized()) return false;

    const Sx::Class syncCls = FindUnityClass("UnityEngine", "UnitySynchronizationContext");
    if (!syncCls.Valid()) return false;

    const Sx::Method execTasks = syncCls.Method("ExecuteTasks", 0);
    if (!execTasks.Valid()) return false;

    const Il2CppMethodPointer origPtr = execTasks.MethodPointer();
    if (!origPtr) return false;

    // Pre-populate original pointer BEFORE swapping MethodInfo::methodPointer so any
    // immediate main-thread invocation inside the detour always calls the real original.
    st.origExecuteTasks.store(FnToVoid(origPtr), std::memory_order_release);

    const bool useDummyThis = !execTasks.IsStatic() || Sx::Layout().staticMethodHasDummyThis;
    void* detour = useDummyThis
        ? FnToVoid(&DetourExecuteTasksDummyThis)
        : FnToVoid(&DetourExecuteTasksModern);

    if (!st.executeTasksHook.Install(execTasks.Raw(), detour)) {
        return false;
    }

    st.origExecuteTasks.store(st.executeTasksHook.OriginalPtr(), std::memory_order_release);
    SX_LOG_INFO(kLogTag, "Attached Tier 1A VTableHook on UnitySynchronizationContext.ExecuteTasks (%s).",
                useDummyThis ? "pre-2021.2 dummy-this" : "2021.2+ static");
    return true;
}

void TryAttachSceneHooksLocked() noexcept {
    auto& st = State();
    if (!Sx::IsInitialized()) return;

    const Sx::Class smCls = FindUnityClass("UnityEngine.SceneManagement", "SceneManager");
    if (!smCls.Valid()) return;

    const Exports& ex = GetExports();

    auto isCompatibleSceneParam = [&](const Sx::Method& m) noexcept -> bool {
        if (m.ParamCount() < 1u) return false;
        const Sx::Class sceneCls = m.ParamType(0).GetClass();
        if (sceneCls.Valid() && ex.il2cpp_class_value_size) {
            uint32_t align = 0u;
            const int32_t valSz = ex.il2cpp_class_value_size(sceneCls.Raw(), &align);
            if (valSz > 0 && valSz != static_cast<int32_t>(sizeof(UnitySceneValue))) {
                SX_LOG_WARN(kLogTag, "Skipping SceneManager hook: unexpected Scene value size %d.", valSz);
                return false;
            }
        }
        return true;
    };

    if (const Sx::Method mLoaded = smCls.Method("Internal_SceneLoaded", 2);
        mLoaded.Valid() && mLoaded.MethodPointer() && isCompatibleSceneParam(mLoaded)) {
        st.origSceneLoaded.store(FnToVoid(mLoaded.MethodPointer()), std::memory_order_release);
        const bool useDummyThis = !mLoaded.IsStatic() || Sx::Layout().staticMethodHasDummyThis;
        void* detour = useDummyThis
            ? FnToVoid(&DetourSceneLoadedDummyThis)
            : FnToVoid(&DetourSceneLoadedModern);
        if (st.sceneLoadedHook.Install(mLoaded.Raw(), detour)) {
            st.origSceneLoaded.store(st.sceneLoadedHook.OriginalPtr(), std::memory_order_release);
        }
    }

    if (const Sx::Method mUnloaded = smCls.Method("Internal_SceneUnloaded", 1);
        mUnloaded.Valid() && mUnloaded.MethodPointer() && isCompatibleSceneParam(mUnloaded)) {
        st.origSceneUnloaded.store(FnToVoid(mUnloaded.MethodPointer()), std::memory_order_release);
        const bool useDummyThis = !mUnloaded.IsStatic() || Sx::Layout().staticMethodHasDummyThis;
        void* detour = useDummyThis
            ? FnToVoid(&DetourSceneUnloadedDummyThis)
            : FnToVoid(&DetourSceneUnloadedModern);
        if (st.sceneUnloadedHook.Install(mUnloaded.Raw(), detour)) {
            st.origSceneUnloaded.store(st.sceneUnloadedHook.OriginalPtr(), std::memory_order_release);
        }
    }
}

bool TryAttachBeforeRenderEventLocked(bool asPrimary) noexcept {
    auto& st = State();
    if (!Sx::IsInitialized()) return false;
    if (st.beforeRenderSub.Active() || st.beforeRenderFallbackCb.Valid()) {
        if (asPrimary) {
            st.beforeRenderIsPrimary = true;
        }
        return true;
    }

    const Sx::Class appCls = FindUnityClass("UnityEngine", "Application");
    if (!appCls.Valid()) return false;

    const Sx::Event ev = appCls.Event("onBeforeRender");
    const Sx::Method addMethod = ev.Valid() ? ev.Adder() : appCls.Method("add_onBeforeRender", 1);
    const Sx::Method remMethod = ev.Valid() ? ev.Remover() : appCls.Method("remove_onBeforeRender", 1);
    if (!ev.Valid() && !addMethod.Valid()) {
        return false;
    }

    Sx::Class delCls{};
    if (ev.Valid()) {
        delCls = ev.GetType().GetClass();
    }
    if (!delCls.Valid() && addMethod.Valid() && addMethod.ParamCount() >= 1u) {
        delCls = addMethod.ParamType(0).GetClass();
    }
    if (!delCls.Valid()) {
        delCls = FindUnityClass("UnityEngine.Events", "UnityAction");
    }
    if (!delCls.Valid()) {
        return false;
    }

    auto cb = Sx::System::ManagedCallback::CreateAction(
        delCls,
        []() { OnBeforeRenderEventFired(); },
        "SxLifecycleBeforeRender");
    if (!cb.Valid()) {
        return false;
    }

    // Set flag before Subscribe so even an immediate callback observes the correct role.
    st.beforeRenderIsPrimary = asPrimary;
    if (ev.Valid()) {
        auto sub = Sx::System::EventSubscription::Subscribe(ev, Sx::Object{}, std::move(cb));
        if (!sub.Active()) {
            st.beforeRenderIsPrimary = false;
            return false;
        }
        st.beforeRenderSub = std::move(sub);
    } else {
        const auto res = addMethod.TryRuntimeInvoke<void>(Sx::Object{}, cb.GetDelegate().AsObject());
        if (!res.Ok()) {
            st.beforeRenderIsPrimary = false;
            return false;
        }
        st.beforeRenderFallbackCb   = std::move(cb);
        st.beforeRenderRemoveMethod = remMethod;
    }

    SX_LOG_INFO(kLogTag, "Subscribed to Application.onBeforeRender (%s).",
                asPrimary ? "Tier 1C primary" : "OnBeforeRender listener");
    return true;
}

// -----------------------------------------------------------------------------
// Tier 1B (LAZY ONLY): UnityEngine.LowLevel.PlayerLoop Inspection & Mutation
// -----------------------------------------------------------------------------
PlayerLoopLayout ProbePlayerLoopLayout() noexcept {
    PlayerLoopLayout out{};
    if (!Sx::IsInitialized()) return out;

    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke || !ex.il2cpp_object_unbox || !ex.il2cpp_array_new) {
        return out;
    }

    out.playerLoopCls = FindUnityClass("UnityEngine.LowLevel", "PlayerLoop");
    out.systemCls     = FindUnityClass("UnityEngine.LowLevel", "PlayerLoopSystem");
    if (!out.playerLoopCls.Valid() || !out.systemCls.Valid()) {
        out.playerLoopCls = FindUnityClass("UnityEngine.Experimental.LowLevel", "PlayerLoop");
        out.systemCls     = FindUnityClass("UnityEngine.Experimental.LowLevel", "PlayerLoopSystem");
    }
    if (!out.playerLoopCls.Valid() || !out.systemCls.Valid()) {
        return out;
    }

    out.getCurrent = out.playerLoopCls.Method("GetCurrentPlayerLoop", 0);
    out.setLoop    = out.playerLoopCls.Method("SetPlayerLoop", 1);
    if (!out.getCurrent.Valid() || !out.setLoop.Valid()) {
        return out;
    }

    const size_t objHdr = Sx::Layout().objectHeaderSize;
    auto unboxedFieldOffset = [&](std::string_view fieldName) -> size_t {
        const Sx::Field f = out.systemCls.Field(fieldName, /*includeInherited=*/false);
        if (!f.Valid() || f.IsStatic()) return RuntimeLayout::kInvalidOffset;
        const size_t rawOff = f.Offset();
        return rawOff >= objHdr ? (rawOff - objHdr) : RuntimeLayout::kInvalidOffset;
    };

    out.typeOff       = unboxedFieldOffset("type");
    out.subSystemsOff = unboxedFieldOffset("subSystemList");
    out.updateDelOff  = unboxedFieldOffset("updateDelegate");
    out.updateFnOff   = unboxedFieldOffset("updateFunction");
    out.loopCondOff   = unboxedFieldOffset("loopConditionFunction");

    if (out.typeOff == RuntimeLayout::kInvalidOffset ||
        out.subSystemsOff == RuntimeLayout::kInvalidOffset ||
        out.updateDelOff == RuntimeLayout::kInvalidOffset) {
        return out;
    }

    if (ex.il2cpp_class_value_size) {
        uint32_t align = 0u;
        const int32_t sz = ex.il2cpp_class_value_size(out.systemCls.Raw(), &align);
        if (sz > 0) {
            out.elemSize = static_cast<size_t>(sz);
        }
    }
    if (out.elemSize == 0u) {
        const int32_t instSz = out.systemCls.InstanceSize();
        if (instSz > static_cast<int32_t>(objHdr)) {
            out.elemSize = static_cast<size_t>(instSz) - objHdr;
        }
    }
    if (out.elemSize < sizeof(void*) * 3u ||
        out.typeOff + sizeof(void*) > out.elemSize ||
        out.subSystemsOff + sizeof(void*) > out.elemSize ||
        out.updateDelOff + sizeof(void*) > out.elemSize) {
        return out;
    }

    out.updateFnCls = out.systemCls.NestedClass("UpdateFunction");
    if (!out.updateFnCls.Valid()) {
        const Sx::Field f = out.systemCls.Field("updateDelegate", /*includeInherited=*/false);
        if (f.Valid()) {
            out.updateFnCls = f.GetType().GetClass();
        }
    }
    if (!out.updateFnCls.Valid()) {
        return out;
    }

    out.valid = true;
    return out;
}

size_t ReadArrayLength(const Il2CppArray* arr) noexcept {
    if (!arr) return 0u;
    Il2CppArraySize len = 0u;
    std::memcpy(&len,
                reinterpret_cast<const uint8_t*>(arr) + Sx::Layout().arrayLengthOffset,
                sizeof(Il2CppArraySize));
    return static_cast<size_t>(len);
}

uint8_t* GetArrayElementPtr(Il2CppArray* arr, size_t index, size_t elemSize) noexcept {
    if (!arr) return nullptr;
    return reinterpret_cast<uint8_t*>(arr) + Sx::Layout().arrayHeaderSize + index * elemSize;
}

void CopyPlayerLoopElementWithBarriers(Il2CppArray* dstArr,
                                       uint8_t* dstElem,
                                       const uint8_t* srcElem,
                                       const PlayerLoopLayout& pl) noexcept {
    std::memcpy(dstElem, srcElem, pl.elemSize);

    auto barrierSlot = [&](size_t off) noexcept {
        if (off == RuntimeLayout::kInvalidOffset) return;
        void* val = nullptr;
        std::memcpy(&val, srcElem + off, sizeof(void*));
        Sx::GcWriteField(dstArr, reinterpret_cast<void**>(dstElem + off), val);
    };
    barrierSlot(pl.typeOff);
    barrierSlot(pl.subSystemsOff);
    barrierSlot(pl.updateDelOff);
}

bool MatchesPhaseType(Il2CppObject* typeObj,
                      Il2CppObject* expectedReflType,
                      std::string_view phaseName) noexcept {
    if (!typeObj) return false;
    if (expectedReflType && typeObj == expectedReflType) {
        return true;
    }
    SX_TRY {
        const Sx::Object obj(typeObj);
        const Sx::Class cls = obj.GetClass();
        if (cls.Valid()) {
            if (const Sx::Method getName = cls.Method("get_Name", 0); getName.Valid()) {
                const auto res = getName.TryRuntimeInvoke<std::string>(obj);
                if (res.Ok() && res.Value() == phaseName) {
                    return true;
                }
            }
        }
    } SX_CATCH_ALL {
    }
    return false;
}

uint8_t* FindPhaseElementInRoot(Il2CppArray* rootSubs,
                                const PlayerLoopLayout& pl,
                                std::string_view phaseName,
                                std::string_view altPhaseName,
                                Il2CppObject*& outMatchedTypeObj) noexcept {
    outMatchedTypeObj = nullptr;
    if (!rootSubs) return nullptr;

    const size_t rootLen = ReadArrayLength(rootSubs);
    if (rootLen == 0u) return nullptr;

    auto resolveReflType = [](std::string_view name) -> Il2CppObject* {
        if (name.empty()) return nullptr;
        Sx::Class cls = FindUnityClass("UnityEngine.PlayerLoop", name);
        if (!cls.Valid()) {
            cls = FindUnityClass("UnityEngine.Experimental.PlayerLoop", name);
        }
        return cls.Valid() ? cls.GetType().ReflectionObject().Raw() : nullptr;
    };

    const std::string_view candidates[2] = { phaseName, altPhaseName };
    for (std::string_view candName : candidates) {
        if (candName.empty()) continue;
        Il2CppObject* expectedRefl = resolveReflType(candName);
        for (size_t i = 0u; i < rootLen; ++i) {
            uint8_t* elem = GetArrayElementPtr(rootSubs, i, pl.elemSize);
            Il2CppObject* elemType = nullptr;
            std::memcpy(&elemType, elem + pl.typeOff, sizeof(elemType));
            if (MatchesPhaseType(elemType, expectedRefl, candName)) {
                outMatchedTypeObj = elemType;
                return elem;
            }
        }
    }
    return nullptr;
}

bool TryInjectPlayerLoopStageLocked(PlayerLoopInjection& target,
                                    Detail::CallbackSlot slot,
                                    std::string_view phaseName,
                                    std::string_view altPhaseName,
                                    std::string_view cbName) noexcept {
    if (target.attached) return true;
    if (!Sx::IsInitialized()) return false;

    const PlayerLoopLayout pl = ProbePlayerLoopLayout();
    if (!pl.valid) return false;

    const Exports& ex = GetExports();

    auto cb = Sx::System::ManagedCallback::CreateAction(
        pl.updateFnCls,
        [slot]() {
            const float dt = (slot == Detail::CallbackSlot::FixedUpdate)
                                 ? QueryFixedDeltaTime()
                                 : QueryDeltaTime();
            DispatchFrameSlot(slot, dt);
        },
        cbName);
    if (!cb.Valid()) {
        return false;
    }

    Il2CppException* exc = nullptr;
    Il2CppObject* boxedRoot = ex.il2cpp_runtime_invoke(pl.getCurrent.Raw(), nullptr, nullptr, &exc);
    if (exc || !boxedRoot) {
        return false;
    }
    Sx::GcRoot<Il2CppObject> rootGuard(boxedRoot);

    auto* rootUnboxed = static_cast<uint8_t*>(ex.il2cpp_object_unbox(boxedRoot));
    if (!rootUnboxed) return false;

    Il2CppArray* rootSubs = nullptr;
    std::memcpy(&rootSubs, rootUnboxed + pl.subSystemsOff, sizeof(rootSubs));
    if (!rootSubs) return false;

    Il2CppObject* matchedPhaseType = nullptr;
    uint8_t* phaseElem = FindPhaseElementInRoot(rootSubs, pl, phaseName, altPhaseName, matchedPhaseType);
    if (!phaseElem) return false;

    Il2CppArray* oldSubs = nullptr;
    std::memcpy(&oldSubs, phaseElem + pl.subSystemsOff, sizeof(oldSubs));
    const size_t oldLen = ReadArrayLength(oldSubs);

    Il2CppArray* newSubs = ex.il2cpp_array_new(pl.systemCls.Raw(), static_cast<Il2CppArraySize>(oldLen + 1u));
    if (!newSubs) return false;
    Sx::GcRoot<Il2CppArray> newSubsGuard(newSubs);

    for (size_t i = 0u; i < oldLen; ++i) {
        const uint8_t* srcElem = GetArrayElementPtr(oldSubs, i, pl.elemSize);
        uint8_t* dstElem       = GetArrayElementPtr(newSubs, i, pl.elemSize);
        CopyPlayerLoopElementWithBarriers(newSubs, dstElem, srcElem, pl);
    }

    // Populate newly appended PlayerLoopSystem node
    uint8_t* addedElem = GetArrayElementPtr(newSubs, oldLen, pl.elemSize);
    std::memset(addedElem, 0, pl.elemSize);

    Il2CppObject* nodeTypeObj = pl.updateFnCls.GetType().ReflectionObject().Raw();
    if (!nodeTypeObj) {
        nodeTypeObj = matchedPhaseType;
    }
    Sx::GcWriteField(newSubs, reinterpret_cast<void**>(addedElem + pl.typeOff), nodeTypeObj);
    Sx::GcWriteField(newSubs, reinterpret_cast<void**>(addedElem + pl.subSystemsOff), nullptr);
    Sx::GcWriteField(newSubs, reinterpret_cast<void**>(addedElem + pl.updateDelOff), cb.Raw());

    // Replace phase's subSystemList with the expanded array
    Sx::GcWriteField(rootSubs, reinterpret_cast<void**>(phaseElem + pl.subSystemsOff), newSubs);

    // Apply modified loop back to Unity
    void* setParams[1] = { rootUnboxed };
    exc = nullptr;
    (void)ex.il2cpp_runtime_invoke(pl.setLoop.Raw(), nullptr, setParams, &exc);
    if (exc) {
        return false;
    }

    target.attached     = true;
    target.callback     = std::move(cb);
    target.phaseName    = std::string(phaseName);
    target.altPhaseName = std::string(altPhaseName);

    SX_LOG_INFO(kLogTag, "Lazily attached Tier 1B PlayerLoop stage '%.*s'.",
                static_cast<int>(phaseName.size()), phaseName.data());
    return true;
}

void RemovePlayerLoopStageLocked(PlayerLoopInjection& target) noexcept {
    const bool wasAttached = std::exchange(target.attached, false);
    auto cb                = std::move(target.callback);
    const std::string p1   = std::exchange(target.phaseName, std::string{});
    const std::string p2   = std::exchange(target.altPhaseName, std::string{});

    if (!wasAttached) {
        cb.Reset();
        return;
    }

    Il2CppObject* delRaw = cb.Raw();
    if (delRaw && Sx::IsInitialized()) {
        SX_TRY {
            const PlayerLoopLayout pl = ProbePlayerLoopLayout();
            if (pl.valid) {
                const Exports& ex = GetExports();
                Il2CppException* exc = nullptr;
                Il2CppObject* boxedRoot = ex.il2cpp_runtime_invoke(pl.getCurrent.Raw(), nullptr, nullptr, &exc);
                if (!exc && boxedRoot) {
                    Sx::GcRoot<Il2CppObject> rootGuard(boxedRoot);
                    if (auto* rootUnboxed = static_cast<uint8_t*>(ex.il2cpp_object_unbox(boxedRoot))) {
                        Il2CppArray* rootSubs = nullptr;
                        std::memcpy(&rootSubs, rootUnboxed + pl.subSystemsOff, sizeof(rootSubs));
                        Il2CppObject* ignoredType = nullptr;
                        if (uint8_t* phaseElem = FindPhaseElementInRoot(rootSubs, pl, p1, p2, ignoredType)) {
                            Il2CppArray* oldSubs = nullptr;
                            std::memcpy(&oldSubs, phaseElem + pl.subSystemsOff, sizeof(oldSubs));
                            const size_t oldLen = ReadArrayLength(oldSubs);

                            size_t keepCount = 0u;
                            for (size_t i = 0u; i < oldLen; ++i) {
                                const uint8_t* elem = GetArrayElementPtr(oldSubs, i, pl.elemSize);
                                Il2CppObject* elemDel = nullptr;
                                std::memcpy(&elemDel, elem + pl.updateDelOff, sizeof(elemDel));
                                if (elemDel != delRaw) {
                                    ++keepCount;
                                }
                            }

                            if (keepCount < oldLen) {
                                Il2CppArray* newSubs = ex.il2cpp_array_new(
                                    pl.systemCls.Raw(), static_cast<Il2CppArraySize>(keepCount));
                                if (newSubs) {
                                    Sx::GcRoot<Il2CppArray> newSubsGuard(newSubs);
                                    size_t dstIdx = 0u;
                                    for (size_t i = 0u; i < oldLen; ++i) {
                                        const uint8_t* srcElem = GetArrayElementPtr(oldSubs, i, pl.elemSize);
                                        Il2CppObject* elemDel = nullptr;
                                        std::memcpy(&elemDel, srcElem + pl.updateDelOff, sizeof(elemDel));
                                        if (elemDel == delRaw) continue;
                                        uint8_t* dstElem = GetArrayElementPtr(newSubs, dstIdx++, pl.elemSize);
                                        CopyPlayerLoopElementWithBarriers(newSubs, dstElem, srcElem, pl);
                                    }
                                    Sx::GcWriteField(rootSubs,
                                                     reinterpret_cast<void**>(phaseElem + pl.subSystemsOff),
                                                     newSubs);
                                    void* setParams[1] = { rootUnboxed };
                                    exc = nullptr;
                                    (void)ex.il2cpp_runtime_invoke(pl.setLoop.Raw(), nullptr, setParams, &exc);
                                }
                            }
                        }
                    }
                }
            }
        } SX_CATCH_ALL {
        }
    }

    // Tombstone AFTER removal so any frame already executing the previous PlayerLoop copy no-ops safely.
    cb.Reset();
}

void EnsureLazyAttachmentsLocked() noexcept {
    auto& st = State();
    if (!st.running.load(std::memory_order_acquire) || !Sx::IsInitialized()) {
        return;
    }

    // Tier 1B (LAZY ONLY): only touch PlayerLoop if FixedUpdate or LateUpdate was explicitly subscribed.
    bool injectedPlayerLoop = false;
    if (!st.fixedUpdateLoop.attached && HasActiveSubscribers(Detail::CallbackSlot::FixedUpdate)) {
        if (TryInjectPlayerLoopStageLocked(st.fixedUpdateLoop,
                                           Detail::CallbackSlot::FixedUpdate,
                                           "FixedUpdate",
                                           "",
                                           "SxLifecycleFixedUpdate")) {
            injectedPlayerLoop = true;
        }
    }

    if (!st.lateUpdateLoop.attached && HasActiveSubscribers(Detail::CallbackSlot::LateUpdate)) {
        if (TryInjectPlayerLoopStageLocked(st.lateUpdateLoop,
                                           Detail::CallbackSlot::LateUpdate,
                                           "PreLateUpdate",
                                           "PostLateUpdate",
                                           "SxLifecycleLateUpdate")) {
            injectedPlayerLoop = true;
        }
    }

    if (injectedPlayerLoop &&
        static_cast<AttachMode>(st.mode.load(std::memory_order_acquire)) == AttachMode::Manual) {
        st.mode.store(static_cast<uint8_t>(AttachMode::PlayerLoop), std::memory_order_release);
    }

    // Lazily subscribe to Application.onBeforeRender if user subscribed to OnBeforeRender.
    if (!st.beforeRenderSub.Active() && !st.beforeRenderFallbackCb.Valid() &&
        HasActiveSubscribers(Detail::CallbackSlot::BeforeRender)) {
        (void)TryAttachBeforeRenderEventLocked(/*asPrimary=*/false);
    }
}

void LifecycleShutdownHook() {
    Stop();

    // Drain and destroy all registered subscriber closures while Sx::IsInitialized()
    // is still true so captured GcRoot / GcPinned / UnityObjectPtr handles release
    // their IL2CPP GC handle slots cleanly and stale listeners never persist across re-init.
    auto& st = State();
    std::vector<std::shared_ptr<SubscriberEntry>> toDestroy;
    {
        std::lock_guard<std::mutex> lock(st.subMutex);
        for (auto& entry : st.subscribers) {
            if (entry) {
                entry->active.store(false, std::memory_order_release);
            }
        }
        toDestroy.swap(st.subscribers);
    }
    toDestroy.clear();
}

struct ScopedUserDataGuard {
    void*             userData = nullptr;
    Detail::DestroyFn destroy  = nullptr;

    ~ScopedUserDataGuard() noexcept {
        if (destroy && userData) {
            destroy(userData);
        }
    }

    void Release() noexcept {
        userData = nullptr;
        destroy  = nullptr;
    }
};

LifecycleToken RegisterSubscriber(Detail::CallbackSlot slot,
                                  void* invoke,
                                  void* userData,
                                  Detail::DestroyFn destroy) {
    ScopedUserDataGuard cleanup{userData, destroy};
    if (!invoke) {
        return {};
    }

    auto& st = State();
    auto entry = std::make_shared<SubscriberEntry>();
    entry->id       = st.nextTokenId.fetch_add(1u, std::memory_order_relaxed);
    entry->slot     = slot;
    entry->invoke   = invoke;
    entry->userData = userData;
    entry->destroy  = destroy;
    cleanup.Release();

    const uint64_t tokenId = entry->id;
    {
        std::lock_guard<std::mutex> lock(st.subMutex);
        st.subscribers.push_back(std::move(entry));
    }

    // Trigger lazy Tier 1B / OnBeforeRender attachment only for the slots that need it.
    if (st.running.load(std::memory_order_acquire) &&
        (slot == Detail::CallbackSlot::FixedUpdate ||
         slot == Detail::CallbackSlot::LateUpdate ||
         slot == Detail::CallbackSlot::BeforeRender)) {
        std::lock_guard<std::mutex> attachLock(st.attachMutex);
        EnsureLazyAttachmentsLocked();
    }

    return LifecycleToken(tokenId);
}

} // namespace

// -----------------------------------------------------------------------------
// Detail Registration & Unsubscription Bridges
// -----------------------------------------------------------------------------
namespace Detail {

void UnsubscribeToken(uint64_t id) noexcept {
    if (id == 0u) return;

    auto& st = State();
    std::shared_ptr<SubscriberEntry> removed;
    {
        std::lock_guard<std::mutex> lock(st.subMutex);
        for (auto it = st.subscribers.begin(); it != st.subscribers.end(); ++it) {
            if (*it && (*it)->id == id) {
                (*it)->active.store(false, std::memory_order_release);
                removed = std::move(*it);
                st.subscribers.erase(it);
                break;
            }
        }
    }
    // `removed` destructs OUTSIDE `st.subMutex` (and if a snapshot still holds a ref,
    // destruction defers cleanly until the in-flight callback returns).
}

LifecycleToken RegisterFrameCallback(CallbackSlot  slot,
                                     FrameCallback invoke,
                                     void*         userData,
                                     DestroyFn     destroy) {
    return RegisterSubscriber(slot, FnToVoid(invoke), userData, destroy);
}

LifecycleToken RegisterSceneLoadedCallback(SceneLoadedCallback invoke,
                                           void*               userData,
                                           DestroyFn           destroy) {
    return RegisterSubscriber(CallbackSlot::SceneLoaded, FnToVoid(invoke), userData, destroy);
}

LifecycleToken RegisterSceneUnloadedCallback(SceneUnloadedCallback invoke,
                                             void*                 userData,
                                             DestroyFn             destroy) {
    return RegisterSubscriber(CallbackSlot::SceneUnloaded, FnToVoid(invoke), userData, destroy);
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Public Lifecycle API
// -----------------------------------------------------------------------------
AttachMode Start(const LifecycleOptions& opts) {
    auto& st = State();
    std::lock_guard<std::mutex> lock(st.attachMutex);

    if (st.running.load(std::memory_order_acquire)) {
        return static_cast<AttachMode>(st.mode.load(std::memory_order_acquire));
    }

    if (!st.shutdownHookRegistered.exchange(true, std::memory_order_acq_rel)) {
        Sx::RegisterShutdownHook(&LifecycleShutdownHook);
    }

    st.dispatchBudget.store(opts.dispatchBudgetPerFrame, std::memory_order_relaxed);
    CacheTimeAndSceneHelpersLocked();

    // Multi-tier zero-HW-slot attach cascade:
    //   1. Tier 1A: VTableHook on UnitySynchronizationContext.ExecuteTasks()
    //      (NEVER touches PlayerLoop on Start() alone!)
    //   2. Tier 1C: Application.onBeforeRender via ManagedCallback if ExecuteTasks unavailable
    //   3. Fallback: AttachMode::Manual (pumped via NotifyManualFrame)
    AttachMode chosenMode = AttachMode::Manual;
    if (TryAttachExecuteTasksLocked()) {
        chosenMode = AttachMode::ExecuteTasksVTable;
    } else if (TryAttachBeforeRenderEventLocked(/*asPrimary=*/true)) {
        chosenMode = AttachMode::BeforeRenderEvent;
    }

    if (opts.hookScenes) {
        TryAttachSceneHooksLocked();
    }

    st.mode.store(static_cast<uint8_t>(chosenMode), std::memory_order_release);
    st.running.store(true, std::memory_order_release);

    // If user already subscribed to FixedUpdate/LateUpdate/BeforeRender before Start(),
    // lazily attach those stages now.
    EnsureLazyAttachmentsLocked();

    return static_cast<AttachMode>(st.mode.load(std::memory_order_acquire));
}

void Stop() noexcept {
    auto& st = State();
    std::lock_guard<std::mutex> lock(st.attachMutex);

    st.running.store(false, std::memory_order_release);
    st.mode.store(static_cast<uint8_t>(AttachMode::Detached), std::memory_order_release);

    // Detach Tier 1A VTableHooks cleanly (atomic pointer restore; 0 HW slots).
    st.executeTasksHook.Restore();
    st.sceneLoadedHook.Restore();
    st.sceneUnloadedHook.Restore();

    // Detach Tier 1B lazy PlayerLoop injections cleanly.
    RemovePlayerLoopStageLocked(st.fixedUpdateLoop);
    RemovePlayerLoopStageLocked(st.lateUpdateLoop);

    // Detach Tier 1C / OnBeforeRender event subscription cleanly.
    st.beforeRenderSub.Unsubscribe();
    if (st.beforeRenderFallbackCb.Valid()) {
        auto fallbackCb = std::move(st.beforeRenderFallbackCb);
        const Sx::Method rem = std::exchange(st.beforeRenderRemoveMethod, Sx::Method{});
        if (Sx::IsInitialized() && rem.Valid()) {
            const Sx::Object delObj(fallbackCb.Raw());
            if (delObj.Valid()) {
                SX_TRY {
                    (void)rem.TryRuntimeInvoke<void>(Sx::Object{}, delObj);
                } SX_CATCH_ALL {
                }
            }
        }
        fallbackCb.Reset();
    } else {
        st.beforeRenderRemoveMethod = Sx::Method{};
    }
    st.beforeRenderIsPrimary = false;

    // Clear cached metadata pointers so stale MethodInfo* are never used across re-init.
    st.timeDeltaMethod.store(nullptr, std::memory_order_release);
    st.timeFixedDeltaMethod.store(nullptr, std::memory_order_release);
    st.sceneGetNameMethod.store(nullptr, std::memory_order_release);
    st.sceneGetNameInternalMethod.store(nullptr, std::memory_order_release);
}

bool IsRunning() noexcept {
    return State().running.load(std::memory_order_acquire);
}

AttachMode ActiveMode() noexcept {
    return static_cast<AttachMode>(State().mode.load(std::memory_order_acquire));
}

void NotifyManualFrame(float deltaTime) noexcept {
    RunFrameTick(deltaTime);
}

LifecycleToken OnFrame(FrameCallback cb, void* userData) {
    return Detail::RegisterFrameCallback(Detail::CallbackSlot::Frame, cb, userData, nullptr);
}

LifecycleToken OnFixedUpdate(FrameCallback cb, void* userData) {
    return Detail::RegisterFrameCallback(Detail::CallbackSlot::FixedUpdate, cb, userData, nullptr);
}

LifecycleToken OnLateUpdate(FrameCallback cb, void* userData) {
    return Detail::RegisterFrameCallback(Detail::CallbackSlot::LateUpdate, cb, userData, nullptr);
}

LifecycleToken OnBeforeRender(FrameCallback cb, void* userData) {
    return Detail::RegisterFrameCallback(Detail::CallbackSlot::BeforeRender, cb, userData, nullptr);
}

LifecycleToken OnSceneLoaded(SceneLoadedCallback cb, void* userData) {
    return Detail::RegisterSceneLoadedCallback(cb, userData, nullptr);
}

LifecycleToken OnSceneUnloaded(SceneUnloadedCallback cb, void* userData) {
    return Detail::RegisterSceneUnloadedCallback(cb, userData, nullptr);
}

} // namespace Sx::Unity::Lifecycle
