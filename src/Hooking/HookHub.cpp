#include "../../include/SxIL2CPP/Hooking/HookHub.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Sx::Hook {

namespace {

constexpr std::string_view kLogTag = "HookHub";

struct TargetKey {
    Detail::HubBacking backing = Detail::HubBacking::Native;
    void*              addr    = nullptr;

    bool operator==(const TargetKey& other) const noexcept {
        return backing == other.backing && addr == other.addr;
    }
};

struct TargetKeyHash {
    size_t operator()(const TargetKey& k) const noexcept {
        const size_t h1 = std::hash<void*>{}(k.addr);
        const size_t h2 = static_cast<size_t>(k.backing);
        return h1 ^ (h2 + static_cast<size_t>(0x9e3779b9u) + (h1 << 6) + (h1 >> 2));
    }
};

struct SubscriberRecord {
    uint64_t                           id          = 0u;
    int32_t                            priority    = 0;
    void*                              callback    = nullptr;
    void*                              userData    = nullptr;
    std::shared_ptr<std::atomic<bool>> activeFlag;
    std::shared_ptr<std::atomic<bool>> oneShotFlag;
    Detail::OnDetachFn                 onDetach    = nullptr;
    void*                              onDetachCtx = nullptr;
};

struct TargetRecord {
    uint64_t                             recordId            = 0u;
    TargetKey                            key{};
    const void*                          signatureTag        = nullptr;
    size_t                               slotIndex           = 0u;
    Detail::HubSlotRuntime*              slot                = nullptr;
    std::string                          nativeHookName;
    Detail::CustomRemoveFn               customRemove        = nullptr;
    void*                                customCtx           = nullptr;
    uint8_t                              ownerTag            = 0u;
    EngineHint                           installedEngine     = EngineHint::Auto;
    bool                                 needsTitanoxArm     = false;
    Detail::OnDetachFn                   onTargetTeardown    = nullptr;
    void*                                onTargetTeardownCtx = nullptr;
    bool                                 installing          = false;
    bool                                 tearingDown         = false;
    std::vector<SubscriberRecord>        subscribers;
    std::unique_ptr<Detail::ChainSnapshot> activeSnapshot;
    std::vector<std::unique_ptr<Detail::ChainSnapshot>> retiredSnapshots;
};

struct PoolAllocationState {
    uint64_t usedMask        = 0u;
    uint64_t quarantinedMask = 0u;
    std::vector<std::unique_ptr<Detail::ChainSnapshot>> quarantinedSnapshots;
};

struct HubRegistry {
    std::mutex                                               mutex;
    std::condition_variable                                  stateCv;
    std::unordered_map<TargetKey, std::shared_ptr<TargetRecord>, TargetKeyHash> byTarget;
    std::unordered_map<uint64_t, std::shared_ptr<TargetRecord>>                 byRecordId;
    std::unordered_map<uint64_t, TargetKey>                                     subToTarget;
    std::unordered_map<const void*, PoolAllocationState>                        poolAlloc;
    uint64_t                                                 nextRecordId = 1u;
    uint64_t                                                 nextSubId    = 1u;
    bool                                                     shutdownReg  = false;
};

HubRegistry& GetRegistry() {
    static HubRegistry reg;
    return reg;
}

void* NormalizeTargetKey(void* ptr, Detail::HubBacking backing) noexcept {
    if (backing == Detail::HubBacking::Native) {
        return SX_STRIP_PAC(ptr);
    }
    return ptr;
}

std::string MakeNativeHookName(void* keyAddr, uint64_t recordId) {
    char buf[96]{};
    const unsigned long long addr = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(keyAddr));
    std::snprintf(buf, sizeof(buf), "__sx_hub_%llx_%llu",
                  addr, static_cast<unsigned long long>(recordId));
    return std::string(buf);
}

std::unique_ptr<Detail::ChainSnapshot> BuildSnapshot(const std::vector<SubscriberRecord>& subs) {
    auto snap = std::make_unique<Detail::ChainSnapshot>();
    snap->entries.reserve(subs.size());
    for (const SubscriberRecord& s : subs) {
        Detail::ChainEntry e{};
        e.id          = s.id;
        e.priority    = s.priority;
        e.callback    = s.callback;
        e.userData    = s.userData;
        e.oneShotFlag = s.oneShotFlag;
        snap->entries.push_back(std::move(e));
    }
    std::stable_sort(snap->entries.begin(), snap->entries.end(),
                     [](const Detail::ChainEntry& a, const Detail::ChainEntry& b) {
                         if (a.priority != b.priority) {
                             return a.priority < b.priority;
                         }
                         return a.id < b.id;
                     });
    return snap;
}

bool AllocateSlotIndexLocked(PoolAllocationState& pool, size_t capacity, size_t& outIndex) noexcept {
    const size_t cap = capacity > 64u ? 64u : capacity;
    const uint64_t busy = pool.usedMask | pool.quarantinedMask;
    for (size_t i = 0u; i < cap; ++i) {
        const uint64_t bit = uint64_t{1u} << i;
        if ((busy & bit) == 0u) {
            pool.usedMask |= bit;
            outIndex = i;
            return true;
        }
    }
    return false;
}

void EnsureSlotRuntimeInitializedLocked(Detail::HubSlotRuntime& slot) {
    if (!slot.quiescenceSlot) {
        slot.quiescenceSlot = std::make_shared<QuiescenceSlot>();
        slot.quiescencePtr.store(slot.quiescenceSlot.get(), std::memory_order_release);
    }
    if (!slot.originalSlot) {
        slot.originalSlot = std::make_shared<std::atomic<void*>>(nullptr);
        slot.originalPtr.store(slot.originalSlot.get(), std::memory_order_release);
    }
}

struct DetachNotification {
    Detail::OnDetachFn fn  = nullptr;
    void*              ctx = nullptr;
};

void FireDetachNotifications(const std::vector<DetachNotification>& notes) noexcept {
    for (const DetachNotification& n : notes) {
        if (n.fn != nullptr) {
            n.fn(n.ctx);
        }
    }
}

// Reclaim retired snapshots if we are NOT inside `slot`'s detour and quiescence passes.
void ReclaimSnapshotsUnlocked(const std::shared_ptr<TargetRecord>& rec,
                              std::vector<std::unique_ptr<Detail::ChainSnapshot>>& toReclaim) noexcept {
    if (toReclaim.empty() || !rec || !rec->slot || !rec->slot->quiescenceSlot) {
        return;
    }
    QuiescenceSlot& qSlot = *rec->slot->quiescenceSlot;
    if (qSlot.SelfActiveCount() > 0) {
        // Re-entrant call from inside this slot's own detour: keep snapshots alive
        // until an external thread or slot teardown drains ActiveCount() to 0.
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        for (auto& s : toReclaim) {
            rec->retiredSnapshots.push_back(std::move(s));
        }
        toReclaim.clear();
        return;
    }

    const uint32_t timeoutMs = GetQuiescenceTimeoutMs();
    if (WaitForQuiescence(qSlot, timeoutMs) && qSlot.IsIdle()) {
        toReclaim.clear(); // Safe to delete all retired snapshots now!
    } else {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        for (auto& s : toReclaim) {
            rec->retiredSnapshots.push_back(std::move(s));
        }
        toReclaim.clear();
    }
}

// Complete teardown of a TargetRecord that has zero remaining subscribers.
// Caller must NOT hold reg.mutex when calling this helper.
void TeardownTargetRecordUnlocked(const std::shared_ptr<TargetRecord>& rec) noexcept {
    if (!rec || !rec->slot) {
        return;
    }

    Detail::HubSlotRuntime& slot = *rec->slot;
    QuiescenceSlot* qSlot = slot.quiescenceSlot.get();

    // Unhook underlying backend FIRST so no new callers enter Stub<Index>.
    if (rec->key.backing == Detail::HubBacking::Native) {
        if (!rec->nativeHookName.empty()) {
            (void)Hook::Remove(rec->nativeHookName);
        }
    } else if (rec->customRemove != nullptr) {
        rec->customRemove(rec->customCtx);
        rec->customRemove = nullptr;
        rec->customCtx    = nullptr;
    }

    // Drain any in-flight detours on this slot before freeing snapshots or recycling the slot.
    bool fullyIdle = true;
    if (qSlot != nullptr) {
        const uint32_t timeoutMs = GetQuiescenceTimeoutMs();
        fullyIdle = WaitForQuiescence(*qSlot, timeoutMs) && qSlot->IsIdle();
        if (!fullyIdle) {
            SX_LOG_WARN(kLogTag, "Timed out (%u ms) draining HubSlot %zu during teardown; quarantining slot",
                        timeoutMs, rec->slotIndex);
        }
    }

    Detail::OnDetachFn targetTeardownFn  = nullptr;
    void*              targetTeardownCtx = nullptr;
    {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);

        targetTeardownFn        = rec->onTargetTeardown;
        targetTeardownCtx       = rec->onTargetTeardownCtx;
        rec->onTargetTeardown    = nullptr;
        rec->onTargetTeardownCtx = nullptr;

        reg.byRecordId.erase(rec->recordId);
        auto itTarget = reg.byTarget.find(rec->key);
        if (itTarget != reg.byTarget.end() && itTarget->second.get() == rec.get()) {
            reg.byTarget.erase(itTarget);
        }

        auto& pool = reg.poolAlloc[rec->signatureTag];
        const uint64_t bit = (rec->slotIndex < 64u) ? (uint64_t{1u} << rec->slotIndex) : 0u;

        if (fullyIdle) {
            slot.snapshot.store(nullptr, std::memory_order_release);
            slot.target.store(nullptr, std::memory_order_release);
            slot.targetRecordId.store(0u, std::memory_order_release);
            slot.needsTitanoxArm.store(false, std::memory_order_release);
            slot.pendingCleanup.store(false, std::memory_order_release);
            if (slot.originalSlot) {
                slot.originalSlot->store(nullptr, std::memory_order_release);
            }
            rec->activeSnapshot.reset();
            rec->retiredSnapshots.clear();
            pool.usedMask &= ~bit;
        } else {
            // Quarantine the slot & snapshots so no UAF can ever occur on a hung thread.
            slot.pendingCleanup.store(false, std::memory_order_release);
            pool.usedMask &= ~bit;
            pool.quarantinedMask |= bit;
            if (rec->activeSnapshot) {
                pool.quarantinedSnapshots.push_back(std::move(rec->activeSnapshot));
            }
            for (auto& oldSnap : rec->retiredSnapshots) {
                pool.quarantinedSnapshots.push_back(std::move(oldSnap));
            }
            rec->retiredSnapshots.clear();
        }
        reg.stateCv.notify_all();
    }

    if (targetTeardownFn != nullptr) {
        targetTeardownFn(targetTeardownCtx);
    }
}

void RemoveSubscribersLocked(HubRegistry&                                         reg,
                             const std::shared_ptr<TargetRecord>&                 rec,
                             const std::vector<uint64_t>&                         idsToRemove,
                             std::vector<DetachNotification>&                     outNotes,
                             std::vector<std::unique_ptr<Detail::ChainSnapshot>>& outReclaim,
                             bool&                                                outNeedsTeardownNow,
                             bool&                                                outDeferred) {
    outNeedsTeardownNow = false;
    outDeferred         = false;

    if (!rec || idsToRemove.empty()) {
        return;
    }

    bool removedAny = false;
    for (uint64_t subId : idsToRemove) {
        auto it = std::find_if(rec->subscribers.begin(), rec->subscribers.end(),
                               [subId](const SubscriberRecord& s) { return s.id == subId; });
        if (it == rec->subscribers.end()) {
            continue;
        }
        if (it->activeFlag) {
            it->activeFlag->store(false, std::memory_order_release);
        }
        if (it->onDetach != nullptr) {
            outNotes.push_back(DetachNotification{it->onDetach, it->onDetachCtx});
        }
        reg.subToTarget.erase(subId);
        rec->subscribers.erase(it);
        removedAny = true;
    }

    if (!removedAny) {
        return;
    }

    Detail::HubSlotRuntime& slot = *rec->slot;
    const bool insideOwnDetour =
        slot.quiescenceSlot && (slot.quiescenceSlot->SelfActiveCount() > 0);

    if (rec->subscribers.empty()) {
        // Publish null snapshot immediately so no further subscriber callbacks run.
        slot.snapshot.store(nullptr, std::memory_order_release);
        if (rec->activeSnapshot) {
            rec->retiredSnapshots.push_back(std::move(rec->activeSnapshot));
        }

        if (insideOwnDetour) {
            // Defer backend removal & slot recycling until Dispatch() leaves QuiescenceGuard
            // so the current frame's Original() call still sees a valid trampoline!
            slot.pendingCleanup.store(true, std::memory_order_release);
            outDeferred = true;
            return;
        }

        if (!rec->tearingDown) {
            rec->tearingDown    = true;
            outNeedsTeardownNow = true;
        }
        return;
    }

    // Still has remaining subscribers: swap in updated RCU snapshot.
    auto newSnap = BuildSnapshot(rec->subscribers);
    slot.snapshot.store(newSnap.get(), std::memory_order_release);

    if (rec->activeSnapshot) {
        rec->retiredSnapshots.push_back(std::move(rec->activeSnapshot));
    }
    rec->activeSnapshot = std::move(newSnap);

    if (!insideOwnDetour) {
        outReclaim = std::move(rec->retiredSnapshots);
        rec->retiredSnapshots.clear();
    }
}

} // namespace

namespace Detail {

HubAttachResult AttachToHub(const HubAttachParams& params) {
    HubAttachResult result{};

    if (params.key == nullptr || params.callback == nullptr ||
        params.signatureTag == nullptr || params.slotsBase == nullptr ||
        params.stubsTable == nullptr || params.poolCapacity == 0u) {
        result.status = Status::InvalidArgument;
        return result;
    }

    void* normalizedKey = NormalizeTargetKey(params.key, params.backing);
    const TargetKey tKey{params.backing, normalizedKey};

    std::shared_ptr<TargetRecord> existingRec;
    std::shared_ptr<TargetRecord> newRec;
    std::vector<std::unique_ptr<ChainSnapshot>> toReclaim;
    size_t   slotIndex  = 0u;
    void*    stubDetour = nullptr;
    uint64_t subId      = 0u;
    std::shared_ptr<std::atomic<bool>> activeFlag;
    std::string hookName;

    auto& reg = GetRegistry();
    {
        std::unique_lock<std::mutex> lock(reg.mutex);

        if (!reg.shutdownReg) {
            // Always initialize Hook BEFORE registering HookHub::Shutdown regardless
            // of whether the first HookHub attachment is Native or Custom/VTable/ICall,
            // so LIFO Sx::Shutdown() always tears down HookHub before Hook/Titanox.
            (void)Hook::Init();
            Sx::RegisterShutdownHook(&HookHub::Shutdown);
            reg.shutdownReg = true;
        }

        // Wait if another thread is mid-install or mid-teardown on this exact target key.
        for (;;) {
            auto itWait = reg.byTarget.find(tKey);
            if (itWait != reg.byTarget.end()) {
                const auto& waitingRec = itWait->second;
                if (waitingRec->installing) {
                    auto hold = waitingRec;
                    reg.stateCv.wait(lock, [&]() { return !hold->installing; });
                    continue;
                }
                if (waitingRec->tearingDown) {
                    const bool selfInSlot =
                        waitingRec->slot != nullptr &&
                        waitingRec->slot->quiescenceSlot != nullptr &&
                        waitingRec->slot->quiescenceSlot->SelfActiveCount() > 0;
                    if (!selfInSlot) {
                        auto hold = waitingRec;
                        reg.stateCv.wait(lock, [&]() {
                            auto curIt = reg.byTarget.find(tKey);
                            return curIt == reg.byTarget.end() || curIt->second.get() != hold.get();
                        });
                        continue;
                    }
                    // Self-reentrant attach while another thread initiated teardown:
                    // unlink the dying record from byTarget to avoid self-deadlock.
                    reg.byTarget.erase(itWait);
                }
            }
            break;
        }

        auto it = reg.byTarget.find(tKey);
        if (it != reg.byTarget.end() && !it->second->tearingDown) {
            existingRec = it->second;
            if (existingRec->signatureTag != params.signatureTag) {
                SX_LOG_ERROR(kLogTag, "Signature mismatch attaching to already-hooked target %p", normalizedKey);
                result.status = Status::InvalidArgument;
                return result;
            }

            subId = reg.nextSubId++;
            SubscriberRecord sub{};
            sub.id          = subId;
            sub.priority    = params.priority;
            sub.callback    = params.callback;
            sub.userData    = params.userData;
            sub.activeFlag  = std::make_shared<std::atomic<bool>>(true);
            sub.oneShotFlag = params.oneShot ? std::make_shared<std::atomic<bool>>(false) : nullptr;
            sub.onDetach    = params.onDetach;
            sub.onDetachCtx = params.onDetachCtx;

            existingRec->subscribers.push_back(sub);
            reg.subToTarget[subId] = tKey;

            auto newSnap = BuildSnapshot(existingRec->subscribers);
            existingRec->slot->pendingCleanup.store(false, std::memory_order_release);
            existingRec->slot->snapshot.store(newSnap.get(), std::memory_order_release);

            if (existingRec->activeSnapshot) {
                existingRec->retiredSnapshots.push_back(std::move(existingRec->activeSnapshot));
            }
            existingRec->activeSnapshot = std::move(newSnap);

            const bool insideOwnDetour =
                existingRec->slot->quiescenceSlot &&
                (existingRec->slot->quiescenceSlot->SelfActiveCount() > 0);
            if (!insideOwnDetour) {
                toReclaim = std::move(existingRec->retiredSnapshots);
                existingRec->retiredSnapshots.clear();
            }

            if (params.earlyOriginalSlotOut != nullptr) {
                params.earlyOriginalSlotOut->store(existingRec->slot->originalSlot.get(),
                                                   std::memory_order_release);
            }

            bool adoptedTargetTeardown = false;
            if (existingRec->onTargetTeardown == nullptr && params.onTargetTeardown != nullptr) {
                existingRec->onTargetTeardown    = params.onTargetTeardown;
                existingRec->onTargetTeardownCtx = params.onTargetTeardownCtx;
                if (existingRec->ownerTag == 0u && params.ownerTag != 0u) {
                    existingRec->ownerTag = params.ownerTag;
                }
                adoptedTargetTeardown = true;
            }

            result.subscriptionId        = subId;
            result.status                = Status::Ok;
            result.originalSlot          = existingRec->slot->originalSlot;
            result.activeFlag            = sub.activeFlag;
            result.target                = params.key;
            result.reusedExisting        = true;
            result.ownerTag              = existingRec->ownerTag;
            result.installedEngine       = existingRec->installedEngine;
            result.needsTitanoxArm       = existingRec->needsTitanoxArm;
            result.adoptedTargetTeardown = adoptedTargetTeardown;
        } else {
            auto& pool = reg.poolAlloc[params.signatureTag];
            if (!AllocateSlotIndexLocked(pool, params.poolCapacity, slotIndex)) {
                SX_LOG_WARN(kLogTag, "Signature stub pool (%zu slots) exhausted for target %p",
                            params.poolCapacity, normalizedKey);
                result.status = Status::LimitReached;
                return result;
            }

            HubSlotRuntime& slot = params.slotsBase[slotIndex];
            EnsureSlotRuntimeInitializedLocked(slot);
            slot.originalSlot->store(nullptr, std::memory_order_release);

            const uint64_t recordId = reg.nextRecordId++;
            subId      = reg.nextSubId++;
            activeFlag = std::make_shared<std::atomic<bool>>(true);

            newRec = std::make_shared<TargetRecord>();
            newRec->recordId            = recordId;
            newRec->key                 = tKey;
            newRec->signatureTag        = params.signatureTag;
            newRec->slotIndex           = slotIndex;
            newRec->slot                = &slot;
            newRec->customRemove        = params.customRemove;
            newRec->customCtx           = params.customCtx;
            newRec->ownerTag            = params.ownerTag;
            newRec->installedEngine     = params.installOpts.engine;
            newRec->needsTitanoxArm     = params.needsTitanoxArm;
            newRec->onTargetTeardown    = params.onTargetTeardown;
            newRec->onTargetTeardownCtx = params.onTargetTeardownCtx;
            newRec->installing          = true;

            SubscriberRecord sub{};
            sub.id          = subId;
            sub.priority    = params.priority;
            sub.callback    = params.callback;
            sub.userData    = params.userData;
            sub.activeFlag  = activeFlag;
            sub.oneShotFlag = params.oneShot ? std::make_shared<std::atomic<bool>>(false) : nullptr;
            sub.onDetach    = params.onDetach;
            sub.onDetachCtx = params.onDetachCtx;
            newRec->subscribers.push_back(sub);

            auto snap = BuildSnapshot(newRec->subscribers);

            // Publish runtime slot fields BEFORE installing the hook so any immediate
            // call entering Stub<slotIndex> sees a completely initialized slot!
            slot.target.store(params.armTarget, std::memory_order_release);
            slot.targetRecordId.store(recordId, std::memory_order_release);
            slot.needsTitanoxArm.store(params.needsTitanoxArm, std::memory_order_release);
            slot.pendingCleanup.store(false, std::memory_order_release);
            slot.snapshot.store(snap.get(), std::memory_order_release);
            if (params.earlyOriginalSlotOut != nullptr) {
                params.earlyOriginalSlotOut->store(slot.originalSlot.get(), std::memory_order_release);
            }

            newRec->activeSnapshot = std::move(snap);
            if (params.backing == HubBacking::Native) {
                hookName = MakeNativeHookName(normalizedKey, recordId);
                newRec->nativeHookName = hookName;
            }

            stubDetour = params.stubsTable[slotIndex];
            reg.byTarget[tKey]       = newRec;
            reg.byRecordId[recordId] = newRec;
            reg.subToTarget[subId]   = tKey;
        }
    }

    if (existingRec) {
        if (!toReclaim.empty()) {
            ReclaimSnapshotsUnlocked(existingRec, toReclaim);
        }
        return result;
    }

    // Install the underlying hook outside HubRegistry::mutex to avoid lock inversion
    // with Hook::state.mutex or VTableHook.
    Status installStatus = Status::Ok;
    if (params.backing == HubBacking::Native) {
        installStatus = Hook::Detail::InstallWithSlot(
            hookName,
            params.key,
            stubDetour,
            newRec->slot->originalSlot,
            newRec->slot->quiescenceSlot,
            params.installOpts.engine);
    } else {
        // Pre-publish known original target (if non-null) BEFORE customInstall
        // swaps MethodInfo::methodPointer or the icall table so immediate
        // concurrent hits never see a null originalSlot.
        if (params.armTarget != nullptr) {
            newRec->slot->originalSlot->store(params.armTarget, std::memory_order_release);
        }
        void* customOrig = nullptr;
        if (params.customInstall == nullptr ||
            !params.customInstall(params.customCtx, stubDetour, &customOrig)) {
            installStatus = Status::BackendFailed;
        } else {
            if (customOrig != nullptr) {
                newRec->slot->originalSlot->store(customOrig, std::memory_order_release);
                if (params.armTarget == nullptr) {
                    newRec->slot->target.store(customOrig, std::memory_order_release);
                }
            }
            installStatus = Status::Ok;
        }
    }

    if (installStatus != Status::Ok) {
        // Roll back slot and registry state cleanly on failure.
        std::lock_guard<std::mutex> lock(reg.mutex);
        newRec->installing          = false;
        newRec->onTargetTeardown    = nullptr;
        newRec->onTargetTeardownCtx = nullptr;
        activeFlag->store(false, std::memory_order_release);
        reg.subToTarget.erase(subId);
        reg.byRecordId.erase(newRec->recordId);
        auto itT = reg.byTarget.find(tKey);
        if (itT != reg.byTarget.end() && itT->second.get() == newRec.get()) {
            reg.byTarget.erase(itT);
        }

        HubSlotRuntime& slot = *newRec->slot;
        slot.snapshot.store(nullptr, std::memory_order_release);
        slot.target.store(nullptr, std::memory_order_release);
        slot.targetRecordId.store(0u, std::memory_order_release);
        slot.needsTitanoxArm.store(false, std::memory_order_release);
        slot.pendingCleanup.store(false, std::memory_order_release);
        slot.originalSlot->store(nullptr, std::memory_order_release);
        if (params.earlyOriginalSlotOut != nullptr) {
            params.earlyOriginalSlotOut->store(nullptr, std::memory_order_release);
        }

        auto& pool = reg.poolAlloc[params.signatureTag];
        if (slotIndex < 64u) {
            pool.usedMask &= ~(uint64_t{1u} << slotIndex);
        }

        reg.stateCv.notify_all();
        result.status = installStatus;
        return result;
    }

    {
        std::lock_guard<std::mutex> lock(reg.mutex);
        newRec->installing = false;
    }
    reg.stateCv.notify_all();

    result.subscriptionId        = subId;
    result.status                = Status::Ok;
    result.originalSlot          = newRec->slot->originalSlot;
    result.activeFlag            = std::move(activeFlag);
    result.target                = params.key;
    result.reusedExisting        = false;
    result.ownerTag              = newRec->ownerTag;
    result.installedEngine       = newRec->installedEngine;
    result.needsTitanoxArm       = newRec->needsTitanoxArm;
    result.adoptedTargetTeardown = (params.onTargetTeardown != nullptr);
    return result;
}

void DetachFromHub(uint64_t subscriptionId) noexcept {
    if (subscriptionId == 0u) {
        return;
    }

    std::shared_ptr<TargetRecord> rec;
    std::vector<DetachNotification> notes;
    std::vector<std::unique_ptr<ChainSnapshot>> toReclaim;
    bool needsTeardownNow = false;
    bool deferred         = false;

    SX_TRY {
        auto& reg = GetRegistry();
        {
            std::lock_guard<std::mutex> lock(reg.mutex);
            auto itSub = reg.subToTarget.find(subscriptionId);
            if (itSub == reg.subToTarget.end()) {
                return;
            }
            const TargetKey tKey = itSub->second;
            auto itRec = reg.byTarget.find(tKey);
            if (itRec == reg.byTarget.end()) {
                reg.subToTarget.erase(itSub);
                return;
            }
            rec = itRec->second;

            std::vector<uint64_t> ids{subscriptionId};
            RemoveSubscribersLocked(reg, rec, ids, notes, toReclaim, needsTeardownNow, deferred);
        }

        FireDetachNotifications(notes);

        if (needsTeardownNow) {
            TeardownTargetRecordUnlocked(rec);
        } else if (!toReclaim.empty()) {
            ReclaimSnapshotsUnlocked(rec, toReclaim);
        }
        (void)deferred;
    } SX_CATCH_ALL {
        // Never throw from noexcept RAII destructor.
    }
}

void* ResolveHubOriginalSlow(const HubSlotRuntime* slot) noexcept {
    if (slot == nullptr || !slot->originalSlot) {
        return nullptr;
    }
    return Hook::Detail::ResolveOriginalSlow(slot->originalSlot);
}

void CleanupFiredOneShots(uint64_t targetRecordId) noexcept {
    if (targetRecordId == 0u) {
        return;
    }

    std::shared_ptr<TargetRecord> rec;
    std::vector<DetachNotification> notes;
    std::vector<std::unique_ptr<ChainSnapshot>> toReclaim;
    bool needsTeardownNow = false;
    bool deferred         = false;

    SX_TRY {
        auto& reg = GetRegistry();
        {
            std::lock_guard<std::mutex> lock(reg.mutex);
            auto it = reg.byRecordId.find(targetRecordId);
            if (it == reg.byRecordId.end() || it->second->tearingDown) {
                return;
            }
            rec = it->second;

            std::vector<uint64_t> firedIds;
            for (const SubscriberRecord& s : rec->subscribers) {
                if (s.oneShotFlag && s.oneShotFlag->load(std::memory_order_acquire)) {
                    firedIds.push_back(s.id);
                }
            }
            if (firedIds.empty()) {
                return;
            }

            RemoveSubscribersLocked(reg, rec, firedIds, notes, toReclaim, needsTeardownNow, deferred);
        }

        FireDetachNotifications(notes);

        if (needsTeardownNow) {
            TeardownTargetRecordUnlocked(rec);
        } else if (!toReclaim.empty()) {
            ReclaimSnapshotsUnlocked(rec, toReclaim);
        }
        (void)deferred;
    } SX_CATCH_ALL {
    }
}

void TryFinalizeDeferredSlot(uint64_t targetRecordId) noexcept {
    if (targetRecordId == 0u) {
        return;
    }

    std::shared_ptr<TargetRecord> rec;
    bool shouldTeardown = false;

    SX_TRY {
        auto& reg = GetRegistry();
        {
            std::lock_guard<std::mutex> lock(reg.mutex);
            auto it = reg.byRecordId.find(targetRecordId);
            if (it == reg.byRecordId.end()) {
                return;
            }
            rec = it->second;
            if (!rec->tearingDown && rec->subscribers.empty()) {
                // Only finalize once the current thread has exited this slot's QuiescenceGuard.
                if (!rec->slot || !rec->slot->quiescenceSlot ||
                    rec->slot->quiescenceSlot->SelfActiveCount() == 0) {
                    rec->tearingDown = true;
                    shouldTeardown   = true;
                }
            }
        }

        if (shouldTeardown) {
            TeardownTargetRecordUnlocked(rec);
        }
    } SX_CATCH_ALL {
    }
}

} // namespace Detail

size_t HookHub::ActiveTargetCount() noexcept {
    SX_TRY {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        size_t count = 0u;
        for (const auto& [k, rec] : reg.byTarget) {
            if (rec && !rec->tearingDown && !rec->subscribers.empty()) {
                ++count;
            }
        }
        return count;
    } SX_CATCH_ALL {
        return 0u;
    }
}

size_t HookHub::ActiveSubscriberCount() noexcept {
    SX_TRY {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        size_t total = 0u;
        for (const auto& [k, rec] : reg.byTarget) {
            if (rec && !rec->tearingDown) {
                total += rec->subscribers.size();
            }
        }
        return total;
    } SX_CATCH_ALL {
        return 0u;
    }
}

size_t HookHub::SlotsSaved() noexcept {
    SX_TRY {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        size_t saved = 0u;
        for (const auto& [k, rec] : reg.byTarget) {
            if (rec && !rec->tearingDown && rec->subscribers.size() > 1u) {
                saved += (rec->subscribers.size() - 1u);
            }
        }
        return saved;
    } SX_CATCH_ALL {
        return 0u;
    }
}

bool HookHub::IsTargetHooked(void* target) noexcept {
    if (target == nullptr) {
        return false;
    }
    SX_TRY {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        const TargetKey key{Detail::HubBacking::Native, SX_STRIP_PAC(target)};
        auto it = reg.byTarget.find(key);
        return it != reg.byTarget.end() && !it->second->tearingDown && !it->second->subscribers.empty();
    } SX_CATCH_ALL {
        return false;
    }
}

size_t HookHub::SubscriberCount(void* target) noexcept {
    if (target == nullptr) {
        return 0u;
    }
    SX_TRY {
        auto& reg = GetRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        const TargetKey key{Detail::HubBacking::Native, SX_STRIP_PAC(target)};
        auto it = reg.byTarget.find(key);
        if (it == reg.byTarget.end() || it->second->tearingDown) {
            return 0u;
        }
        return it->second->subscribers.size();
    } SX_CATCH_ALL {
        return 0u;
    }
}

void HookHub::Shutdown() noexcept {
    std::vector<std::shared_ptr<TargetRecord>> records;
    std::vector<DetachNotification> notes;

    SX_TRY {
        auto& reg = GetRegistry();
        {
            std::lock_guard<std::mutex> lock(reg.mutex);
            records.reserve(reg.byRecordId.size());
            for (auto& [id, rec] : reg.byRecordId) {
                if (!rec) {
                    continue;
                }
                for (SubscriberRecord& sub : rec->subscribers) {
                    if (sub.activeFlag) {
                        sub.activeFlag->store(false, std::memory_order_release);
                    }
                    if (sub.onDetach != nullptr) {
                        notes.push_back(DetachNotification{sub.onDetach, sub.onDetachCtx});
                    }
                }
                rec->subscribers.clear();
                if (rec->slot) {
                    rec->slot->snapshot.store(nullptr, std::memory_order_release);
                }
                if (rec->activeSnapshot) {
                    rec->retiredSnapshots.push_back(std::move(rec->activeSnapshot));
                }
                if (!rec->tearingDown) {
                    rec->tearingDown = true;
                    records.push_back(rec);
                }
            }
            reg.byTarget.clear();
            reg.subToTarget.clear();
            reg.stateCv.notify_all();
        }

        FireDetachNotifications(notes);

        for (const auto& rec : records) {
            TeardownTargetRecordUnlocked(rec);
        }
    } SX_CATCH_ALL {
    }
}

} // namespace Sx::Hook
