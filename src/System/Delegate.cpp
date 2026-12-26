#include "../../include/SxIL2CPP/System/Delegate.hpp"
#include "../../include/SxIL2CPP/System/Array.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Platform/Platform.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace Sx::System {

namespace Detail {

struct ClosureMethodBlock {
    ClosureMethodHeader header{};
    std::string         ownedName;
    std::atomic<bool>   retired{false};
    size_t              copiedBytes    = 0u;
    bool                hasVirtualSlot = false;
    bool                hasClosure     = false;

    ~ClosureMethodBlock() noexcept {
        header.closure.alive.store(false, std::memory_order_seq_cst);
        if (!header.closure.stateClaimed.exchange(true, std::memory_order_acq_rel)) {
            void* st = std::exchange(header.closure.state, nullptr);
            auto  fn = std::exchange(header.closure.destroy, nullptr);
            if (st && fn) {
                fn(st);
            }
        }
    }
};

static_assert(offsetof(ClosureMethodBlock, header) == 0u,
              "ClosureMethodBlock::header must sit at offset 0");

namespace {

Sx::Class FindClassInCorlibOrAll(std::string_view ns, std::string_view name) {
    if (!Sx::IsInitialized()) return {};
    if (const Sx::Image corlib = Sx::Image::Corlib(); corlib.Valid()) {
        if (const Sx::Class cls = corlib.GetClass(ns, name); cls.Valid()) {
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

Sx::Class FindClassInUnityOrAll(std::string_view ns, std::string_view name) {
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

} // namespace

Sx::Class ResolveActionClass(std::span<const Sx::Class> argClasses) {
    if (!Sx::IsInitialized()) return {};
    if (argClasses.empty()) {
        return FindClassInCorlibOrAll("System", "Action");
    }
    for (const Sx::Class& c : argClasses) {
        if (!c.Valid()) return {};
    }
    const std::string openName = "Action`" + std::to_string(argClasses.size());
    const Sx::Class openCls = FindClassInCorlibOrAll("System", openName);
    if (!openCls.Valid()) return {};
    return openCls.Inflate(argClasses);
}

Sx::Class ResolveFuncClass(Sx::Class retClass, std::span<const Sx::Class> argClasses) {
    if (!Sx::IsInitialized() || !retClass.Valid()) return {};
    std::vector<Sx::Class> typeArgs;
    typeArgs.reserve(argClasses.size() + 1u);
    for (const Sx::Class& c : argClasses) {
        if (!c.Valid()) return {};
        typeArgs.push_back(c);
    }
    // In C#, System.Func<T1, ..., TResult> places TResult LAST.
    typeArgs.push_back(retClass);

    const std::string openName = "Func`" + std::to_string(typeArgs.size());
    const Sx::Class openCls = FindClassInCorlibOrAll("System", openName);
    if (!openCls.Valid()) return {};
    return openCls.Inflate(typeArgs);
}

Sx::Class ResolveUnityActionClass(std::span<const Sx::Class> argClasses) {
    if (!Sx::IsInitialized()) return {};
    if (argClasses.empty()) {
        return FindClassInUnityOrAll("UnityEngine.Events", "UnityAction");
    }
    for (const Sx::Class& c : argClasses) {
        if (!c.Valid()) return {};
    }
    const std::string openName = "UnityAction`" + std::to_string(argClasses.size());
    const Sx::Class openCls = FindClassInUnityOrAll("UnityEngine.Events", openName);
    if (!openCls.Valid()) return {};
    return openCls.Inflate(argClasses);
}

} // namespace Detail

namespace {

// Safe sink for retired stateless ManagedCallback delegates.
// Returns 0 in the return register (harmless for void, bool, integer, and pointer
// delegates on x64/x86/ARM64/ARM32 caller-cleaned ABIs) so copied managed
// delegates never null-jump after Reset().
uintptr_t NoOpTrampoline() noexcept {
    return 0;
}

struct RetiredClosurePool {
    std::mutex                                               mutex;
    std::vector<std::unique_ptr<Detail::ClosureMethodBlock>> blocks;
    bool                                                     shutdownRegistered = false;
};

RetiredClosurePool& GetRetiredClosurePool() {
    static RetiredClosurePool pool;
    return pool;
}

void ClearRetiredClosurePool() {
    auto& pool = GetRetiredClosurePool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    for (auto& blk : pool.blocks) {
        if (blk && blk->header.closure.activeCalls.load(std::memory_order_acquire) > 0u) {
            // Detach rather than freeing under an in-flight callback thread on Shutdown().
            (void)blk.release();
        }
    }
    pool.blocks.clear();
}

void RetireClosureBlock(Detail::ClosureMethodBlock* rawBlock) noexcept {
    if (!rawBlock) return;
    SX_TRY {
        auto& pool = GetRetiredClosurePool();
        bool needHook = false;
        {
            std::lock_guard<std::mutex> lock(pool.mutex);
            if (!pool.shutdownRegistered) {
                pool.shutdownRegistered = true;
                needHook                = true;
            }
            pool.blocks.emplace_back(rawBlock);
        }
        if (needHook) {
            RegisterShutdownHook(&ClearRetiredClosurePool);
        }
    } SX_CATCH_ALL {
        // Never UAF on OOM: keep tombstoned block alive until process exit.
    }
}

template <typename T>
[[nodiscard]] T ReadFieldAt(const Il2CppObject* obj, size_t offset) noexcept {
    if (!obj || offset == RuntimeLayout::kInvalidOffset) return T{};
    T value{};
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(obj) + offset, sizeof(T));
    return value;
}

template <typename T>
void WriteFieldAt(Il2CppObject* obj, size_t offset, const T& value) noexcept {
    if (!obj || offset == RuntimeLayout::kInvalidOffset) return;
    std::memcpy(reinterpret_cast<uint8_t*>(obj) + offset, &value, sizeof(T));
}

void WriteRefFieldAt(Il2CppObject* obj, size_t offset, void* value) noexcept {
    if (!obj || offset == RuntimeLayout::kInvalidOffset) return;
    auto** slot = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(obj) + offset);
    GcWriteField(obj, slot, value);
}

// Safely copy up to `requestedBytes` from `src` into `dst` via SafeMem::ReadNoFault,
// shrinking gracefully if `requestedBytes` would span an unmapped page boundary.
size_t CopyMethodInfoNoFault(const MethodInfo* src, uint8_t* dst, size_t requestedBytes) noexcept {
    if (!src || !dst || requestedBytes == 0u) return 0u;

    size_t len = requestedBytes;
    while (len >= sizeof(void*) * 2u) {
        if (Platform::SafeMem::ReadNoFault(src, dst, len)) {
            return len;
        }
        if (len > Detail::kMinFabricatedMethodBytes) {
            len = Detail::kMinFabricatedMethodBytes;
        } else {
            len -= sizeof(void*);
        }
    }
    return 0u;
}

// Detect whether the cloned MethodInfo uses Unity >=2021.2 layout (slot[1] == virtualMethodPointer)
// vs Unity <2021.2 layout (slot[1] == invoker_method).
bool DetectHasVirtualMethodSlot(const Exports& ex,
                                const MethodInfo* templateMethod,
                                const uint8_t* copiedBytes,
                                size_t copiedLen) noexcept {
    if (!copiedBytes || copiedLen < sizeof(void*) * 2u) return false;

    const auto* slots = reinterpret_cast<const void* const*>(copiedBytes);
    if (copiedLen >= sizeof(void*) * 5u && templateMethod) {
        const char* namePtr = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(templateMethod) : nullptr;
        Il2CppClass* decl = ex.il2cpp_method_get_declaring_type ? ex.il2cpp_method_get_declaring_type(templateMethod) : nullptr;

        const bool isPre2021 =
            (namePtr != nullptr && slots[2] == static_cast<const void*>(namePtr)) ||
            (decl != nullptr && slots[3] == static_cast<const void*>(decl));
        const bool is2021Plus =
            (namePtr != nullptr && slots[3] == static_cast<const void*>(namePtr)) ||
            (decl != nullptr && slots[4] == static_cast<const void*>(decl));

        if (is2021Plus && !isPre2021) return true;
        if (isPre2021) return false;
    }

    if (Layout().staticMethodHasDummyThis) {
        return false;
    }
    return slots[0] != nullptr && SX_STRIP_PAC(slots[1]) == SX_STRIP_PAC(slots[0]);
}

std::unique_ptr<Detail::ClosureMethodBlock> BuildFabricatedMethodBlock(
    const Exports& ex,
    const MethodInfo* templateMethod,
    void* signedMethodPtr,
    void* signedVirtualPtr,
    std::string_view name,
    bool patchNameSlot) {
    const size_t desiredSize = std::clamp(Layout().methodInfoSize,
                                          Detail::kMinFabricatedMethodBytes,
                                          Detail::kMaxFabricatedMethodBytes);

    auto block = std::make_unique<Detail::ClosureMethodBlock>();
    block->ownedName = name.empty() ? std::string("SxManagedCallback") : std::string(name);

    if (templateMethod) {
        const size_t copied = CopyMethodInfoNoFault(templateMethod, block->header.methodInfo, desiredSize);
        block->copiedBytes = copied;
        block->hasVirtualSlot = DetectHasVirtualMethodSlot(ex, templateMethod, block->header.methodInfo, copied);

        if (patchNameSlot && copied >= sizeof(void*) * 3u && ex.il2cpp_method_get_name) {
            const char* templateNamePtr = ex.il2cpp_method_get_name(templateMethod);
            if (templateNamePtr) {
                const void* expected = static_cast<const void*>(templateNamePtr);
                const void* replacement = static_cast<const void*>(block->ownedName.c_str());
                const size_t slotCount = copied / sizeof(void*);
                for (size_t i = 0u; i < slotCount; ++i) {
                    const void* slotVal = nullptr;
                    std::memcpy(&slotVal, block->header.methodInfo + i * sizeof(void*), sizeof(void*));
                    if (slotVal == expected) {
                        std::memcpy(block->header.methodInfo + i * sizeof(void*), &replacement, sizeof(void*));
                        break;
                    }
                }
            }
        }
    } else {
        block->copiedBytes = desiredSize;
        block->hasVirtualSlot = !Layout().staticMethodHasDummyThis;
    }

    // MethodInfo::methodPointer is at offset 0 across all IL2CPP versions.
    std::memcpy(block->header.methodInfo, &signedMethodPtr, sizeof(void*));
    if (block->hasVirtualSlot) {
        void* virtSlot = signedVirtualPtr ? signedVirtualPtr : signedMethodPtr;
        std::memcpy(block->header.methodInfo + sizeof(void*), &virtSlot, sizeof(void*));
    }

    return block;
}

void PopulateDelegateObject(Il2CppObject* delObj,
                            void* signedMethodPtr,
                            void* signedInvokeImpl,
                            Il2CppObject* target,
                            const Detail::ClosureMethodBlock* block) noexcept {
    const auto& dl = Layout().delegate;
    WriteFieldAt<void*>(delObj, dl.methodPtr, signedMethodPtr);
    WriteFieldAt<void*>(delObj, dl.invokeImpl, signedInvokeImpl);
    WriteFieldAt<const void*>(delObj, dl.method, block->header.methodInfo);
    WriteRefFieldAt(delObj, dl.target, target);
    if (dl.methodCode != RuntimeLayout::kInvalidOffset) {
        void* mc = target ? static_cast<void*>(target)
                          : (block->hasClosure ? static_cast<void*>(delObj) : nullptr);
        WriteFieldAt<void*>(delObj, dl.methodCode, mc);
    }
    if (dl.methodIsVirtual != RuntimeLayout::kInvalidOffset) {
        WriteFieldAt<uint8_t>(delObj, dl.methodIsVirtual, uint8_t{0});
    }
}

struct ScopedClosureCleanup {
    void* state = nullptr;
    void (*destroy)(void*) noexcept = nullptr;

    ~ScopedClosureCleanup() noexcept {
        if (state && destroy) {
            destroy(state);
        }
    }

    void Release() noexcept {
        state = nullptr;
        destroy = nullptr;
    }
};

} // namespace

// -----------------------------------------------------------------------------
// Delegate
// -----------------------------------------------------------------------------
void* Delegate::MethodPtr() const noexcept {
    return ReadFieldAt<void*>(raw_, Layout().delegate.methodPtr);
}

void* Delegate::InvokeImpl() const noexcept {
    return ReadFieldAt<void*>(raw_, Layout().delegate.invokeImpl);
}

Sx::Object Delegate::Target() const noexcept {
    return Sx::Object(ReadFieldAt<Il2CppObject*>(raw_, Layout().delegate.target));
}

Sx::Method Delegate::GetMethod() const noexcept {
    const auto* mi = ReadFieldAt<const MethodInfo*>(raw_, Layout().delegate.method);
    return Sx::Method(mi);
}

Delegate Delegate::Combine(Delegate a, Delegate b) {
    if (!a.Valid()) return b;
    if (!b.Valid()) return a;

    const Sx::Class delCls = Sx::Class::WellKnown::Delegate();
    if (!delCls.Valid()) return {};

    const Sx::Method combine = delCls.Method("Combine", 2);
    if (!combine.Valid()) return {};

    Il2CppObject* res = combine.RuntimeInvoke<Il2CppObject*>(nullptr, a.Raw(), b.Raw());
    return Delegate(res);
}

Delegate Delegate::Remove(Delegate source, Delegate value) {
    if (!source.Valid()) return {};
    if (!value.Valid()) return source;

    const Sx::Class delCls = Sx::Class::WellKnown::Delegate();
    if (!delCls.Valid()) return {};

    const Sx::Method remove = delCls.Method("Remove", 2);
    if (!remove.Valid()) return {};

    Il2CppObject* res = remove.RuntimeInvoke<Il2CppObject*>(nullptr, source.Raw(), value.Raw());
    return Delegate(res);
}

// -----------------------------------------------------------------------------
// MulticastDelegate
// -----------------------------------------------------------------------------
std::vector<Delegate> MulticastDelegate::InvocationList() const {
    if (!raw_) return {};

    const auto* arrRaw = ReadFieldAt<Il2CppArray*>(raw_, Layout().multicastDelegate.delegates);
    if (arrRaw) {
        const Array<Il2CppObject*> arr(const_cast<Il2CppArray*>(arrRaw));
        const size_t len = arr.Length();
        if (len > 0u) {
            std::vector<Delegate> list;
            list.reserve(len);
            for (size_t i = 0u; i < len; ++i) {
                if (Il2CppObject* item = arr.At(i)) {
                    list.emplace_back(item);
                }
            }
            if (!list.empty()) {
                return list;
            }
        }
    }

    return {Delegate(raw_)};
}

// -----------------------------------------------------------------------------
// ManagedCallback
// -----------------------------------------------------------------------------
ManagedCallback::~ManagedCallback() noexcept {
    Reset();
}

ManagedCallback::ManagedCallback(ManagedCallback&& other) noexcept
    : block_(std::exchange(other.block_, nullptr)),
      delegateRoot_(std::move(other.delegateRoot_)) {}

ManagedCallback& ManagedCallback::operator=(ManagedCallback&& other) noexcept {
    if (this != &other) {
        Reset();
        block_        = std::exchange(other.block_, nullptr);
        delegateRoot_ = std::move(other.delegateRoot_);
    }
    return *this;
}

void ManagedCallback::Reset() noexcept {
    void* noop = SX_SIGN_PAC_FN(Detail::CallbackFnToVoid(&NoOpTrampoline));

    Detail::ClosureMethodBlock* toRetire = std::exchange(block_, nullptr);
    if (toRetire) {
        // 1. Tombstone closure state atomically FIRST so any in-flight or copied
        //    delegate call immediately observes alive == false and no-ops safely.
        toRetire->header.closure.alive.store(false, std::memory_order_seq_cst);
        toRetire->retired.store(true, std::memory_order_release);

        if (!toRetire->ownedName.empty() && toRetire->copiedBytes >= sizeof(void*) * 3u) {
            static constexpr const char kRetiredName[] = "<retired_sx_callback>";
            const void* oldNamePtr = static_cast<const void*>(toRetire->ownedName.c_str());
            const void* newNamePtr = static_cast<const void*>(kRetiredName);
            const size_t slotCount = toRetire->copiedBytes / sizeof(void*);
            for (size_t i = 2u; i < slotCount; ++i) {
                const void* slotVal = nullptr;
                std::memcpy(&slotVal, toRetire->header.methodInfo + i * sizeof(void*), sizeof(void*));
                if (slotVal == oldNamePtr) {
                    std::memcpy(toRetire->header.methodInfo + i * sizeof(void*), &newNamePtr, sizeof(void*));
                    break;
                }
            }
            std::string{}.swap(toRetire->ownedName);
        }

        if (!toRetire->hasClosure) {
            // For stateless raw native callbacks (which do not inspect ClosureState::alive),
            // redirect fabricated MethodInfo::methodPointer (and virtualMethodPointer) to
            // NoOpTrampoline so copied managed delegates never null-jump or invoke stale code.
            std::memcpy(toRetire->header.methodInfo, &noop, sizeof(void*));
            if (toRetire->hasVirtualSlot) {
                std::memcpy(toRetire->header.methodInfo + sizeof(void*), &noop, sizeof(void*));
            }
        }
    }

    if (Sx::IsInitialized()) {
        if (Il2CppObject* del = delegateRoot_.Get()) {
            const auto& dl = Layout().delegate;
            if (!toRetire || !toRetire->hasClosure) {
                WriteFieldAt<void*>(del, dl.methodPtr, noop);
                WriteFieldAt<void*>(del, dl.invokeImpl, noop);
                if (dl.methodCode != RuntimeLayout::kInvalidOffset) {
                    WriteFieldAt<void*>(del, dl.methodCode, nullptr);
                }
            }
            WriteRefFieldAt(del, dl.target, nullptr);
        }
    }

    delegateRoot_.Reset();

    if (toRetire) {
        // Deterministically destroy captured functor state if no thread is currently
        // executing inside its trampoline (if activeCalls > 0, the exiting trampoline's
        // ClosureCallGuard destroys state cleanly as soon as it returns).
        Detail::TryDestroyClosureState(toRetire->header.closure);
        RetireClosureBlock(toRetire);
    }
}

ManagedCallback ManagedCallback::Create(Sx::Class delegateClass,
                                        void* nativeCallback,
                                        Il2CppObject* target,
                                        std::string_view name) {
    ManagedCallback cb;
    if (!Sx::IsInitialized() || !delegateClass.Valid() || !nativeCallback) {
        return cb;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_new) {
        return cb;
    }

    const Sx::GcRoot<Il2CppObject> targetRoot(target);
    const Sx::Method invokeMethod = delegateClass.Method("Invoke", -1);

    Il2CppObject* delObj = ex.il2cpp_object_new(delegateClass.Raw());
    if (!delObj) {
        return cb;
    }
    cb.delegateRoot_.Reset(delObj);
    Il2CppObject* liveDel = cb.delegateRoot_.Valid() ? cb.delegateRoot_.Get() : delObj;
    Il2CppObject* liveTarget = targetRoot.Valid() ? targetRoot.Get() : target;

    void* signedCb = SX_SIGN_PAC_FN(nativeCallback);
    auto block = BuildFabricatedMethodBlock(ex,
                                            invokeMethod.Valid() ? invokeMethod.Raw() : nullptr,
                                            signedCb,
                                            signedCb,
                                            name,
                                            /*patchNameSlot=*/true);
    block->hasClosure = false;

    PopulateDelegateObject(liveDel, signedCb, signedCb, liveTarget, block.get());

    cb.block_ = block.release();
    return cb;
}

ManagedCallback ManagedCallback::CreateFromMethod(Sx::Class delegateClass,
                                                  Sx::Method method,
                                                  Il2CppObject* target) {
    ManagedCallback cb;
    if (!Sx::IsInitialized() || !delegateClass.Valid() || !method.Valid()) {
        return cb;
    }

    const Il2CppMethodPointer rawPtr = method.MethodPointer();
    if (!rawPtr) {
        return cb;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_new) {
        return cb;
    }

    const Sx::GcRoot<Il2CppObject> targetRoot(target);
    Il2CppObject* delObj = ex.il2cpp_object_new(delegateClass.Raw());
    if (!delObj) {
        return cb;
    }
    cb.delegateRoot_.Reset(delObj);
    Il2CppObject* liveDel = cb.delegateRoot_.Valid() ? cb.delegateRoot_.Get() : delObj;
    Il2CppObject* liveTarget = targetRoot.Valid() ? targetRoot.Get() : target;

    void* signedPtr = SX_SIGN_PAC_FN(Detail::CallbackFnToVoid(rawPtr));
    auto block = BuildFabricatedMethodBlock(ex,
                                            method.Raw(),
                                            signedPtr,
                                            signedPtr,
                                            method.Name(),
                                            /*patchNameSlot=*/false);
    block->hasClosure = false;

    PopulateDelegateObject(liveDel, signedPtr, signedPtr, liveTarget, block.get());

    cb.block_ = block.release();
    return cb;
}

ManagedCallback ManagedCallback::CreateFromMethod(Sx::Class delegateClass,
                                                  Sx::Method method,
                                                  Sx::Object target) {
    return CreateFromMethod(delegateClass, method, target.Raw());
}

ManagedCallback ManagedCallback::CreateWithClosure(Sx::Class delegateClass,
                                                   void* methodPtrTrampoline,
                                                   void* invokeImplTrampoline,
                                                   void* closureState,
                                                   void (*destroyFn)(void*) noexcept,
                                                   std::string_view name) {
    // Ensure closureState is always freed on any early-return or OOM failure path.
    ScopedClosureCleanup cleanup{closureState, destroyFn};

    ManagedCallback cb;
    if (!Sx::IsInitialized() || !delegateClass.Valid() ||
        !methodPtrTrampoline || !invokeImplTrampoline || !closureState) {
        return cb;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_new) {
        return cb;
    }

    const Sx::Method invokeMethod = delegateClass.Method("Invoke", -1);
    Il2CppObject* delObj = ex.il2cpp_object_new(delegateClass.Raw());
    if (!delObj) {
        return cb;
    }
    cb.delegateRoot_.Reset(delObj);
    Il2CppObject* liveDel = cb.delegateRoot_.Valid() ? cb.delegateRoot_.Get() : delObj;

    void* signedMethodTramp = SX_SIGN_PAC_FN(methodPtrTrampoline);
    void* signedInvokeTramp = SX_SIGN_PAC_FN(invokeImplTrampoline);
    auto block = BuildFabricatedMethodBlock(ex,
                                            invokeMethod.Valid() ? invokeMethod.Raw() : nullptr,
                                            signedMethodTramp,
                                            signedInvokeTramp,
                                            name,
                                            /*patchNameSlot=*/true);
    block->hasClosure = true;

    // Transfer ownership of the closure state into the block and publish alive=true.
    block->header.closure.state   = closureState;
    block->header.closure.destroy = destroyFn;
    block->header.closure.activeCalls.store(0u, std::memory_order_relaxed);
    block->header.closure.stateClaimed.store(false, std::memory_order_relaxed);
    block->header.closure.alive.store(true, std::memory_order_release);
    cleanup.Release();

    PopulateDelegateObject(liveDel, signedMethodTramp, signedInvokeTramp, /*target=*/nullptr, block.get());

    cb.block_ = block.release();
    return cb;
}

// -----------------------------------------------------------------------------
// EventSubscription
// -----------------------------------------------------------------------------
EventSubscription::~EventSubscription() noexcept {
    Unsubscribe();
}

EventSubscription::EventSubscription(EventSubscription&& other) noexcept
    : kind_(std::exchange(other.kind_, Kind::None)),
      event_(std::exchange(other.event_, Sx::Event{})),
      removeMethod_(std::exchange(other.removeMethod_, Sx::Method{})),
      targetRoot_(std::move(other.targetRoot_)),
      callback_(std::move(other.callback_)),
      active_(std::exchange(other.active_, false)) {}

EventSubscription& EventSubscription::operator=(EventSubscription&& other) noexcept {
    if (this != &other) {
        Unsubscribe();
        kind_         = std::exchange(other.kind_, Kind::None);
        event_        = std::exchange(other.event_, Sx::Event{});
        removeMethod_ = std::exchange(other.removeMethod_, Sx::Method{});
        targetRoot_   = std::move(other.targetRoot_);
        callback_     = std::move(other.callback_);
        active_       = std::exchange(other.active_, false);
    }
    return *this;
}

EventSubscription EventSubscription::Subscribe(Sx::Event ev,
                                               Sx::Object instance,
                                               ManagedCallback cb) {
    EventSubscription sub;
    if (!Sx::IsInitialized() || !ev.Valid() || !cb.Valid()) {
        return sub;
    }

    if (!ev.Subscribe(instance, cb.GetDelegate().AsObject())) {
        return sub;
    }

    sub.kind_     = Kind::ClrEvent;
    sub.event_    = ev;
    sub.callback_ = std::move(cb);
    if (instance.Valid()) {
        sub.targetRoot_.Reset(instance.Raw());
    }
    sub.active_ = true;
    return sub;
}

EventSubscription EventSubscription::SubscribeUnityEvent(Sx::Object unityEvent,
                                                         ManagedCallback cb) {
    EventSubscription sub;
    if (!Sx::IsInitialized() || !unityEvent.Valid() || !cb.Valid()) {
        return sub;
    }

    const Sx::Class evCls = unityEvent.GetClass();
    if (!evCls.Valid()) {
        return sub;
    }

    const Sx::Method addMethod = evCls.Method("AddListener", 1, /*includeInherited=*/true);
    if (!addMethod.Valid()) {
        return sub;
    }

    const Sx::Method removeMethod = evCls.Method("RemoveListener", 1, /*includeInherited=*/true);
    const auto res = addMethod.TryRuntimeInvoke<void>(unityEvent, cb.GetDelegate().AsObject());
    if (!res.Ok()) {
        return sub;
    }

    sub.kind_         = Kind::UnityEvent;
    sub.removeMethod_ = removeMethod;
    sub.targetRoot_.Reset(unityEvent.Raw());
    sub.callback_     = std::move(cb);
    sub.active_       = true;
    return sub;
}

void EventSubscription::Unsubscribe() noexcept {
    const bool wasActive  = std::exchange(active_, false);
    const Kind kind       = std::exchange(kind_, Kind::None);
    const Sx::Event ev    = std::exchange(event_, Sx::Event{});
    Sx::Method rmMethod   = std::exchange(removeMethod_, Sx::Method{});
    auto targetRoot       = std::move(targetRoot_);
    auto callback         = std::move(callback_);

    if (wasActive && Sx::IsInitialized()) {
        const Sx::Object delObj(callback.Raw());
        if (delObj.Valid()) {
            SX_TRY {
                if (kind == Kind::ClrEvent) {
                    if (ev.Valid()) {
                        const Sx::Object instObj(targetRoot.Get());
                        (void)ev.Unsubscribe(instObj, delObj);
                    }
                } else if (kind == Kind::UnityEvent) {
                    const Sx::Object ueObj(targetRoot.Get());
                    if (ueObj.Valid()) {
                        if (!rmMethod.Valid()) {
                            const Sx::Class ueCls = ueObj.GetClass();
                            if (ueCls.Valid()) {
                                rmMethod = ueCls.Method("RemoveListener", 1, /*includeInherited=*/true);
                            }
                        }
                        if (rmMethod.Valid()) {
                            (void)rmMethod.TryRuntimeInvoke<void>(ueObj, delObj);
                        }
                    }
                }
            } SX_CATCH_ALL {
                // Never propagate exceptions out of RAII destructor / Unsubscribe.
            }
        }
    }

    // Tombstone the delegate AFTER unsubscribing so managed Delegate.Equals /
    // UnityEvent.RemoveListener sees the original delegate identity during removal.
    callback.Reset();
    targetRoot.Reset();
}

} // namespace Sx::System
