#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace Sx {

namespace {

Exports               g_exports{};
std::atomic<uint32_t> g_exportEpoch{1u};

enum ExportSlot : size_t {
#define SX_EXPORT_ENUM(ret, name, params) kSlot_##name,
    SX_IL2CPP_EXPORTS(SX_EXPORT_ENUM, SX_EXPORT_ENUM)
#undef SX_EXPORT_ENUM
    kExportCount
};

struct ExportMeta {
    std::string_view name;
    bool             required;
};

constexpr ExportMeta kExportMetas[kExportCount] = {
#define SX_META_REQ(ret, name, params) {std::string_view(#name, sizeof(#name) - 1u), true},
#define SX_META_OPT(ret, name, params) {std::string_view(#name, sizeof(#name) - 1u), false},
    SX_IL2CPP_EXPORTS(SX_META_REQ, SX_META_OPT)
#undef SX_META_REQ
#undef SX_META_OPT
};

// Fixed-size, zero-allocation O(1) lookup table for canonical IL2CPP export names.
struct CanonicalExportIndex {
    static constexpr size_t   kBuckets = 512u;
    static constexpr uint16_t kEmpty   = 0xFFFFu;

    uint16_t buckets[kBuckets]{};

    static constexpr uint32_t Hash(std::string_view s) noexcept {
        uint32_t h = 2166136261u;
        for (char c : s) {
            h ^= static_cast<unsigned char>(c);
            h *= 16777619u;
        }
        return h;
    }

    CanonicalExportIndex() noexcept {
        for (uint16_t& b : buckets) {
            b = kEmpty;
        }
        for (size_t i = 0u; i < kExportCount; ++i) {
            size_t slot = static_cast<size_t>(Hash(kExportMetas[i].name)) & (kBuckets - 1u);
            while (buckets[slot] != kEmpty) {
                slot = (slot + 1u) & (kBuckets - 1u);
            }
            buckets[slot] = static_cast<uint16_t>(i);
        }
    }

    [[nodiscard]] size_t Find(std::string_view name) const noexcept {
        size_t slot = static_cast<size_t>(Hash(name)) & (kBuckets - 1u);
        while (buckets[slot] != kEmpty) {
            const size_t idx = buckets[slot];
            if (kExportMetas[idx].name == name) {
                return idx;
            }
            slot = (slot + 1u) & (kBuckets - 1u);
        }
        return kExportCount;
    }
};

const CanonicalExportIndex& ExportIndex() noexcept {
    static const CanonicalExportIndex index;
    return index;
}

struct AnchorDesc {
    std::string_view name;
    size_t           slot;
    bool             uniqueAnchor; // Not a prefix of any other canonical IL2CPP export name
};

// Ordered longest-first so "il2cpp_domain_get_assemblies" always matches before "il2cpp_domain_get".
constexpr AnchorDesc kAnchors[] = {
    {"il2cpp_property_get_get_method", kSlot_il2cpp_property_get_get_method, true},
    {"il2cpp_method_get_return_type",  kSlot_il2cpp_method_get_return_type,  true},
    {"il2cpp_domain_get_assemblies",   kSlot_il2cpp_domain_get_assemblies,   true},
    {"il2cpp_image_get_class_count",   kSlot_il2cpp_image_get_class_count,   true},
    {"il2cpp_gchandle_get_target",     kSlot_il2cpp_gchandle_get_target,     true},
    {"il2cpp_assembly_get_image",      kSlot_il2cpp_assembly_get_image,      true},
    {"il2cpp_field_get_offset",        kSlot_il2cpp_field_get_offset,        true},
    {"il2cpp_class_from_name",         kSlot_il2cpp_class_from_name,         true},
    {"il2cpp_thread_attach",           kSlot_il2cpp_thread_attach,           true},
    {"il2cpp_get_corlib",              kSlot_il2cpp_get_corlib,              true},
    {"il2cpp_domain_get",              kSlot_il2cpp_domain_get,              false},
};

struct AffixVote {
    std::string prefix;
    std::string suffix;
    uint32_t    votes             = 0u;
    bool        hasUniqueAnchor   = false;
};

struct BufferedCandidate {
    size_t nameOff = 0u;
    size_t nameLen = 0u;
    void*  addr    = nullptr;
};

struct SinglePassRecoveryCtx {
    const CanonicalExportIndex* index           = nullptr;
    void**                      resolved        = nullptr;
    bool                        allowObfuscated = false;

    bool                        affixLocked     = false;
    std::string                 learnedPrefix;
    std::string                 learnedSuffix;

    std::vector<AffixVote>         votes;
    std::vector<BufferedCandidate> buffered;
    std::string                    nameArena;

    size_t exactRecovered = 0u;
    size_t affixRecovered = 0u;

    static constexpr size_t kMaxVotes            = 16u;
    static constexpr size_t kMaxBufferedEntries  = 2048u;
    static constexpr size_t kMaxBufferedArenaLen = 256u * 1024u;

    bool TryApplyLearnedAffix(std::string_view symName, void* addr) noexcept {
        const size_t affixLen = learnedPrefix.size() + learnedSuffix.size();
        if (symName.size() <= affixLen) {
            return false;
        }
        if (!learnedPrefix.empty() && !symName.starts_with(learnedPrefix)) {
            return false;
        }
        if (!learnedSuffix.empty() && !symName.ends_with(learnedSuffix)) {
            return false;
        }

        const std::string_view core = symName.substr(
            learnedPrefix.size(), symName.size() - affixLen);
        const size_t idx = index->Find(core);
        if (idx < kExportCount) {
            if (resolved[idx] == nullptr) {
                resolved[idx] = addr;
                ++affixRecovered;
            }
            return true;
        }
        return false;
    }

    void ReplayBufferedWithLearnedAffix() noexcept {
        for (const BufferedCandidate& c : buffered) {
            const std::string_view symName(nameArena.data() + c.nameOff, c.nameLen);
            (void)TryApplyLearnedAffix(symName, c.addr);
        }
        buffered.clear();
        nameArena.clear();
    }

    void LockAffix(std::string_view prefix, std::string_view suffix) noexcept {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
#endif
            learnedPrefix.assign(prefix);
            learnedSuffix.assign(suffix);
            affixLocked = true;
            ReplayBufferedWithLearnedAffix();
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        } catch (...) {
            affixLocked = false;
        }
#endif
    }

    void RecordAnchorVote(std::string_view prefix, std::string_view suffix, bool isUnique) noexcept {
        for (AffixVote& v : votes) {
            if (v.prefix == prefix && v.suffix == suffix) {
                ++v.votes;
                v.hasUniqueAnchor = v.hasUniqueAnchor || isUnique;
                if (v.votes >= 2u && v.hasUniqueAnchor) {
                    LockAffix(prefix, suffix);
                }
                return;
            }
        }
        if (votes.size() >= kMaxVotes) {
            return;
        }
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
#endif
            AffixVote v{};
            v.prefix          = std::string(prefix);
            v.suffix          = std::string(suffix);
            v.votes           = 1u;
            v.hasUniqueAnchor = isUnique;
            votes.push_back(std::move(v));
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        } catch (...) {
        }
#endif
    }

    void BufferCandidate(std::string_view symName, void* addr) noexcept {
        if (buffered.size() >= kMaxBufferedEntries ||
            nameArena.size() + symName.size() > kMaxBufferedArenaLen) {
            return;
        }
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
#endif
            const size_t off = nameArena.size();
            nameArena.append(symName.data(), symName.size());
            buffered.push_back(BufferedCandidate{off, symName.size(), addr});
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        } catch (...) {
        }
#endif
    }
};

bool OnExportDiscovered(std::string_view symName, void* addr, void* userData) noexcept {
    if (symName.empty() || addr == nullptr) {
        return true;
    }

    auto* ctx = static_cast<SinglePassRecoveryCtx*>(userData);

    // (a) Direct exact canonical match in O(1).
    const size_t exactIdx = ctx->index->Find(symName);
    if (exactIdx < kExportCount) {
        if (ctx->resolved[exactIdx] == nullptr) {
            ctx->resolved[exactIdx] = addr;
            ++ctx->exactRecovered;
        }
        return true;
    }

    if (!ctx->allowObfuscated) {
        return true;
    }

    // Fast O(1) rejection for the 99%+ non-IL2CPP exports in large binaries.
    const size_t firstMarker = symName.find("il2cpp_");
    if (firstMarker == std::string_view::npos) {
        return true;
    }

    // (c) Once affix is learned, resolve all remaining exports directly in O(1).
    if (ctx->affixLocked) {
        (void)ctx->TryApplyLearnedAffix(symName, addr);
        return true;
    }

    // (b) Learn common prefix and/or suffix affix from canonical anchors.
    // Scan every "il2cpp_" position to handle prefixes containing "il2cpp_" safely.
    bool matchedAnchor = false;
    for (size_t pos = firstMarker; pos != std::string_view::npos; pos = symName.find("il2cpp_", pos + 7u)) {
        const std::string_view tail = symName.substr(pos);
        for (const AnchorDesc& anchor : kAnchors) {
            if (!tail.starts_with(anchor.name)) {
                continue;
            }
            const std::string_view candPrefix = symName.substr(0u, pos);
            const std::string_view candSuffix = tail.substr(anchor.name.size());

            // Guard against non-unique "il2cpp_domain_get" colliding with "il2cpp_domain_get_assemblies*"
            // if a malformed symbol ever skipped the longer anchor.
            if (!anchor.uniqueAnchor && candSuffix.starts_with("_assembl")) {
                continue;
            }

            if (ctx->resolved[anchor.slot] == nullptr) {
                ctx->resolved[anchor.slot] = addr;
                ++ctx->affixRecovered;
            }

            ctx->RecordAnchorVote(candPrefix, candSuffix, anchor.uniqueAnchor);
            matchedAnchor = true;
            break;
        }
        if (matchedAnchor) {
            break;
        }
    }

    // Buffer pre-anchor "il2cpp_*" symbols (copies string into arena since Mach-O trie
    // reuses a stack buffer across callback invocations) for immediate replay on lock.
    if (!ctx->affixLocked) {
        ctx->BufferCandidate(symName, addr);
    }
    return true;
}

void FinalizeAffixRecovery(SinglePassRecoveryCtx& ctx) noexcept {
    if (!ctx.allowObfuscated) {
        return;
    }

    if (!ctx.affixLocked && !ctx.votes.empty()) {
        const AffixVote* best = nullptr;
        for (const AffixVote& v : ctx.votes) {
            if (best == nullptr) {
                best = &v;
                continue;
            }
            if (v.hasUniqueAnchor != best->hasUniqueAnchor) {
                if (v.hasUniqueAnchor) best = &v;
                continue;
            }
            if (v.votes != best->votes) {
                if (v.votes > best->votes) best = &v;
                continue;
            }
            if (v.prefix.size() + v.suffix.size() < best->prefix.size() + best->suffix.size()) {
                best = &v;
            }
        }
        if (best != nullptr) {
            ctx.LockAffix(best->prefix, best->suffix);
        }
    }

    // Last-resort prefix-only match on any un-replayed buffered candidates.
    if (!ctx.buffered.empty()) {
        for (const BufferedCandidate& c : ctx.buffered) {
            const std::string_view symName(ctx.nameArena.data() + c.nameOff, c.nameLen);
            for (size_t pos = symName.find("il2cpp_");
                 pos != std::string_view::npos;
                 pos = symName.find("il2cpp_", pos + 7u)) {
                const size_t idx = ctx.index->Find(symName.substr(pos));
                if (idx < kExportCount && ctx.resolved[idx] == nullptr) {
                    ctx.resolved[idx] = c.addr;
                    ++ctx.affixRecovered;
                    break;
                }
            }
        }
    }
}

void CommitResolvedTable(void* const (&resolved)[kExportCount]) noexcept {
#define SX_ASSIGN_EXPORT(ret, name, params) \
    g_exports.name = reinterpret_cast<ret(*) params>(SX_SIGN_PAC_FN(resolved[kSlot_##name]));
    SX_IL2CPP_EXPORTS(SX_ASSIGN_EXPORT, SX_ASSIGN_EXPORT)
#undef SX_ASSIGN_EXPORT
    g_exportEpoch.fetch_add(1u, std::memory_order_release);
}

} // namespace

const Exports& GetExports() noexcept {
    return g_exports;
}

uint32_t GetExportEpoch() noexcept {
    return g_exportEpoch.load(std::memory_order_acquire);
}

bool ResolveExports(const Platform::ModuleHandle& mod,
                    const CustomExportResolver&   customResolver,
                    bool                          allowObfuscatedFallback) noexcept {
    ResetExports();

    if (!mod.Valid() && !customResolver) {
        SX_LOG_ERROR("Exports", "Cannot resolve exports: invalid module handle and no custom resolver.");
        return false;
    }

    void*  resolved[kExportCount]{};
    size_t missingRequired = 0u;

    // Pass 1: fast direct resolution via customResolver / OS GetSymbol (zero table scan).
    for (size_t i = 0u; i < kExportCount; ++i) {
        void* addr = nullptr;
        if (customResolver) {
            addr = customResolver(kExportMetas[i].name);
        }
        if (addr == nullptr && mod.Valid()) {
            addr = Platform::GetSymbol(mod, kExportMetas[i].name);
        }
        resolved[i] = addr;
        if (addr == nullptr && kExportMetas[i].required) {
            ++missingRequired;
        }
    }

    // Pass 2 (only if ANY required exports are missing): single O(S) EnumerateExports walk
    // with exact recovery + anchor-driven prefix/suffix affix learner.
    if (missingRequired > 0u && mod.Valid()) {
        SinglePassRecoveryCtx ctx{};
        ctx.index           = &ExportIndex();
        ctx.resolved        = resolved;
        ctx.allowObfuscated = allowObfuscatedFallback;

        if (Platform::EnumerateExports(mod, &OnExportDiscovered, &ctx)) {
            FinalizeAffixRecovery(ctx);

            if (ctx.affixLocked && ctx.affixRecovered > 0u) {
                SX_LOG_INFO("Exports",
                            "Single-pass affix recovery matched prefix='%.*s' suffix='%.*s' "
                            "(%zu affix + %zu exact exports recovered).",
                            static_cast<int>(ctx.learnedPrefix.size()),
                            ctx.learnedPrefix.data(),
                            static_cast<int>(ctx.learnedSuffix.size()),
                            ctx.learnedSuffix.data(),
                            ctx.affixRecovered,
                            ctx.exactRecovered);
            } else if (ctx.exactRecovered > 0u) {
                SX_LOG_INFO("Exports", "Single-pass export walk recovered %zu exact export(s).",
                            ctx.exactRecovered);
            }
        }
    }

    // Verify all required exports are now resolved.
    missingRequired = 0u;
    for (size_t i = 0u; i < kExportCount; ++i) {
        if (resolved[i] == nullptr && kExportMetas[i].required) {
            ++missingRequired;
            SX_LOG_ERROR("Exports", "Missing required IL2CPP export: %.*s",
                         static_cast<int>(kExportMetas[i].name.size()),
                         kExportMetas[i].name.data());
        }
    }

    if (missingRequired > 0u) {
        SX_LOG_ERROR("Exports", "Failed to resolve %zu required IL2CPP export(s).", missingRequired);
        ResetExports();
        return false;
    }

    CommitResolvedTable(resolved);
    return true;
}

void ResetExports() noexcept {
    g_exports = Exports{};
    g_exportEpoch.fetch_add(1u, std::memory_order_release);
}

} // namespace Sx
