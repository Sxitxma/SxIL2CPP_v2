#include "../../include/SxIL2CPP/Binary/ExportRecovery.hpp"

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS

#include "../../include/SxIL2CPP/Binary/XRefEngine.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Sx::Binary {

namespace Detail {

struct StringViewHash {
    using is_transparent = void;
    size_t operator()(std::string_view sv) const noexcept {
        return std::hash<std::string_view>{}(sv);
    }
};

struct ExportResolverState {
    std::atomic<uint32_t>                                             refCount{1u};
    RecoveryReport                                                    report;
    std::unordered_map<std::string, void*, StringViewHash, std::equal_to<>> table;
};

} // namespace Detail

namespace {

// -----------------------------------------------------------------------------
// Canonical IL2CPP Export Name Registry (generated from SX_IL2CPP_EXPORTS)
// -----------------------------------------------------------------------------
constexpr std::string_view kCanonicalNames[] = {
#define SX_BIN_CANON_NAME(ret, name, params) std::string_view(#name, sizeof(#name) - 1u),
    SX_IL2CPP_EXPORTS(SX_BIN_CANON_NAME, SX_BIN_CANON_NAME)
#undef SX_BIN_CANON_NAME
};

constexpr size_t kCanonicalCount = sizeof(kCanonicalNames) / sizeof(kCanonicalNames[0]);

const std::unordered_set<std::string_view>& CanonicalNameSet() {
    static const std::unordered_set<std::string_view> s = []() {
        std::unordered_set<std::string_view> set;
        set.reserve(kCanonicalCount * 2u);
        for (std::string_view nm : kCanonicalNames) {
            set.insert(nm);
        }
        return set;
    }();
    return s;
}

bool IsCanonicalIl2CppExport(std::string_view name) {
    return CanonicalNameSet().find(name) != CanonicalNameSet().end();
}

std::string_view DefaultUnityPlayerName() noexcept {
#if SX_PLATFORM_WINDOWS
    return "UnityPlayer.dll";
#elif SX_PLATFORM_ANDROID || SX_PLATFORM_LINUX
    return "libunity.so";
#elif SX_PLATFORM_IOS
    return "UnityFramework";
#else
    return {};
#endif
}

int StagePriority(RecoveryStage stage) noexcept {
    switch (stage) {
        case RecoveryStage::Stage1_ExportEnum:       return 3;
        case RecoveryStage::Stage2_UnityEngineTable: return 2;
        case RecoveryStage::Stage3_StringAnchorXRef: return 1;
        default:                                     return 0;
    }
}

bool ReadCStringNoFault(uintptr_t va, std::string& out, size_t maxLen = 128u) {
    out.clear();
    if (va < 0x1000u || maxLen == 0u) return false;

    char buf[129]{};
    const size_t cap = (std::min<size_t>)(maxLen, 128u);
    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), buf, cap)) {
        const void* nul = std::memchr(buf, '\0', cap);
        if (!nul) return false;
        const size_t len = static_cast<size_t>(static_cast<const char*>(nul) - buf);
        if (len == 0u) return false;
        out.assign(buf, len);
        return true;
    }

    // Short-tail fallback near page boundary
    for (size_t i = 0u; i < cap; ++i) {
        char c = '\0';
        if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va + i), c)) return false;
        if (c == '\0') return !out.empty();
        if (static_cast<unsigned char>(c) < 0x20u || static_cast<unsigned char>(c) > 0x7Eu) return false;
        out.push_back(c);
    }
    return false;
}

bool IsExecutableInTarget(const ImageView& targetView, uintptr_t va) noexcept {
    if (va == 0u) return false;
    const uintptr_t    clean = Platform::StripThumbBit(SX_STRIP_PAC(va));
    const SegmentView* seg   = targetView.FindSegmentContaining(clean);
    return seg != nullptr && seg->executable;
}

bool HasExportAlready(const std::vector<RecoveredExport>& exports, std::string_view name) noexcept {
    for (const RecoveredExport& e : exports) {
        if (e.name == name && e.address != nullptr) return true;
    }
    return false;
}

// Built-in engine/runtime string anchor heuristics for Stage 3 stripped recovery.
struct BuiltinAnchor {
    std::string_view exportName;
    std::string_view anchorString;
    bool             resolveCallee;
};

constexpr BuiltinAnchor kBuiltinStringAnchors[] = {
    {"il2cpp_domain_get",            "il2cpp_domain_get",                 false},
    {"il2cpp_class_from_name",       "il2cpp_class_from_name",            false},
    {"il2cpp_runtime_invoke",        "il2cpp_runtime_invoke",             false},
    {"il2cpp_thread_attach",         "il2cpp_thread_attach",              false},
    {"il2cpp_resolve_icall",         "il2cpp_resolve_icall",              false},
    {"il2cpp_get_corlib",            "il2cpp_get_corlib",                 false},
    {"il2cpp_string_new",            "il2cpp_string_new",                 false},
    {"il2cpp_runtime_invoke",        "Method must be non-null",           false},
    {"il2cpp_resolve_icall",         "Unable to find method ",            false},
    {"il2cpp_get_corlib",            "mscorlib.dll",                      false},
    {"il2cpp_domain_get_assemblies", "il2cpp_domain_get_assemblies",      false},
};

bool IsPlausibleCodeEntry(const ImageView& targetView, uintptr_t va) noexcept {
    const uintptr_t clean = Platform::StripThumbBit(SX_STRIP_PAC(va));
    if (clean == 0u) return false;

    if (targetView.Valid()) {
        const SegmentView* seg = targetView.FindSegmentContaining(clean);
        if (!seg || !seg->executable) return false;
        if (!seg->readable) {
            // XOM-protected executable page: membership in an executable segment suffices.
            return true;
        }
    }

    uint8_t bytes[4]{};
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(clean), bytes, sizeof(bytes))) {
        return false;
    }

    // Reject zero-filled padding or 0xCC (INT3) dead fill
    if (bytes[0] == 0x00u && bytes[1] == 0x00u && bytes[2] == 0x00u && bytes[3] == 0x00u) return false;
    if (bytes[0] == 0xCCu && bytes[1] == 0xCCu && bytes[2] == 0xCCu && bytes[3] == 0xCCu) return false;
    return true;
}

} // namespace

// =============================================================================
// ExportResolver Ref-Counted Functor
// =============================================================================

ExportResolver::~ExportResolver() noexcept {
    if (state_ && state_->refCount.fetch_sub(1u, std::memory_order_acq_rel) == 1u) {
        delete state_;
    }
    state_ = nullptr;
}

ExportResolver::ExportResolver(const ExportResolver& other) noexcept : state_(other.state_) {
    if (state_) {
        state_->refCount.fetch_add(1u, std::memory_order_relaxed);
    }
}

ExportResolver& ExportResolver::operator=(const ExportResolver& other) noexcept {
    if (this != &other) {
        if (other.state_) {
            other.state_->refCount.fetch_add(1u, std::memory_order_relaxed);
        }
        if (state_ && state_->refCount.fetch_sub(1u, std::memory_order_acq_rel) == 1u) {
            delete state_;
        }
        state_ = other.state_;
    }
    return *this;
}

ExportResolver::ExportResolver(ExportResolver&& other) noexcept : state_(other.state_) {
    other.state_ = nullptr;
}

ExportResolver& ExportResolver::operator=(ExportResolver&& other) noexcept {
    if (this != &other) {
        if (state_ && state_->refCount.fetch_sub(1u, std::memory_order_acq_rel) == 1u) {
            delete state_;
        }
        state_       = other.state_;
        other.state_ = nullptr;
    }
    return *this;
}

void* ExportResolver::Resolve(std::string_view symbolName) const noexcept {
    if (!state_ || symbolName.empty()) return nullptr;
    const auto it = state_->table.find(symbolName);
    return (it != state_->table.end()) ? it->second : nullptr;
}

void* ExportResolver::operator()(std::string_view symbolName) const noexcept {
    return Resolve(symbolName);
}

bool ExportResolver::Valid() const noexcept {
    return state_ != nullptr && !state_->table.empty();
}

size_t ExportResolver::ResolvedCount() const noexcept {
    return state_ ? state_->table.size() : 0u;
}

const RecoveryReport* ExportResolver::Report() const noexcept {
    return state_ ? &state_->report : nullptr;
}

// =============================================================================
// ExportRecovery Multi-Stage Pipeline
// =============================================================================

size_t ExportRecovery::Stage1_ExportTable(const Platform::ModuleHandle& mod,
                                          bool                          allowObfuscatedAffixes,
                                          std::vector<RecoveredExport>& outExports) {
    if (!mod.Valid()) return 0u;

    struct Stage1Ctx {
        bool                          allowObfuscated = true;
        std::string                   learnedPrefix;
        std::string                   learnedSuffix;
        bool                          affixLocked     = false;
        std::vector<std::pair<std::string, void*>> pendingObf;
        std::unordered_map<std::string, void*>     resolved;
    } ctx{};
    ctx.allowObfuscated = allowObfuscatedAffixes;

    (void)Platform::EnumerateExports(
        mod,
        [](std::string_view name, void* addr, void* ud) -> bool {
            if (name.empty() || !addr) return true;
            auto* c = static_cast<Stage1Ctx*>(ud);

            if (IsCanonicalIl2CppExport(name)) {
                c->resolved.emplace(std::string(name), addr);
                return true;
            }
            if (!c->allowObfuscated) return true;

            const size_t pos = name.find("il2cpp_");
            if (pos == std::string_view::npos) return true;

            if (c->affixLocked) {
                const size_t affixLen = c->learnedPrefix.size() + c->learnedSuffix.size();
                if (name.size() > affixLen &&
                    name.starts_with(c->learnedPrefix) &&
                    name.ends_with(c->learnedSuffix)) {
                    const std::string_view core = name.substr(c->learnedPrefix.size(), name.size() - affixLen);
                    if (IsCanonicalIl2CppExport(core)) {
                        c->resolved.emplace(std::string(core), addr);
                    }
                }
                return true;
            }

            // Learn prefix/suffix from unmistakable long canonical anchors
            static constexpr std::string_view kUniqueAnchors[] = {
                "il2cpp_domain_get_assemblies",
                "il2cpp_class_from_name",
                "il2cpp_runtime_invoke",
                "il2cpp_assembly_get_image",
                "il2cpp_thread_attach",
                "il2cpp_get_corlib",
            };
            const std::string_view tail = name.substr(pos);
            for (std::string_view anchor : kUniqueAnchors) {
                if (tail.starts_with(anchor)) {
                    c->learnedPrefix.assign(name.substr(0u, pos));
                    c->learnedSuffix.assign(tail.substr(anchor.size()));
                    c->affixLocked = true;
                    c->resolved.emplace(std::string(anchor), addr);
                    return true;
                }
            }

            if (c->pendingObf.size() < 2048u) {
                c->pendingObf.emplace_back(std::string(name), addr);
            }
            return true;
        },
        &ctx);

    if (ctx.affixLocked) {
        const size_t affixLen = ctx.learnedPrefix.size() + ctx.learnedSuffix.size();
        for (const auto& kv : ctx.pendingObf) {
            const std::string_view name(kv.first);
            if (name.size() > affixLen &&
                name.starts_with(ctx.learnedPrefix) &&
                name.ends_with(ctx.learnedSuffix)) {
                const std::string_view core = name.substr(ctx.learnedPrefix.size(), name.size() - affixLen);
                if (IsCanonicalIl2CppExport(core)) {
                    ctx.resolved.emplace(std::string(core), kv.second);
                }
            }
        }
    }

    size_t added = 0u;
    for (const auto& kv : ctx.resolved) {
        if (!HasExportAlready(outExports, kv.first)) {
            outExports.push_back(RecoveredExport{
                kv.first,
                kv.second,
                RecoveryStage::Stage1_ExportEnum,
                false,
            });
            ++added;
        }
    }
    return added;
}

size_t ExportRecovery::Stage2_UnityEngineTable(const ImageView&              targetView,
                                               const ImageView&              playerView,
                                               std::vector<RecoveredExport>& outExports) {
    if (!targetView.Valid() || !playerView.Valid()) return 0u;

    size_t added = 0u;
    std::string nameBuf;

    auto recordRecovered = [&](const std::string& name, uintptr_t fnVa) {
        if (fnVa == 0u || !IsExecutableInTarget(targetView, fnVa)) return;
        if (HasExportAlready(outExports, name)) return;
        outExports.push_back(RecoveredExport{
            name,
            reinterpret_cast<void*>(fnVa),
            RecoveryStage::Stage2_UnityEngineTable,
            false,
        });
        ++added;
    };

    // Strategy 2A: Probe pointer-aligned {const char* name, void* fnPtr} and
    //              {const char* name, void** fnSlot} tables in UnityPlayer's data segments.
    constexpr size_t     kPtrSize = sizeof(uintptr_t);
    constexpr size_t     kChunk   = 256u * 1024u;
    std::vector<uint8_t> buf;

    for (const SegmentView& seg : playerView.Segments()) {
        if (!seg.readable || seg.executable || seg.size < kPtrSize * 2u) continue;

        size_t offset = 0u;
        while (offset + kPtrSize * 2u <= seg.size) {
            const size_t toRead = (std::min)(kChunk, seg.size - offset);
            buf.resize(toRead);
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(seg.base + offset),
                                                buf.data(),
                                                toRead)) {
                offset += 4096u;
                continue;
            }

            const size_t ptrCount = toRead / kPtrSize;
            for (size_t i = 0u; i + 1u < ptrCount; ++i) {
                uintptr_t p0 = 0u;
                uintptr_t p1 = 0u;
                std::memcpy(&p0, buf.data() + i * kPtrSize, kPtrSize);
                std::memcpy(&p1, buf.data() + (i + 1u) * kPtrSize, kPtrSize);

                if (p0 < 0x1000u || p1 < 0x1000u) continue;
                if (!playerView.Contains(p0)) continue;

                // Quick prefix filter ("il2cpp_") before reading full C-string
                char prefix[7]{};
                if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(p0), prefix, sizeof(prefix))) {
                    continue;
                }
                if (std::memcmp(prefix, "il2cpp_", 7u) != 0) continue;

                if (!ReadCStringNoFault(p0, nameBuf) || !IsCanonicalIl2CppExport(nameBuf)) {
                    continue;
                }

                // Case 1: Direct { const char* name, void* fnPtr } entry pointing into targetView exec
                if (IsExecutableInTarget(targetView, p1)) {
                    recordRecovered(nameBuf, p1);
                    ++i; // Skip paired value slot
                    continue;
                }

                // Case 2: Indirect { const char* name, void** globalSlot } entry into playerView data
                if (const SegmentView* slotSeg = playerView.FindSegmentContaining(p1);
                    slotSeg && slotSeg->readable && !slotSeg->executable) {
                    uintptr_t indirectFn = 0u;
                    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(p1), indirectFn) &&
                        IsExecutableInTarget(targetView, indirectFn)) {
                        recordRecovered(nameBuf, indirectFn);
                        ++i;
                    }
                }
            }

            if (offset + toRead >= seg.size) break;
            offset += (toRead > kPtrSize) ? (toRead - kPtrSize) : toRead;
        }
    }

    // Strategy 2B: Code-level UnityPlayer IL2CPP loader XRef pairing:
    //   LEA/ADRP "il2cpp_*"  ...  CALL GetProcAddress/dlsym  ...  MOV/STR [g_slot], rax
    // Pair each "il2cpp_*" string DataRef with the nearest writable-data DataRef within +48B
    // whose stored pointer resolves inside targetView's executable segments!
    const bool hasPlayerExec = !playerView.ExecutableSegments().empty();
    if (hasPlayerExec) {
        const XRefEngine playerXRefs = XRefEngine::Build(playerView, nullptr);
        if (playerXRefs.Valid() && playerXRefs.DataXRefCount() > 0u) {
            // Collect all DataRefs sorted by fromVa for fast +[1..48]B forward window lookup
            std::vector<XRef> allDataBySource;
            for (const SegmentView& seg : playerView.Segments()) {
                if (!seg.readable || seg.executable) continue;
                const auto segRefs = playerXRefs.FindDataRefsInRange(seg.base, seg.End());
                allDataBySource.insert(allDataBySource.end(), segRefs.begin(), segRefs.end());
            }
            std::sort(allDataBySource.begin(), allDataBySource.end(),
                      [](const XRef& a, const XRef& b) noexcept {
                          return a.fromVa < b.fromVa;
                      });

            for (size_t i = 0u; i < allDataBySource.size(); ++i) {
                const XRef& strRef = allDataBySource[i];
                char prefix[7]{};
                if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(strRef.targetVa),
                                                    prefix, sizeof(prefix)) ||
                    std::memcmp(prefix, "il2cpp_", 7u) != 0) {
                    continue;
                }
                if (!ReadCStringNoFault(strRef.targetVa, nameBuf) ||
                    !IsCanonicalIl2CppExport(nameBuf) ||
                    HasExportAlready(outExports, nameBuf)) {
                    continue;
                }

                for (size_t j = i + 1u; j < allDataBySource.size(); ++j) {
                    const XRef& nextRef = allDataBySource[j];
                    if (nextRef.fromVa <= strRef.fromVa) continue;
                    if (nextRef.fromVa - strRef.fromVa > 48u) break;

                    const SegmentView* slotSeg = playerView.FindSegmentContaining(nextRef.targetVa);
                    if (!slotSeg || !slotSeg->readable || !slotSeg->writable || slotSeg->executable) {
                        continue;
                    }
                    uintptr_t fnVa = 0u;
                    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(nextRef.targetVa), fnVa) &&
                        IsExecutableInTarget(targetView, fnVa)) {
                        recordRecovered(nameBuf, fnVa);
                        break;
                    }
                }
            }
        }
    }

    return added;
}

size_t ExportRecovery::Stage3_StringAnchorXRef(const ImageView&                     targetView,
                                               const FunctionIndex*                 fnIdx,
                                               const XRefEngine*                    xrefs,
                                               const std::vector<StringAnchorRule>& extraRules,
                                               std::vector<RecoveredExport>&        outExports) {
    if (!targetView.Valid()) return 0u;

    FunctionIndex localFnIdx;
    if (!fnIdx) {
        localFnIdx = FunctionIndex::Build(targetView, false);
        fnIdx      = &localFnIdx;
    }

    XRefEngine localXRefs;
    if (!xrefs) {
        localXRefs = XRefEngine::Build(targetView, fnIdx);
        xrefs      = &localXRefs;
    }
    if (!xrefs->Valid()) return 0u;

    size_t added = 0u;

    auto applyRule = [&](std::string_view exportName, std::string_view anchorStr, bool resolveCallee) {
        if (exportName.empty() || anchorStr.empty()) return;
        if (HasExportAlready(outExports, exportName)) return;

        const std::vector<XRef> refs = xrefs->FindXRefsToString(anchorStr, nullptr);
        for (const XRef& ref : refs) {
            uintptr_t candidateVa = 0u;

            if (resolveCallee) {
                const FunctionRange fn = fnIdx->FindContaining(ref.fromVa);
                const uintptr_t     winEnd =
                    fn.Valid() ? (std::min)(fn.end, ref.fromVa + 64u) : (ref.fromVa + 64u);
                const std::vector<uintptr_t> callees =
                    xrefs->FindCalleesOf(FunctionRange{ref.fromVa, winEnd});
                for (uintptr_t callee : callees) {
                    if (IsExecutableInTarget(targetView, callee)) {
                        candidateVa = callee;
                        break;
                    }
                }
            } else {
                if (ref.fromFuncVa != 0u) {
                    candidateVa = ref.fromFuncVa;
                } else {
                    const FunctionRange fn = fnIdx->FindContaining(ref.fromVa);
                    candidateVa            = fn.Valid() ? fn.start : ref.fromVa;
                }
            }

            if (candidateVa != 0u && IsExecutableInTarget(targetView, candidateVa)) {
                outExports.push_back(RecoveredExport{
                    std::string(exportName),
                    reinterpret_cast<void*>(candidateVa),
                    RecoveryStage::Stage3_StringAnchorXRef,
                    false,
                });
                ++added;
                return;
            }
        }
    };

    // Caller-supplied rules run first (highest priority)
    for (const StringAnchorRule& rule : extraRules) {
        applyRule(rule.exportName, rule.anchorString, rule.resolveCallee);
    }

    // Built-in engine error/string anchors
    for (const BuiltinAnchor& rule : kBuiltinStringAnchors) {
        applyRule(rule.exportName, rule.anchorString, rule.resolveCallee);
    }

    return added;
}

bool ExportRecovery::Stage4_VerifyResolved(const ImageView&              targetView,
                                           std::vector<RecoveredExport>& inOutExports,
                                           size_t*                       outRejected) {
    size_t rejected = 0u;

    // 1. Deduplicate by export name, preferring higher-confidence recovery stage.
    std::unordered_map<std::string, RecoveredExport> bestByName;
    bestByName.reserve(inOutExports.size());

    for (const RecoveredExport& cand : inOutExports) {
        if (cand.name.empty() || cand.address == nullptr) {
            ++rejected;
            continue;
        }
        auto it = bestByName.find(cand.name);
        if (it == bestByName.end()) {
            bestByName.emplace(cand.name, cand);
        } else if (StagePriority(cand.stage) > StagePriority(it->second.stage)) {
            it->second = cand;
        }
    }

    // 2. Validate executable-segment membership, readable code entry sanity, and collision guard.
    FunctionIndex verifyFnIdx;
    if (targetView.Valid()) {
        verifyFnIdx = FunctionIndex::Build(targetView, false);
    }

    std::vector<RecoveredExport> candidates;
    candidates.reserve(bestByName.size());
    for (auto& kv : bestByName) {
        candidates.push_back(std::move(kv.second));
    }

    // Sort highest-confidence first so Stage 1/2 entries win any address-collision tiebreak.
    std::sort(candidates.begin(), candidates.end(),
              [](const RecoveredExport& a, const RecoveredExport& b) noexcept {
                  const int pa = StagePriority(a.stage);
                  const int pb = StagePriority(b.stage);
                  if (pa != pb) return pa > pb;
                  return a.name < b.name;
              });

    std::unordered_set<uintptr_t> claimedStage3NonThunkAddrs;
    std::vector<RecoveredExport>  verified;
    verified.reserve(candidates.size());

    for (RecoveredExport& e : candidates) {
        const uintptr_t va = Platform::StripThumbBit(SX_STRIP_PAC(reinterpret_cast<uintptr_t>(e.address)));
        if (!IsPlausibleCodeEntry(targetView, va)) {
            ++rejected;
            continue;
        }

        // Guard against heuristic Stage 3 falsely mapping two distinct exports to the same non-thunk body
        if (e.stage == RecoveryStage::Stage3_StringAnchorXRef && !verifyFnIdx.IsLikelyThunk(va)) {
            if (!claimedStage3NonThunkAddrs.insert(va).second) {
                ++rejected;
                continue;
            }
        }

        e.verified = true;
        verified.push_back(std::move(e));
    }

    inOutExports = std::move(verified);
    if (outRejected) {
        *outRejected = rejected;
    }
    return !inOutExports.empty();
}

RecoveryReport ExportRecovery::Recover(const RecoveryOptions& opts) {
    RecoveryReport report{};

    Platform::ModuleHandle targetMod = opts.targetModule;
    if (!targetMod.Valid() && !opts.targetModuleName.empty()) {
        targetMod = Platform::GetLoadedModule(opts.targetModuleName);
    }

    ImageView ownedTargetView;
    const ImageView* targetView = opts.targetImageView;
    if (!targetView && targetMod.Valid()) {
        ownedTargetView = ImageView::FromModule(targetMod);
        if (ownedTargetView.Valid()) {
            targetView = &ownedTargetView;
        }
    }

    // Stage 1: Export table enumeration + obfuscated affix learner
    if (opts.enableStage1ExportEnum && targetMod.Valid()) {
        report.stage1Count = Stage1_ExportTable(targetMod, opts.allowObfuscatedAffixes, report.exports);
    }

    // Stage 2: UnityPlayer.dll / libunity.so / UnityFramework table probing
    if (opts.enableStage2UnityTable && targetView != nullptr && targetView->Valid()) {
        ImageView ownedPlayerView;
        const ImageView* playerView = opts.playerImageView;
        if (!playerView) {
            Platform::ModuleHandle playerMod = opts.unityPlayerModule;
            if (!playerMod.Valid()) {
                const std::string_view pName =
                    opts.unityPlayerName.empty() ? DefaultUnityPlayerName() : opts.unityPlayerName;
                if (!pName.empty()) {
                    playerMod = Platform::GetLoadedModule(pName);
                }
            }
            if (playerMod.Valid() && Platform::GetModuleBase(playerMod) != targetView->Base()) {
                ownedPlayerView = ImageView::FromModule(playerMod);
                if (ownedPlayerView.Valid()) {
                    playerView = &ownedPlayerView;
                }
            }
        }
        if (playerView != nullptr && playerView->Valid()) {
            report.stage2Count = Stage2_UnityEngineTable(*targetView, *playerView, report.exports);
        }
    }

    // Stage 3: String-anchor XRef recovery
    if (opts.enableStage3StringXRef && targetView != nullptr && targetView->Valid()) {
        const FunctionIndex fnIdx = FunctionIndex::Build(*targetView, false);
        const XRefEngine    xrefs = XRefEngine::Build(*targetView, &fnIdx);
        report.stage3Count = Stage3_StringAnchorXRef(
            *targetView, &fnIdx, &xrefs, opts.extraStringAnchors, report.exports);
    }

    // Stage 4: Self-verification
    if (opts.enableStage4Verify) {
        const ImageView emptyView{};
        const ImageView& verifyTarget = targetView ? *targetView : emptyView;
        report.verified      = Stage4_VerifyResolved(verifyTarget, report.exports, &report.rejectedCount);
        report.verifiedCount = report.exports.size();
    } else {
        report.verifiedCount = 0u;
        report.verified      = !report.exports.empty();
    }

    report.totalResolved = report.exports.size();
    return report;
}

ExportResolver ExportRecovery::BuildResolver(const RecoveryOptions& opts) {
    RecoveryReport report = Recover(opts);
    if (report.exports.empty()) {
        return {};
    }

    auto* st = new Detail::ExportResolverState();
    st->table.reserve(report.exports.size() * 2u);
    for (const RecoveredExport& e : report.exports) {
        if (!e.name.empty() && e.address != nullptr) {
            st->table.emplace(e.name, e.address);
        }
    }
    st->report = std::move(report);
    return ExportResolver(st);
}

} // namespace Sx::Binary

#else // !(defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS)

namespace Sx::Binary::Detail {
void DisabledBinaryExportRecoveryAnchor() noexcept {}
} // namespace Sx::Binary::Detail

#endif
