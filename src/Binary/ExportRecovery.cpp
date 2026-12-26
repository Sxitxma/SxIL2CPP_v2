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

// Built-in unambiguous engine/runtime diagnostic string anchor heuristics for Stage 3 stripped recovery.
// Each built-in anchor requires exact NUL-terminated string matching AND unique single-function attribution.
struct BuiltinAnchor {
    std::string_view exportName;
    std::string_view anchorString;
    bool             resolveCallee;
};

constexpr BuiltinAnchor kBuiltinStringAnchors[] = {
    {"il2cpp_resolve_icall", "Unable to find method ", false},
};

inline void* MakeCallableCodePtr(uintptr_t va) noexcept {
    if (va == 0u) return nullptr;
    return SX_SIGN_PAC_FN(reinterpret_cast<void*>(va));
}

// Finds exact NUL-terminated C-strings in readable data segments (bounded at start by NUL or segment start,
// and terminated immediately by NUL) so substring collisions never misattribute exports.
std::vector<uintptr_t> FindExactCStringAddresses(const ImageView& view, std::string_view exact) {
    std::vector<uintptr_t> addrs;
    if (!view.Valid() || exact.empty()) return addrs;

    constexpr size_t     kChunk    = 256u * 1024u;
    constexpr size_t     kPageSize = 4096u;
    const size_t         needLen   = exact.size() + 1u; // include trailing '\0'
    const size_t         overlap   = needLen;
    std::vector<uint8_t> buf(kChunk);

    auto scanSpan = [&](const uint8_t* data, size_t len, uintptr_t spanVa, bool atSegStart) {
        if (len < needLen) return;
        const std::string_view sv(reinterpret_cast<const char*>(data), len);
        size_t                 pos = sv.find(exact);
        while (pos != std::string_view::npos) {
            const bool hasTrailingNul = (pos + exact.size() < len) && (data[pos + exact.size()] == 0u);
            const bool atBoundary     = (pos == 0u) ? atSegStart : (data[pos - 1u] == 0u);
            if (hasTrailingNul && atBoundary) {
                addrs.push_back(spanVa + pos);
            }
            pos = sv.find(exact, pos + 1u);
        }
    };

    for (const SegmentView& seg : view.Segments()) {
        if (!seg.readable || seg.executable || seg.size < needLen) continue;

        size_t offset = 0u;
        while (offset < seg.size) {
            const size_t    toRead = (std::min)(kChunk, seg.size - offset);
            const uintptr_t va     = seg.base + offset;

            if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), buf.data(), toRead)) {
                scanSpan(buf.data(), toRead, va, offset == 0u);
            } else {
                size_t pageOff  = 0u;
                size_t runStart = 0u;
                size_t runLen   = 0u;
                while (pageOff < toRead) {
                    const size_t pageLen = (std::min)(kPageSize, toRead - pageOff);
                    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va + pageOff),
                                                       buf.data() + runLen,
                                                       pageLen)) {
                        if (runLen == 0u) runStart = pageOff;
                        runLen += pageLen;
                    } else if (runLen > 0u) {
                        scanSpan(buf.data(), runLen, va + runStart, (offset == 0u && runStart == 0u));
                        runLen = 0u;
                    }
                    pageOff += pageLen;
                }
                if (runLen > 0u) {
                    scanSpan(buf.data(), runLen, va + runStart, (offset == 0u && runStart == 0u));
                }
            }

            if (offset + toRead >= seg.size) break;
            offset += (toRead > overlap) ? (toRead - overlap) : toRead;
        }
    }

    std::sort(addrs.begin(), addrs.end());
    addrs.erase(std::unique(addrs.begin(), addrs.end()), addrs.end());
    return addrs;
}

// Finds the exact first outgoing call target after `afterVa` within `(afterVa, winEnd)`
// in instruction-address (`fromVa`) order using binary narrowing over FindCalleesOf.
uintptr_t FindFirstCalleeInWindow(const ImageView&  targetView,
                                  const XRefEngine& xrefs,
                                  uintptr_t         afterVa,
                                  uintptr_t         winEnd) {
    if (winEnd <= afterVa + 1u) return 0u;
    const uintptr_t startVa = afterVa + 1u;

    std::vector<uintptr_t> initial = xrefs.FindCalleesOf(FunctionRange{startVa, winEnd});
    if (initial.empty()) return 0u;

    uintptr_t lo = startVa + 1u;
    uintptr_t hi = winEnd;
    while (lo < hi) {
        const uintptr_t mid = lo + (hi - lo) / 2u;
        if (!xrefs.FindCalleesOf(FunctionRange{startVa, mid}).empty()) {
            hi = mid;
        } else {
            lo = mid + 1u;
        }
    }

    const std::vector<uintptr_t> firstSite = xrefs.FindCalleesOf(FunctionRange{startVa, lo});
    for (uintptr_t callee : firstSite) {
        if (IsExecutableInTarget(targetView, callee)) {
            return callee;
        }
    }
    for (uintptr_t callee : initial) {
        if (IsExecutableInTarget(targetView, callee)) {
            return callee;
        }
    }
    return 0u;
}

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
#if defined(__cpp_lib_generic_unordered_lookup) && __cpp_lib_generic_unordered_lookup >= 201811L
    const auto it = state_->table.find(symbolName);
#else
    const auto it = state_->table.find(std::string(symbolName));
#endif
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

            // Learn prefix/suffix from unmistakable longest-matching canonical anchors.
            // Ensure no longer canonical export in kCanonicalNames shares `anchor` as a prefix
            // (e.g. "il2cpp_runtime_invoke_convert_args" vs "il2cpp_runtime_invoke").
            static constexpr std::string_view kUniqueAnchors[] = {
                "il2cpp_domain_get_assemblies",
                "il2cpp_runtime_invoke_convert_args",
                "il2cpp_assembly_get_image",
                "il2cpp_class_from_name",
                "il2cpp_runtime_invoke",
                "il2cpp_thread_attach",
                "il2cpp_get_corlib",
            };
            const std::string_view tail = name.substr(pos);
            for (std::string_view anchor : kUniqueAnchors) {
                if (!tail.starts_with(anchor)) continue;

                bool collidesWithLongerCanonical = false;
                for (std::string_view canon : kCanonicalNames) {
                    if (canon.size() > anchor.size() &&
                        canon.starts_with(anchor) &&
                        tail.starts_with(canon)) {
                        collidesWithLongerCanonical = true;
                        break;
                    }
                }
                if (collidesWithLongerCanonical) continue;

                c->learnedPrefix.assign(name.substr(0u, pos));
                c->learnedSuffix.assign(tail.substr(anchor.size()));
                c->affixLocked = true;
                c->resolved.emplace(std::string(anchor), addr);
                return true;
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
                SX_SIGN_PAC_FN(kv.second),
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
            MakeCallableCodePtr(fnVa),
            RecoveryStage::Stage2_UnityEngineTable,
            false,
        });
        ++added;
    };

    // Strategy 2A: Probe pointer-aligned {const char* name, void* fnPtr} and
    //              {const char* name, void** fnSlot} tables in UnityPlayer's data segments.
    constexpr size_t     kPtrSize  = sizeof(uintptr_t);
    constexpr size_t     kChunk    = 256u * 1024u;
    constexpr size_t     kPageSize = 4096u;
    std::vector<uint8_t> buf(kChunk);

    auto probePointerTableSpan = [&](const uint8_t* spanData, size_t spanLen) {
        const size_t ptrCount = spanLen / kPtrSize;
        for (size_t i = 0u; i + 1u < ptrCount; ++i) {
            uintptr_t p0 = 0u;
            uintptr_t p1 = 0u;
            std::memcpy(&p0, spanData + i * kPtrSize, kPtrSize);
            std::memcpy(&p1, spanData + (i + 1u) * kPtrSize, kPtrSize);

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
    };

    for (const SegmentView& seg : playerView.Segments()) {
        if (!seg.readable || seg.executable || seg.size < kPtrSize * 2u) continue;

        size_t offset = 0u;
        while (offset + kPtrSize * 2u <= seg.size) {
            const size_t toRead = (std::min)(kChunk, seg.size - offset);
            if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(seg.base + offset),
                                               buf.data(),
                                               toRead)) {
                probePointerTableSpan(buf.data(), toRead);
            } else {
                // Page-granularity coalesced fallback so an unmapped tail page never skips
                // up to 252 KiB of valid readable UnityPlayer .data pages before it.
                size_t pageOff = 0u;
                size_t runLen  = 0u;
                while (pageOff < toRead) {
                    const size_t pageLen = (std::min)(kPageSize, toRead - pageOff);
                    if (Platform::SafeMem::ReadNoFault(
                            reinterpret_cast<const void*>(seg.base + offset + pageOff),
                            buf.data() + runLen,
                            pageLen)) {
                        runLen += pageLen;
                    } else if (runLen > 0u) {
                        probePointerTableSpan(buf.data(), runLen);
                        runLen = 0u;
                    }
                    pageOff += pageLen;
                }
                if (runLen > 0u) {
                    probePointerTableSpan(buf.data(), runLen);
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

    auto applyRule = [&](std::string_view exportName,
                         std::string_view anchorStr,
                         bool             resolveCallee,
                         bool             requireExactUnique) {
        if (exportName.empty() || anchorStr.empty()) return;
        if (HasExportAlready(outExports, exportName)) return;

        std::vector<XRef> refs;
        if (requireExactUnique) {
            const std::vector<uintptr_t> exactStrs = FindExactCStringAddresses(targetView, anchorStr);
            for (uintptr_t strVa : exactStrs) {
                const std::vector<XRef> hits = xrefs->FindDataRefsTo(strVa);
                refs.insert(refs.end(), hits.begin(), hits.end());
            }
        } else {
            refs = xrefs->FindXRefsToString(anchorStr, nullptr);
        }
        if (refs.empty()) return;

        uintptr_t resolvedVa = 0u;
        for (const XRef& ref : refs) {
            uintptr_t candidateVa = 0u;

            if (resolveCallee) {
                const FunctionRange fn = fnIdx->FindContaining(ref.fromVa);
                const uintptr_t     maxWin =
                    (ref.fromVa <= (std::numeric_limits<uintptr_t>::max)() - 64u)
                        ? (ref.fromVa + 64u)
                        : (std::numeric_limits<uintptr_t>::max)();
                const uintptr_t winEnd = fn.Valid() ? (std::min)(fn.end, maxWin) : maxWin;
                candidateVa            = FindFirstCalleeInWindow(targetView, *xrefs, ref.fromVa, winEnd);
            } else {
                // Never fall back to mid-function `ref.fromVa` when unwind boundaries are unavailable!
                if (ref.fromFuncVa != 0u) {
                    candidateVa = ref.fromFuncVa;
                } else {
                    const FunctionRange fn = fnIdx->FindContaining(ref.fromVa);
                    candidateVa            = fn.Valid() ? fn.start : 0u;
                }
            }

            if (candidateVa == 0u || !IsExecutableInTarget(targetView, candidateVa)) {
                continue;
            }

            if (!requireExactUnique) {
                resolvedVa = candidateVa;
                break;
            }
            if (resolvedVa == 0u) {
                resolvedVa = candidateVa;
            } else if (resolvedVa != candidateVa) {
                // Built-in anchor is referenced by multiple distinct functions -> ambiguous, reject!
                return;
            }
        }

        if (resolvedVa != 0u) {
            outExports.push_back(RecoveredExport{
                std::string(exportName),
                MakeCallableCodePtr(resolvedVa),
                RecoveryStage::Stage3_StringAnchorXRef,
                false,
            });
            ++added;
        }
    };

    // Caller-supplied rules run first (highest priority)
    for (const StringAnchorRule& rule : extraRules) {
        applyRule(rule.exportName, rule.anchorString, rule.resolveCallee, false);
    }

    // Built-in engine error/string anchors (strictly exact NUL-terminated + unique function)
    for (const BuiltinAnchor& rule : kBuiltinStringAnchors) {
        applyRule(rule.exportName, rule.anchorString, rule.resolveCallee, true);
    }

    return added;
}

namespace {

bool VerifyResolvedImpl(const ImageView&              targetView,
                        const FunctionIndex*          prebuiltFnIdx,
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
    FunctionIndex        localFnIdx;
    const FunctionIndex* verifyFnIdx = prebuiltFnIdx;
    if (!verifyFnIdx && targetView.Valid()) {
        localFnIdx  = FunctionIndex::Build(targetView, false);
        verifyFnIdx = &localFnIdx;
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
        const bool isThunk = verifyFnIdx ? verifyFnIdx->IsLikelyThunk(va) : false;
        if (e.stage == RecoveryStage::Stage3_StringAnchorXRef && !isThunk) {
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

} // namespace

bool ExportRecovery::Stage4_VerifyResolved(const ImageView&              targetView,
                                           std::vector<RecoveredExport>& inOutExports,
                                           size_t*                       outRejected) {
    return VerifyResolvedImpl(targetView, nullptr, inOutExports, outRejected);
}

RecoveryReport ExportRecovery::Recover(const RecoveryOptions& opts) {
    RecoveryReport report{};

    Platform::ModuleHandle targetMod = opts.targetModule;
    if (!targetMod.Valid() && !opts.targetModuleName.empty()) {
        targetMod = Platform::GetLoadedModule(opts.targetModuleName);
    }

    // Stage 1: Export table enumeration + obfuscated affix learner
    if (opts.enableStage1ExportEnum && targetMod.Valid()) {
        report.stage1Count = Stage1_ExportTable(targetMod, opts.allowObfuscatedAffixes, report.exports);
    }

    const bool allCanonicalResolved = (report.stage1Count >= CanonicalNameSet().size());

    ImageView        ownedTargetView;
    const ImageView* targetView = opts.targetImageView;
    auto ensureTargetView = [&]() -> const ImageView* {
        if (!targetView && targetMod.Valid()) {
            ownedTargetView = ImageView::FromModule(targetMod);
            if (ownedTargetView.Valid()) {
                targetView = &ownedTargetView;
            }
        }
        return targetView;
    };

    // Stage 2: UnityPlayer.dll / libunity.so / UnityFramework table probing (skip if Stage 1 got everything)
    if (opts.enableStage2UnityTable && !allCanonicalResolved) {
        if (const ImageView* tv = ensureTargetView(); tv != nullptr && tv->Valid()) {
            ImageView        ownedPlayerView;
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
                if (playerMod.Valid() && Platform::GetModuleBase(playerMod) != tv->Base()) {
                    ownedPlayerView = ImageView::FromModule(playerMod);
                    if (ownedPlayerView.Valid()) {
                        playerView = &ownedPlayerView;
                    }
                }
            }
            if (playerView != nullptr && playerView->Valid()) {
                report.stage2Count = Stage2_UnityEngineTable(*tv, *playerView, report.exports);
            }
        }
    }

    // Stage 3: String-anchor XRef recovery (only build XRefEngine when unresolved anchor rules remain)
    FunctionIndex sharedFnIdx;
    bool          hasSharedFnIdx = false;
    if (opts.enableStage3StringXRef && !allCanonicalResolved) {
        bool anyRulePending = false;
        for (const StringAnchorRule& r : opts.extraStringAnchors) {
            if (!r.exportName.empty() && !HasExportAlready(report.exports, r.exportName)) {
                anyRulePending = true;
                break;
            }
        }
        if (!anyRulePending) {
            for (const BuiltinAnchor& r : kBuiltinStringAnchors) {
                if (!HasExportAlready(report.exports, r.exportName)) {
                    anyRulePending = true;
                    break;
                }
            }
        }

        if (anyRulePending) {
            if (const ImageView* tv = ensureTargetView(); tv != nullptr && tv->Valid()) {
                sharedFnIdx    = FunctionIndex::Build(*tv, false);
                hasSharedFnIdx = true;
                const XRefEngine xrefs = XRefEngine::Build(*tv, &sharedFnIdx);
                report.stage3Count     = Stage3_StringAnchorXRef(
                    *tv, &sharedFnIdx, &xrefs, opts.extraStringAnchors, report.exports);
            }
        }
    }

    // Stage 4: Self-verification (reuses sharedFnIdx when already built)
    if (opts.enableStage4Verify && !report.exports.empty()) {
        const ImageView  emptyView{};
        const ImageView* tv           = ensureTargetView();
        const ImageView& verifyTarget = tv ? *tv : emptyView;
        report.verified      = VerifyResolvedImpl(
            verifyTarget, hasSharedFnIdx ? &sharedFnIdx : nullptr, report.exports, &report.rejectedCount);
        report.verifiedCount = report.exports.size();
    } else if (opts.enableStage4Verify) {
        report.verified      = false;
        report.verifiedCount = 0u;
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
