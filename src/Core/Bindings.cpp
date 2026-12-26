#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace Sx {

namespace {

// =============================================================================
// Intrusive Auto-Reset Registry for All Live BoundClass/BoundField/BoundMethod
// =============================================================================
std::atomic<bool> g_bindingRegistryAlive{false};
std::once_flag    g_bindingsShutdownHookOnce;

struct BindingRegistry {
    std::mutex           mutex;
    Detail::BindingNode* head = nullptr;

    BindingRegistry() noexcept {
        g_bindingRegistryAlive.store(true, std::memory_order_release);
    }

    ~BindingRegistry() noexcept {
        std::lock_guard lock(mutex);
        g_bindingRegistryAlive.store(false, std::memory_order_release);
        Detail::BindingNode* cur = head;
        head = nullptr;
        while (cur != nullptr) {
            Detail::BindingNode* next = cur->next;
            cur->prev = nullptr;
            cur->next = nullptr;
            cur->registered.store(false, std::memory_order_release);
            cur = next;
        }
    }
};

BindingRegistry& GetBindingRegistry() noexcept {
    static BindingRegistry instance;
    return instance;
}

// Single cold-path recursive mutex serializing ResolveSlow / Reset / AddFallback / SeedResolved
// across all bindings (eliminating cross-stripe ABBA deadlocks when hintOwner_/fallbacks_ chain
// into other bindings, while keeping the steady-state Resolved/Failed hot path 100% lock-free).
// Lock hierarchy: GetBindingResolveMutex -> BindingRegistry::mutex -> CacheRegistry::mutex.
std::recursive_mutex& GetBindingResolveMutex(const void* /*bindingPtr*/) noexcept {
    static std::recursive_mutex resolveMutex{};
    return resolveMutex;
}

void ResetAllRegisteredBindings() {
    if (!g_bindingRegistryAlive.load(std::memory_order_acquire)) {
        return;
    }
    std::lock_guard resolveLock(GetBindingResolveMutex(nullptr));
    auto& reg = GetBindingRegistry();
    std::lock_guard regLock(reg.mutex);
    Detail::BindingNode* cur = reg.head;
    reg.head = nullptr;
    while (cur != nullptr) {
        Detail::BindingNode* next = cur->next;
        cur->prev = nullptr;
        cur->next = nullptr;
        cur->registered.store(false, std::memory_order_release);
        if (cur->resetFn && cur->owner) {
            cur->resetFn(cur->owner);
        }
        cur = next;
    }
}

// =============================================================================
// String & Assembly/Class Resolution Helpers
// =============================================================================
bool EndsWithIgnoreCase(std::string_view sv, std::string_view suffix) noexcept {
    if (sv.size() < suffix.size()) return false;
    const size_t offset = sv.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        const auto a = static_cast<unsigned char>(sv[offset + i]);
        const auto b = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

bool ImageNameMatches(const char* imgName, std::string_view query) noexcept {
    if (!imgName || query.empty()) return false;
    const std::string_view imgSv(imgName);
    if (imgSv == query) return true;
    // Allow "Assembly-CSharp" to match "Assembly-CSharp.dll"
    if (!EndsWithIgnoreCase(query, ".dll") &&
        imgSv.size() == query.size() + 4u &&
        imgSv.substr(0, query.size()) == query &&
        EndsWithIgnoreCase(imgSv, ".dll")) {
        return true;
    }
    return false;
}

Il2CppClass* FindNestedBySegment(const Exports& ex, Il2CppClass* outer, std::string_view seg) noexcept {
    if (!outer || seg.empty() || !ex.il2cpp_class_get_nested_types || !ex.il2cpp_class_get_name) {
        return nullptr;
    }
    void* iter = nullptr;
    while (Il2CppClass* nested = ex.il2cpp_class_get_nested_types(outer, &iter)) {
        const char* nm = ex.il2cpp_class_get_name(nested);
        if (nm && std::string_view(nm) == seg) {
            return nested;
        }
    }
    return nullptr;
}

Il2CppClass* ResolveNestedChain(const Exports& ex, Il2CppClass* base, std::string_view nestedPath) noexcept {
    Il2CppClass* cur = base;
    size_t pos = 0;
    while (cur != nullptr && pos < nestedPath.size()) {
        size_t sep = nestedPath.find_first_of("./+", pos);
        const std::string_view seg = (sep == std::string_view::npos)
            ? nestedPath.substr(pos)
            : nestedPath.substr(pos, sep - pos);
        cur = FindNestedBySegment(ex, cur, seg);
        if (sep == std::string_view::npos) break;
        pos = sep + 1u;
    }
    return cur;
}

// Resolves "Namespace.Name", "Name", or nested "Namespace.Outer.Inner" / "Outer/Inner" / "Outer+Inner" inside an image.
Il2CppClass* FindClassInImageByFullName(const Exports& ex,
                                        const Il2CppImage* img,
                                        std::string_view fullName) noexcept {
    if (!img || fullName.empty() || !ex.il2cpp_class_from_name) return nullptr;

    auto lookupDirect = [&](std::string_view nsSv, std::string_view nameSv) noexcept -> Il2CppClass* {
        if (nsSv.size() < 256u && nameSv.size() < 256u) {
            char nsBuf[256];
            char nmBuf[256];
            if (!nsSv.empty()) std::memcpy(nsBuf, nsSv.data(), nsSv.size());
            nsBuf[nsSv.size()] = '\0';
            std::memcpy(nmBuf, nameSv.data(), nameSv.size());
            nmBuf[nameSv.size()] = '\0';
            return ex.il2cpp_class_from_name(img, nsBuf, nmBuf);
        }
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            std::string nsStr(nsSv);
            std::string nmStr(nameSv);
            return ex.il2cpp_class_from_name(img, nsStr.c_str(), nmStr.c_str());
        } catch (...) {
            return nullptr;
        }
#else
        std::string nsStr(nsSv);
        std::string nmStr(nameSv);
        return ex.il2cpp_class_from_name(img, nsStr.c_str(), nmStr.c_str());
#endif
    };

    // Handle explicit nested separators '/' or '+' first
    const size_t explicitNested = fullName.find_first_of("/+");
    if (explicitNested != std::string_view::npos) {
        const std::string_view outerPart = fullName.substr(0, explicitNested);
        const std::string_view innerPart = fullName.substr(explicitNested + 1u);
        Il2CppClass* outer = FindClassInImageByFullName(ex, img, outerPart);
        return outer ? ResolveNestedChain(ex, outer, innerPart) : nullptr;
    }

    // Try exact (no namespace)
    if (fullName.find('.') == std::string_view::npos) {
        return lookupDirect({}, fullName);
    }

    // Try splitting at last '.' -> (namespace, className)
    const size_t lastDot = fullName.rfind('.');
    if (Il2CppClass* direct = lookupDirect(fullName.substr(0, lastDot), fullName.substr(lastDot + 1u))) {
        return direct;
    }

    // Try dot-separated nested classes (e.g. "Game.Player.Stats" -> ns="Game", outer="Player", nested="Stats")
    size_t split = lastDot;
    while (split != std::string_view::npos) {
        const std::string_view prefix = fullName.substr(0, split);
        const std::string_view suffix = fullName.substr(split + 1u);
        const size_t prevDot = prefix.rfind('.');
        const std::string_view nsSv = (prevDot == std::string_view::npos) ? std::string_view{} : prefix.substr(0, prevDot);
        const std::string_view outerSv = (prevDot == std::string_view::npos) ? prefix : prefix.substr(prevDot + 1u);
        if (Il2CppClass* outer = lookupDirect(nsSv, outerSv)) {
            if (Il2CppClass* nested = ResolveNestedChain(ex, outer, suffix)) {
                return nested;
            }
        }
        split = prevDot;
    }

    return nullptr;
}

// =============================================================================
// Bind-Time ABI Verification & Top-3 Candidate Ranking (Patch-Day Diagnostics)
// =============================================================================
const char* CppAbiKindName(Detail::CppAbiKind k) noexcept {
    switch (k) {
        case Detail::CppAbiKind::Void:          return "void";
        case Detail::CppAbiKind::Bool:          return "bool";
        case Detail::CppAbiKind::SignedInt:     return "signed int";
        case Detail::CppAbiKind::UnsignedInt:   return "unsigned int";
        case Detail::CppAbiKind::Float:         return "float";
        case Detail::CppAbiKind::Double:        return "double";
        case Detail::CppAbiKind::PointerOrRef:  return "pointer/handle";
        case Detail::CppAbiKind::ValueStruct:   return "struct";
        case Detail::CppAbiKind::ByRefArg:      return "C++ reference";
        case Detail::CppAbiKind::StringViewArg: return "string_view/char*";
        case Detail::CppAbiKind::Unknown:
        default:                                return "unknown";
    }
}

std::string DescribeIl2CppTypeShort(const Exports& ex, const Il2CppType* type) {
    if (!type || !ex.il2cpp_type_get_type) return "?";
    const bool byRef = ex.il2cpp_type_is_byref && ex.il2cpp_type_is_byref(type);
    const auto kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(type) & 0xFF);
    std::string out;
    switch (kind) {
        case TypeEnum::Void:    out = "Void"; break;
        case TypeEnum::Boolean: out = "Boolean"; break;
        case TypeEnum::Char:    out = "Char"; break;
        case TypeEnum::I1:      out = "SByte"; break;
        case TypeEnum::U1:      out = "Byte"; break;
        case TypeEnum::I2:      out = "Int16"; break;
        case TypeEnum::U2:      out = "UInt16"; break;
        case TypeEnum::I4:      out = "Int32"; break;
        case TypeEnum::U4:      out = "UInt32"; break;
        case TypeEnum::I8:      out = "Int64"; break;
        case TypeEnum::U8:      out = "UInt64"; break;
        case TypeEnum::R4:      out = "Single"; break;
        case TypeEnum::R8:      out = "Double"; break;
        case TypeEnum::String:  out = "String"; break;
        case TypeEnum::Object:  out = "Object"; break;
        case TypeEnum::I:       out = "IntPtr"; break;
        case TypeEnum::U:       out = "UIntPtr"; break;
        case TypeEnum::SzArray: out = "Array[]"; break;
        case TypeEnum::Array:   out = "Array[,]"; break;
        default: {
            if (ex.il2cpp_class_from_type && ex.il2cpp_class_get_name) {
                if (Il2CppClass* cls = ex.il2cpp_class_from_type(type)) {
                    const char* ns = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(cls) : nullptr;
                    const char* nm = ex.il2cpp_class_get_name(cls);
                    if (ns && ns[0] != '\0') {
                        out.append(ns);
                        out.push_back('.');
                    }
                    if (nm) out.append(nm);
                }
            }
            if (out.empty()) out = "Type";
            break;
        }
    }
    if (byRef) out.push_back('&');
    return out;
}

std::string FormatClassFullName(const Exports& ex, Il2CppClass* cls) {
    if (!cls) return "<null>";
    const char* ns = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(cls) : nullptr;
    const char* nm = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(cls) : nullptr;
    std::string out;
    if (ns && ns[0] != '\0') {
        out.append(ns);
        out.push_back('.');
    }
    out.append(nm ? nm : "<unnamed>");
    return out;
}

bool VerifyNonByRefTypeAbi(const Exports& ex,
                           Detail::CppTypeAbi cpp,
                           const Il2CppType* ilType,
                           std::string_view context,
                           std::string& outReason) {
    const auto kind  = static_cast<TypeEnum>(ex.il2cpp_type_get_type(ilType) & 0xFF);
    const bool isInt = (cpp.kind == Detail::CppAbiKind::SignedInt || cpp.kind == Detail::CppAbiKind::UnsignedInt);

    auto fail = [&](size_t expectedBytes) -> bool {
        char buf[192]{};
        if (expectedBytes > 0) {
            std::snprintf(buf, sizeof(buf),
                          "%.*s: ABI mismatch (C++ %s [%zuB] vs metadata %s [%zuB])",
                          static_cast<int>(context.size()), context.data(),
                          CppAbiKindName(cpp.kind), cpp.size,
                          DescribeIl2CppTypeShort(ex, ilType).c_str(), expectedBytes);
        } else {
            std::snprintf(buf, sizeof(buf),
                          "%.*s: ABI mismatch (C++ %s [%zuB] vs metadata %s)",
                          static_cast<int>(context.size()), context.data(),
                          CppAbiKindName(cpp.kind), cpp.size,
                          DescribeIl2CppTypeShort(ex, ilType).c_str());
        }
        outReason = buf;
        return false;
    };

    if (cpp.kind == Detail::CppAbiKind::ByRefArg) {
        outReason = std::string(context) + ": ABI mismatch (C++ reference bound to non-ByRef metadata '" +
                    DescribeIl2CppTypeShort(ex, ilType) + "')";
        return false;
    }

    if (cpp.kind == Detail::CppAbiKind::StringViewArg) {
        if (!cpp.isParam) {
            outReason = std::string(context) +
                        ": ABI mismatch (std::string_view/char* is only valid as an input String parameter)";
            return false;
        }
        return (kind == TypeEnum::String || kind == TypeEnum::Object) ? true : fail(sizeof(void*));
    }

    switch (kind) {
        case TypeEnum::Void:
            return cpp.kind == Detail::CppAbiKind::Void ? true : fail(0);
        case TypeEnum::Boolean:
            return (cpp.kind == Detail::CppAbiKind::Bool || (isInt && cpp.size == 1u)) ? true : fail(1u);
        case TypeEnum::I1:
        case TypeEnum::U1:
            return (isInt && cpp.size == 1u) ? true : fail(1u);
        case TypeEnum::Char:
        case TypeEnum::I2:
        case TypeEnum::U2:
            return (isInt && cpp.size == 2u) ? true : fail(2u);
        case TypeEnum::I4:
        case TypeEnum::U4:
            return (isInt && cpp.size == 4u) ? true : fail(4u);
        case TypeEnum::I8:
        case TypeEnum::U8:
            return (isInt && cpp.size == 8u) ? true : fail(8u);
        case TypeEnum::R4:
            return (cpp.kind == Detail::CppAbiKind::Float && cpp.size == 4u) ? true : fail(4u);
        case TypeEnum::R8:
            return (cpp.kind == Detail::CppAbiKind::Double && cpp.size == 8u) ? true : fail(8u);
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
            return (cpp.kind == Detail::CppAbiKind::PointerOrRef ||
                    (isInt && cpp.size == sizeof(void*)))
                ? true
                : fail(sizeof(void*));
        case TypeEnum::String:
        case TypeEnum::Object:
        case TypeEnum::Class:
        case TypeEnum::SzArray:
        case TypeEnum::Array:
            return (cpp.kind == Detail::CppAbiKind::PointerOrRef) ? true : fail(sizeof(void*));
        case TypeEnum::GenericInst: {
            Il2CppClass* cls = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(ilType) : nullptr;
            if (!cls || !ex.il2cpp_class_is_valuetype || !ex.il2cpp_class_is_valuetype(cls)) {
                return (cpp.kind == Detail::CppAbiKind::PointerOrRef) ? true : fail(sizeof(void*));
            }
            if (ex.il2cpp_class_value_size) {
                uint32_t align = 0;
                const int32_t valSz = ex.il2cpp_class_value_size(cls, &align);
                if (valSz > 0 && cpp.size != static_cast<size_t>(valSz)) {
                    return fail(static_cast<size_t>(valSz));
                }
            }
            return (cpp.kind != Detail::CppAbiKind::Void &&
                    cpp.kind != Detail::CppAbiKind::PointerOrRef)
                ? true
                : fail(0);
        }
        case TypeEnum::ValueType:
        case TypeEnum::Enum: {
            Il2CppClass* cls = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(ilType) : nullptr;
            if (cls && ex.il2cpp_class_is_enum && ex.il2cpp_class_is_enum(cls)) {
                if (ex.il2cpp_class_enum_basetype) {
                    if (const Il2CppType* baseT = ex.il2cpp_class_enum_basetype(cls)) {
                        return VerifyNonByRefTypeAbi(ex, cpp, baseT, context, outReason);
                    }
                }
                if (ex.il2cpp_class_value_size) {
                    uint32_t align = 0;
                    const int32_t valSz = ex.il2cpp_class_value_size(cls, &align);
                    if (valSz > 0 && (!isInt || cpp.size != static_cast<size_t>(valSz))) {
                        return fail(static_cast<size_t>(valSz));
                    }
                }
                return isInt ? true : fail(4u);
            }
            if (cls && ex.il2cpp_class_value_size) {
                uint32_t align = 0;
                const int32_t valSz = ex.il2cpp_class_value_size(cls, &align);
                if (valSz > 0) {
                    if (cpp.kind == Detail::CppAbiKind::Void ||
                        cpp.kind == Detail::CppAbiKind::PointerOrRef ||
                        cpp.size != static_cast<size_t>(valSz)) {
                        return fail(static_cast<size_t>(valSz));
                    }
                }
            }
            return (cpp.kind != Detail::CppAbiKind::Void &&
                    cpp.kind != Detail::CppAbiKind::PointerOrRef)
                ? true
                : fail(0);
        }
        case TypeEnum::Var:
        case TypeEnum::MVar:
        default:
            return true;
    }
}

bool VerifyTypeAbi(const Exports& ex,
                   Detail::CppTypeAbi cpp,
                   const Il2CppType* ilType,
                   std::string_view context,
                   std::string& outReason) {
    if (!ilType || !ex.il2cpp_type_get_type) return true;
    if (cpp.kind == Detail::CppAbiKind::Unknown) return true;

    const bool isByRef = ex.il2cpp_type_is_byref && ex.il2cpp_type_is_byref(ilType);
    if (isByRef) {
        if (cpp.kind == Detail::CppAbiKind::ByRefArg) {
            if (cpp.refTargetKind != Detail::CppAbiKind::Unknown) {
                Detail::CppTypeAbi targetCpp{cpp.refTargetKind, cpp.size, Detail::CppAbiKind::Unknown, cpp.isParam};
                return VerifyNonByRefTypeAbi(ex, targetCpp, ilType, context, outReason);
            }
            return true;
        }
        if (cpp.kind == Detail::CppAbiKind::PointerOrRef) {
            return true;
        }
        outReason = std::string(context) + ": ABI mismatch (expected pointer or C++ reference for byref '" +
                    DescribeIl2CppTypeShort(ex, ilType) + "', got " + CppAbiKindName(cpp.kind) + ")";
        return false;
    }

    return VerifyNonByRefTypeAbi(ex, cpp, ilType, context, outReason);
}

// Case-insensitive bounded Levenshtein distance (stack-buffered for typical identifiers)
uint32_t EditDistanceCI(std::string_view a, std::string_view b) noexcept {
    constexpr size_t kCap = 96u;
    const size_t n = (std::min)(a.size(), kCap);
    const size_t m = (std::min)(b.size(), kCap);
    if (n == 0) return static_cast<uint32_t>(m);
    if (m == 0) return static_cast<uint32_t>(n);

    uint32_t prev[kCap + 1]{};
    uint32_t curr[kCap + 1]{};
    for (size_t j = 0; j <= m; ++j) prev[j] = static_cast<uint32_t>(j);

    for (size_t i = 1; i <= n; ++i) {
        curr[0] = static_cast<uint32_t>(i);
        const int ca = std::tolower(static_cast<unsigned char>(a[i - 1]));
        for (size_t j = 1; j <= m; ++j) {
            const int cb = std::tolower(static_cast<unsigned char>(b[j - 1]));
            const uint32_t cost = (ca == cb) ? 0u : 1u;
            const uint32_t del = prev[j] + 1u;
            const uint32_t ins = curr[j - 1] + 1u;
            const uint32_t sub = prev[j - 1] + cost;
            curr[j] = (std::min)((std::min)(del, ins), sub);
        }
        std::memcpy(prev, curr, (m + 1u) * sizeof(uint32_t));
    }
    return prev[m];
}

bool ContainsIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

struct RankedCandidate {
    uint32_t    score = 0;
    std::string text;
};

void InsertTop3(std::vector<RankedCandidate>& top, uint32_t score, std::string text) {
    for (const auto& existing : top) {
        if (existing.text == text) return;
    }
    if (top.size() < 3u) {
        top.push_back(RankedCandidate{score, std::move(text)});
        std::sort(top.begin(), top.end(), [](const RankedCandidate& a, const RankedCandidate& b) {
            return a.score < b.score;
        });
        return;
    }
    if (score < top.back().score) {
        top.back() = RankedCandidate{score, std::move(text)};
        std::sort(top.begin(), top.end(), [](const RankedCandidate& a, const RankedCandidate& b) {
            return a.score < b.score;
        });
    }
}

std::string_view ShortNameFromLabel(std::string_view label) noexcept {
    const size_t sep = label.find_last_of(".:/");
    return (sep == std::string_view::npos) ? label : label.substr(sep + 1u);
}

std::vector<std::string> CollectTopClassCandidates(const Exports& ex,
                                                   const BoundClass* clsBinding,
                                                   std::string_view label) {
    std::vector<std::string> out;
    if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies ||
        !ex.il2cpp_assembly_get_image || !ex.il2cpp_image_get_class_count ||
        !ex.il2cpp_image_get_class || !ex.il2cpp_class_get_name) {
        return out;
    }

    Il2CppDomain* domain = ex.il2cpp_domain_get();
    if (!domain) return out;
    size_t asmCount = 0;
    const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &asmCount);
    if (!assemblies || asmCount == 0) return out;

    std::string_view targetImage;
    std::string_view targetNs;
    std::string_view targetName;

    if (clsBinding) {
        if (clsBinding->IsTwoArgHint()) {
            const std::string_view first  = clsBinding->HintNamespace() ? std::string_view(clsBinding->HintNamespace()) : std::string_view{};
            const std::string_view second = clsBinding->HintName() ? std::string_view(clsBinding->HintName()) : std::string_view{};
            if (EndsWithIgnoreCase(first, ".dll")) {
                targetImage = first;
                const size_t dot = second.rfind('.');
                if (dot != std::string_view::npos) {
                    targetNs   = second.substr(0, dot);
                    targetName = second.substr(dot + 1u);
                } else {
                    targetName = second;
                }
            } else {
                targetNs   = first;
                targetName = second;
            }
        } else {
            if (clsBinding->HintAssembly()) targetImage = clsBinding->HintAssembly();
            if (clsBinding->HintNamespace()) targetNs = clsBinding->HintNamespace();
            if (clsBinding->HintName()) targetName = clsBinding->HintName();
        }
    }

    if (targetName.empty()) {
        targetName = ShortNameFromLabel(label);
    }

    std::vector<RankedCandidate> top;
    bool scannedPreferred = false;

    auto scanImage = [&](const Il2CppImage* img) {
        if (!img) return;
        const char* imgName = ex.il2cpp_image_get_name ? ex.il2cpp_image_get_name(img) : nullptr;
        const size_t clsCount = ex.il2cpp_image_get_class_count(img);
        for (size_t c = 0; c < clsCount; ++c) {
            const Il2CppClass* rawCls = ex.il2cpp_image_get_class(img, c);
            if (!rawCls) continue;
            auto* cls = const_cast<Il2CppClass*>(rawCls);
            const char* nm = ex.il2cpp_class_get_name(cls);
            if (!nm || nm[0] == '\0') continue;
            const char* ns = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(cls) : nullptr;

            const std::string_view nmSv(nm);
            const std::string_view nsSv = ns ? std::string_view(ns) : std::string_view{};

            uint32_t score = EditDistanceCI(targetName, nmSv) * 10u;
            if (!targetName.empty() && ContainsIgnoreCase(nmSv, targetName)) {
                score = (score > 8u) ? (score - 8u) : 0u;
            }
            if (!targetNs.empty()) {
                if (nsSv != targetNs) {
                    score += (std::min)(EditDistanceCI(targetNs, nsSv), 8u) * 3u;
                }
            }

            std::string desc = FormatClassFullName(ex, cls);
            if (imgName && imgName[0] != '\0') {
                desc.append(" (");
                desc.append(imgName);
                desc.push_back(')');
            }
            InsertTop3(top, score, std::move(desc));
        }
    };

    if (!targetImage.empty() && ex.il2cpp_image_get_name) {
        for (size_t i = 0; i < asmCount; ++i) {
            const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
            if (img && ImageNameMatches(ex.il2cpp_image_get_name(img), targetImage)) {
                scanImage(img);
                scannedPreferred = true;
            }
        }
    }

    if (!scannedPreferred || top.empty()) {
        for (size_t i = 0; i < asmCount; ++i) {
            scanImage(ex.il2cpp_assembly_get_image(assemblies[i]));
        }
    }

    out.reserve(top.size());
    for (auto& cand : top) {
        out.push_back(std::move(cand.text));
    }
    return out;
}

std::vector<std::string> CollectTopFieldCandidates(const Exports& ex,
                                                   Il2CppClass* ownerClass,
                                                   std::string_view targetName,
                                                   Detail::CppTypeAbi expectedAbi,
                                                   ExpectedStatic expectedStatic) {
    std::vector<std::string> out;
    if (!ownerClass || !ex.il2cpp_class_get_fields) return out;

    std::vector<RankedCandidate> top;
    Il2CppClass* cur = ownerClass;
    for (int depth = 0; cur != nullptr && depth < 8; ++depth) {
        void* iter = nullptr;
        while (FieldInfo* f = ex.il2cpp_class_get_fields(cur, &iter)) {
            const char* nm = ex.il2cpp_field_get_name ? ex.il2cpp_field_get_name(f) : nullptr;
            if (!nm || nm[0] == '\0') continue;

            const bool isStatic = ex.il2cpp_field_get_flags &&
                ((static_cast<uint32_t>(ex.il2cpp_field_get_flags(f)) & FieldAttr::Static) != 0);
            const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(f) : nullptr;

            uint32_t score = targetName.empty() ? 50u : (EditDistanceCI(targetName, nm) * 10u);
            if (!targetName.empty() && ContainsIgnoreCase(nm, targetName)) {
                score = (score > 8u) ? (score - 8u) : 0u;
            }
            if (depth > 0) score += static_cast<uint32_t>(depth) * 2u;

            std::string dummyReason;
            if (expectedAbi.kind != Detail::CppAbiKind::Unknown &&
                !VerifyTypeAbi(ex, expectedAbi, fType, "field", dummyReason)) {
                score += 6u;
            }
            if ((expectedStatic == ExpectedStatic::Static && !isStatic) ||
                (expectedStatic == ExpectedStatic::Instance && isStatic)) {
                score += 8u;
            }

            char offBuf[32]{};
            if (isStatic) {
                std::snprintf(offBuf, sizeof(offBuf), "static");
            } else if (ex.il2cpp_field_get_offset) {
                std::snprintf(offBuf, sizeof(offBuf), "+0x%zx", ex.il2cpp_field_get_offset(f));
            } else {
                std::snprintf(offBuf, sizeof(offBuf), "instance");
            }

            std::string desc(nm);
            desc.append(" (");
            desc.append(DescribeIl2CppTypeShort(ex, fType));
            desc.append(", ");
            desc.append(offBuf);
            desc.push_back(')');
            InsertTop3(top, score, std::move(desc));
        }

        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }

    out.reserve(top.size());
    for (auto& cand : top) {
        out.push_back(std::move(cand.text));
    }
    return out;
}

std::vector<std::string> CollectTopMethodCandidates(const Exports& ex,
                                                    Il2CppClass* ownerClass,
                                                    std::string_view targetName,
                                                    size_t expectedArgCount,
                                                    ExpectedStatic expectedStatic) {
    std::vector<std::string> out;
    if (!ownerClass || !ex.il2cpp_class_get_methods) return out;

    std::vector<RankedCandidate> top;
    Il2CppClass* cur = ownerClass;
    for (int depth = 0; cur != nullptr && depth < 8; ++depth) {
        void* iter = nullptr;
        while (const MethodInfo* m = ex.il2cpp_class_get_methods(cur, &iter)) {
            const char* nm = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(m) : nullptr;
            if (!nm || nm[0] == '\0') continue;

            const uint32_t paramCount = ex.il2cpp_method_get_param_count ? ex.il2cpp_method_get_param_count(m) : 0u;
            bool isStatic = false;
            if (ex.il2cpp_method_is_instance) {
                isStatic = !ex.il2cpp_method_is_instance(m);
            } else if (ex.il2cpp_method_get_flags) {
                isStatic = (ex.il2cpp_method_get_flags(m, nullptr) & MethodAttr::Static) != 0;
            }

            uint32_t score = targetName.empty() ? 50u : (EditDistanceCI(targetName, nm) * 10u);
            if (!targetName.empty() && ContainsIgnoreCase(nm, targetName)) {
                score = (score > 8u) ? (score - 8u) : 0u;
            }
            if (static_cast<size_t>(paramCount) != expectedArgCount) {
                const size_t diff = (paramCount > expectedArgCount)
                    ? (static_cast<size_t>(paramCount) - expectedArgCount)
                    : (expectedArgCount - static_cast<size_t>(paramCount));
                score += static_cast<uint32_t>(diff) * 4u;
            }
            if ((expectedStatic == ExpectedStatic::Static && !isStatic) ||
                (expectedStatic == ExpectedStatic::Instance && isStatic)) {
                score += 8u;
            }
            if (depth > 0) score += static_cast<uint32_t>(depth) * 2u;

            std::string desc;
            if (isStatic) desc.append("static ");
            desc.append(nm);
            desc.push_back('(');
            for (uint32_t p = 0; p < paramCount; ++p) {
                if (p > 0) desc.append(", ");
                const Il2CppType* pt = ex.il2cpp_method_get_param ? ex.il2cpp_method_get_param(m, p) : nullptr;
                desc.append(DescribeIl2CppTypeShort(ex, pt));
            }
            desc.append(") -> ");
            const Il2CppType* rt = ex.il2cpp_method_get_return_type ? ex.il2cpp_method_get_return_type(m) : nullptr;
            desc.append(DescribeIl2CppTypeShort(ex, rt));
            InsertTop3(top, score, std::move(desc));
        }

        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }

    out.reserve(top.size());
    for (auto& cand : top) {
        out.push_back(std::move(cand.text));
    }
    return out;
}

const char* BindingKindName(BindingKind k) noexcept {
    switch (k) {
        case BindingKind::Class:  return "Class";
        case BindingKind::Field:  return "Field";
        case BindingKind::Method: return "Method";
        default:                  return "Binding";
    }
}

} // namespace

// =============================================================================
// Detail::BindingNode & Registry Helpers
// =============================================================================
namespace Detail {

BindingNode::~BindingNode() noexcept {
    UnregisterBindingNode(this);
}

void RegisterBindingNode(BindingNode* node) noexcept {
    if (!node) return;
    if (node->registered.load(std::memory_order_acquire)) return;

    auto& reg = GetBindingRegistry();
    {
        std::lock_guard lock(reg.mutex);
        if (!g_bindingRegistryAlive.load(std::memory_order_relaxed) ||
            node->registered.load(std::memory_order_relaxed)) {
            return;
        }
        node->prev = nullptr;
        node->next = reg.head;
        if (reg.head) {
            reg.head->prev = node;
        }
        reg.head = node;
        node->registered.store(true, std::memory_order_release);
    }

    std::call_once(g_bindingsShutdownHookOnce, []() {
        RegisterShutdownHook(&ResetAllRegisteredBindings);
    });
}

void UnregisterBindingNode(BindingNode* node) noexcept {
    if (!node) return;
    if (!node->registered.load(std::memory_order_acquire)) return;
    if (!g_bindingRegistryAlive.load(std::memory_order_acquire)) {
        node->prev = nullptr;
        node->next = nullptr;
        node->registered.store(false, std::memory_order_release);
        return;
    }

    auto& reg = GetBindingRegistry();
    std::lock_guard lock(reg.mutex);
    if (!g_bindingRegistryAlive.load(std::memory_order_relaxed) ||
        !node->registered.load(std::memory_order_relaxed)) {
        return;
    }
    if (node->prev) {
        node->prev->next = node->next;
    } else if (reg.head == node) {
        reg.head = node->next;
    }
    if (node->next) {
        node->next->prev = node->prev;
    }
    node->prev = nullptr;
    node->next = nullptr;
    node->registered.store(false, std::memory_order_release);
}

// =============================================================================
// Detail Export Bridges
// =============================================================================
Il2CppClass* FindClassByName(const char* assemblyName,
                             const char* ns,
                             const char* className) noexcept {
    if (!className || className[0] == '\0') return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies ||
        !ex.il2cpp_assembly_get_image || !ex.il2cpp_class_from_name) {
        return nullptr;
    }

    const char* safeNs = ns ? ns : "";
    const std::string_view asmSv = (assemblyName && assemblyName[0] != '\0')
        ? std::string_view(assemblyName)
        : std::string_view{};

    // O(1) corlib fast-path when no explicit assembly was requested and namespace is System / System.*
    if (asmSv.empty() && ex.il2cpp_get_corlib &&
        safeNs[0] == 'S' && std::strncmp(safeNs, "System", 6) == 0 &&
        (safeNs[6] == '\0' || safeNs[6] == '.')) {
        if (const Il2CppImage* corlib = ex.il2cpp_get_corlib()) {
            if (Il2CppClass* k = ex.il2cpp_class_from_name(corlib, safeNs, className)) {
                return k;
            }
        }
    }

    Il2CppDomain* domain = ex.il2cpp_domain_get();
    if (!domain) return nullptr;

    size_t count = 0;
    const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &count);
    if (!assemblies || count == 0) return nullptr;

    for (size_t i = 0; i < count; ++i) {
        const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
        if (!img) continue;

        if (!asmSv.empty() && ex.il2cpp_image_get_name) {
            if (!ImageNameMatches(ex.il2cpp_image_get_name(img), asmSv)) {
                continue;
            }
        }

        if (Il2CppClass* k = ex.il2cpp_class_from_name(img, safeNs, className)) {
            return k;
        }
    }
    return nullptr;
}

Il2CppClass* FindClassByTwoArgs(const char* nsOrAssembly,
                                const char* classNameOrFullName) noexcept {
    if (!classNameOrFullName || classNameOrFullName[0] == '\0') return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies ||
        !ex.il2cpp_assembly_get_image || !ex.il2cpp_class_from_name) {
        return nullptr;
    }

    const std::string_view firstSv = nsOrAssembly ? std::string_view(nsOrAssembly) : std::string_view{};
    const std::string_view secondSv(classNameOrFullName);

    auto searchInAssembly = [&]() noexcept -> Il2CppClass* {
        if (firstSv.empty() || !ex.il2cpp_image_get_name) return nullptr;
        Il2CppDomain* domain = ex.il2cpp_domain_get();
        if (!domain) return nullptr;
        size_t count = 0;
        const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &count);
        if (!assemblies || count == 0) return nullptr;
        for (size_t i = 0; i < count; ++i) {
            const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
            if (!img) continue;
            if (!ImageNameMatches(ex.il2cpp_image_get_name(img), firstSv)) continue;
            if (Il2CppClass* k = FindClassInImageByFullName(ex, img, secondSv)) {
                return k;
            }
        }
        return nullptr;
    };

    // If first argument explicitly ends with ".dll", treat it as an assembly/image name first.
    if (EndsWithIgnoreCase(firstSv, ".dll")) {
        if (Il2CppClass* k = searchInAssembly()) return k;
        return FindClassByName(nullptr, nsOrAssembly, classNameOrFullName);
    }

    // Standard fast path: (namespace, className), e.g., ("UnityEngine", "Transform")
    if (Il2CppClass* k = FindClassByName(nullptr, nsOrAssembly, classNameOrFullName)) {
        return k;
    }

    // Fallback: treat first arg as assembly name without ".dll" and second arg as fullName
    return searchInAssembly();
}

Il2CppClass* FindClassByFullName(const char* fullName) noexcept {
    if (!fullName || fullName[0] == '\0') return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies ||
        !ex.il2cpp_assembly_get_image || !ex.il2cpp_class_from_name) {
        return nullptr;
    }

    const std::string_view fullSv(fullName);
    if (ex.il2cpp_get_corlib && fullSv.size() > 7u && fullSv.substr(0, 7u) == "System.") {
        if (const Il2CppImage* corlib = ex.il2cpp_get_corlib()) {
            if (Il2CppClass* k = FindClassInImageByFullName(ex, corlib, fullSv)) {
                return k;
            }
        }
    }

    Il2CppDomain* domain = ex.il2cpp_domain_get();
    if (!domain) return nullptr;
    size_t count = 0;
    const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &count);
    if (!assemblies || count == 0) return nullptr;

    for (size_t i = 0; i < count; ++i) {
        const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
        if (!img) continue;
        if (Il2CppClass* k = FindClassInImageByFullName(ex, img, fullSv)) {
            return k;
        }
    }
    return nullptr;
}

FieldInfo* FindFieldOnClass(Il2CppClass* klass, const char* fieldName) noexcept {
    if (!klass || !fieldName || fieldName[0] == '\0') return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_field_from_name) return nullptr;

    Il2CppClass* cur = klass;
    for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
        if (FieldInfo* f = ex.il2cpp_class_get_field_from_name(cur, fieldName)) {
            return f;
        }
        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }
    return nullptr;
}

const MethodInfo* FindMethodOnClass(Il2CppClass* klass,
                                    const char* methodName,
                                    int argCount) noexcept {
    if (!klass || !methodName || methodName[0] == '\0') return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_method_from_name) return nullptr;

    Il2CppClass* cur = klass;
    for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
        if (const MethodInfo* m = ex.il2cpp_class_get_method_from_name(cur, methodName, argCount)) {
            return m;
        }
        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }
    return nullptr;
}

namespace {

struct StaticFieldMeta {
    bool   isStaticOrLiteral = false;
    bool   isWritableStatic  = false;
    bool   hasKnownKind      = false;
    bool   isReferenceType   = false;
    size_t valueSize         = 0u;
};

StaticFieldMeta InspectStaticFieldMeta(const Exports& ex, FieldInfo* field) noexcept {
    StaticFieldMeta meta{};
    if (!field) return meta;

    if (ex.il2cpp_field_get_flags) {
        const uint32_t flags   = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
        const bool     literal = ((flags & FieldAttr::Literal) != 0u) ||
                                 (ex.il2cpp_field_is_literal && ex.il2cpp_field_is_literal(field));
        const bool     hasRva  = ((flags & FieldAttr::HasFieldRVA) != 0u);
        const bool     stat    = ((flags & FieldAttr::Static) != 0u);

        meta.isStaticOrLiteral = stat || literal;
        meta.isWritableStatic  = stat && !literal && !hasRva;
    } else {
        const bool literal     = (ex.il2cpp_field_is_literal && ex.il2cpp_field_is_literal(field));
        meta.isStaticOrLiteral = true;
        meta.isWritableStatic  = !literal;
    }

    const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(field) : nullptr;
    if (!fType || !ex.il2cpp_type_get_type) {
        return meta;
    }

    meta.hasKnownKind = true;
    const auto kind   = static_cast<TypeEnum>(ex.il2cpp_type_get_type(fType) & 0xFF);
    switch (kind) {
        case TypeEnum::String:
        case TypeEnum::Object:
        case TypeEnum::Class:
        case TypeEnum::SzArray:
        case TypeEnum::Array:
            meta.isReferenceType = true;
            meta.valueSize       = sizeof(void*);
            break;

        case TypeEnum::Boolean:
        case TypeEnum::I1:
        case TypeEnum::U1:
            meta.valueSize = 1u;
            break;

        case TypeEnum::Char:
        case TypeEnum::I2:
        case TypeEnum::U2:
            meta.valueSize = 2u;
            break;

        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::R4:
            meta.valueSize = 4u;
            break;

        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R8:
            meta.valueSize = 8u;
            break;

        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
            meta.valueSize = sizeof(void*);
            break;

        case TypeEnum::GenericInst: {
            Il2CppClass* cls = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
            if (!cls || !ex.il2cpp_class_is_valuetype || !ex.il2cpp_class_is_valuetype(cls)) {
                meta.isReferenceType = true;
                meta.valueSize       = sizeof(void*);
            } else if (ex.il2cpp_class_value_size) {
                uint32_t      align = 0u;
                const int32_t sz    = ex.il2cpp_class_value_size(cls, &align);
                if (sz > 0) meta.valueSize = static_cast<size_t>(sz);
            }
            break;
        }

        case TypeEnum::ValueType:
        case TypeEnum::Enum: {
            Il2CppClass* cls = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
            if (cls && ex.il2cpp_class_value_size) {
                uint32_t      align = 0u;
                const int32_t sz    = ex.il2cpp_class_value_size(cls, &align);
                if (sz > 0) meta.valueSize = static_cast<size_t>(sz);
            }
            break;
        }

        default:
            meta.hasKnownKind = false;
            break;
    }
    return meta;
}

} // namespace

bool BindingFieldStaticGetRefRaw(FieldInfo* field, void*& outObj) noexcept {
    outObj = nullptr;
    if (!field) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_static_get_value) return false;

    const StaticFieldMeta meta = InspectStaticFieldMeta(ex, field);
    if (!meta.isStaticOrLiteral) {
        SX_LOG_ERROR("BoundField", "GetStatic() called on non-static field.");
        return false;
    }
    if (meta.hasKnownKind && !meta.isReferenceType) {
        SX_LOG_ERROR("BoundField", "Reference GetStatic() called on value-type static field.");
        return false;
    }
    ex.il2cpp_field_static_get_value(field, &outObj);
    return true;
}

bool BindingFieldStaticGetValueRaw(FieldInfo* field, void* outBuffer, size_t outSize) noexcept {
    if (!field || !outBuffer || outSize == 0u) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_static_get_value) return false;

    const StaticFieldMeta meta = InspectStaticFieldMeta(ex, field);
    if (!meta.isStaticOrLiteral) {
        SX_LOG_ERROR("BoundField", "GetStatic() called on non-static field.");
        return false;
    }
    if (meta.hasKnownKind) {
        if (meta.isReferenceType) {
            SX_LOG_ERROR("BoundField", "Value GetStatic() called on reference-type static field.");
            return false;
        }
        if (meta.valueSize > outSize) {
            SX_LOG_ERROR("BoundField",
                         "GetStatic() buffer too small (%zuB < %zuB managed value).",
                         outSize,
                         meta.valueSize);
            return false;
        }
    }
    ex.il2cpp_field_static_get_value(field, outBuffer);
    return true;
}

bool BindingFieldStaticSetRefRaw(FieldInfo* field, void* managedObj) noexcept {
    if (!field) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_static_set_value) return false;

    const StaticFieldMeta meta = InspectStaticFieldMeta(ex, field);
    if (!meta.isWritableStatic) {
        SX_LOG_ERROR("BoundField", "SetStatic() rejected: field is non-static, Literal (const), or HasFieldRVA.");
        return false;
    }
    if (meta.hasKnownKind && !meta.isReferenceType) {
        SX_LOG_ERROR("BoundField", "Reference/null SetStatic() rejected on value-type static field.");
        return false;
    }
    // IL2CPP VM ABI: reference-type static writes take Il2CppObject* (or nullptr) directly!
    ex.il2cpp_field_static_set_value(field, managedObj);
    return true;
}

bool BindingFieldStaticSetValueRaw(FieldInfo* field, const void* inBuffer, size_t inSize) noexcept {
    if (!field || !inBuffer || inSize == 0u) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_static_set_value) return false;

    const StaticFieldMeta meta = InspectStaticFieldMeta(ex, field);
    if (!meta.isWritableStatic) {
        SX_LOG_ERROR("BoundField", "SetStatic() rejected: field is non-static, Literal (const), or HasFieldRVA.");
        return false;
    }
    if (meta.hasKnownKind) {
        if (meta.isReferenceType) {
            SX_LOG_ERROR("BoundField", "Value SetStatic() rejected on reference-type static field.");
            return false;
        }
        if (meta.valueSize > inSize) {
            SX_LOG_ERROR("BoundField",
                         "SetStatic() value buffer too small (%zuB < %zuB managed value).",
                         inSize,
                         meta.valueSize);
            return false;
        }
    }
    ex.il2cpp_field_static_set_value(field, const_cast<void*>(inBuffer));
    return true;
}

bool BindingFieldStaticGetRaw(FieldInfo* field, void* outBuffer) noexcept {
    if (!field || !outBuffer) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_static_get_value) return false;
    const StaticFieldMeta meta = InspectStaticFieldMeta(ex, field);
    if (!meta.isStaticOrLiteral) return false;
    ex.il2cpp_field_static_get_value(field, outBuffer);
    return true;
}

bool BindingFieldStaticSetRaw(FieldInfo* field, const void* inBuffer) noexcept {
    if (!field || !inBuffer) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_static_set_value) return false;
    const StaticFieldMeta meta = InspectStaticFieldMeta(ex, field);
    if (!meta.isWritableStatic) return false;
    if (meta.hasKnownKind && meta.isReferenceType) {
        void* refObj = nullptr;
        std::memcpy(&refObj, inBuffer, sizeof(void*));
        ex.il2cpp_field_static_set_value(field, refObj);
        return true;
    }
    ex.il2cpp_field_static_set_value(field, const_cast<void*>(inBuffer));
    return true;
}

bool BindingMethodParamByRefInfo(const MethodInfo* method,
                                 uint32_t paramIndex,
                                 bool& outUnderlyingIsPtrOrIntPtr) noexcept {
    outUnderlyingIsPtrOrIntPtr = false;
    if (!method) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_param_count || !ex.il2cpp_method_get_param) return false;
    if (paramIndex >= ex.il2cpp_method_get_param_count(method)) return false;

    const Il2CppType* pType = ex.il2cpp_method_get_param(method, paramIndex);
    if (!pType) return false;

    if (ex.il2cpp_type_get_type) {
        const auto kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(pType) & 0xFF);
        outUnderlyingIsPtrOrIntPtr =
            (kind == TypeEnum::I || kind == TypeEnum::U ||
             kind == TypeEnum::Ptr || kind == TypeEnum::FnPtr);
    }
    return ex.il2cpp_type_is_byref && ex.il2cpp_type_is_byref(pType);
}

Il2CppObject* BindingRuntimeInvokeRaw(const MethodInfo* method,
                                      void* instance,
                                      void** params,
                                      Il2CppException** exc,
                                      bool& outInvoked) noexcept {
    outInvoked = false;
    if (!method) return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) return nullptr;
    outInvoked = true;
    return ex.il2cpp_runtime_invoke(method, instance, params, exc);
}

const MethodInfo* BindingResolveVirtualMethod(Il2CppObject* instance,
                                              const MethodInfo* method) noexcept {
    if (!instance || !method) return method;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_get_virtual_method) return method;
    const MethodInfo* resolved = ex.il2cpp_object_get_virtual_method(instance, method);
    return resolved ? resolved : method;
}

void* BindingUnboxRaw(Il2CppObject* obj) noexcept {
    if (!obj) return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_unbox) return nullptr;
    return ex.il2cpp_object_unbox(obj);
}

bool BindingVerifyTypeAbi(CppTypeAbi cpp,
                          const Il2CppType* ilType,
                          std::string_view context,
                          std::string& outReason) {
    return VerifyTypeAbi(GetExports(), cpp, ilType, context, outReason);
}

// =============================================================================
// BoundFieldBase Implementation
// =============================================================================
void BoundFieldBase::Reset() noexcept {
    std::lock_guard lock(GetBindingResolveMutex(this));
    state_.store(static_cast<uint8_t>(BindState::Unresolved), std::memory_order_release);
    isStatic_.store(false, std::memory_order_release);
    offset_.store(kUnresolved, std::memory_order_release);
    field_.store(nullptr, std::memory_order_release);
}

void BoundFieldBase::ResetFromNode(void* self) noexcept {
    static_cast<BoundFieldBase*>(self)->Reset();
}

void BoundFieldBase::SeedResolved(FieldInfo* field, size_t offset, bool isStatic) noexcept {
    std::lock_guard lock(GetBindingResolveMutex(this));
    RegisterBindingNode(&node_);
    state_.store(static_cast<uint8_t>(BindState::Unresolved), std::memory_order_release);
    isStatic_.store(isStatic, std::memory_order_release);
    offset_.store(field ? offset : kUnresolved, std::memory_order_release);
    field_.store(field, std::memory_order_release);
    state_.store(static_cast<uint8_t>(field ? BindState::Resolved : BindState::Failed),
                 std::memory_order_release);
}

void BoundFieldBase::AddFallback(TinyResolver<FieldInfo*> resolver) {
    if (!resolver.Valid()) return;
    std::lock_guard lock(GetBindingResolveMutex(this));
    if (!fallbacks_) {
        fallbacks_ = std::make_unique<std::vector<TinyResolver<FieldInfo*>>>();
    }
    fallbacks_->push_back(std::move(resolver));
    if (State() == BindState::Failed) {
        Reset();
    }
}

void BoundFieldBase::AppendFallbacks(ResolveChain<FieldInfo*> chain) {
    auto steps = chain.TakeSteps();
    for (auto& step : steps) {
        AddFallback(std::move(step));
    }
}

FieldInfo* BoundFieldBase::ResolveSlow() const noexcept {
    if (!IsInitialized()) {
        return nullptr;
    }

    std::lock_guard lock(GetBindingResolveMutex(this));
    const uint8_t curState = state_.load(std::memory_order_acquire);
    if (curState == static_cast<uint8_t>(BindState::Resolved)) {
        return field_.load(std::memory_order_acquire);
    }
    if (curState == static_cast<uint8_t>(BindState::Failed)) {
        return nullptr;
    }

    FieldInfo* resolved = nullptr;
    if (resolver_.Valid()) {
        resolved = resolver_.Invoke();
    } else if (hintOwner_ && hintName_) {
        resolved = FindFieldOnClass(hintOwner_->Raw(), hintName_);
    }

    if (!resolved && fallbacks_) {
        for (const auto& step : *fallbacks_) {
            if (FieldInfo* candidate = step.Invoke()) {
                resolved = candidate;
                break;
            }
        }
    }

    if (!IsInitialized()) {
        return nullptr;
    }

    RegisterBindingNode(&node_);

    if (resolved) {
        const Exports& ex = GetExports();
        bool isStatic = false;
        if (ex.il2cpp_field_get_flags) {
            const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(resolved));
            isStatic = (flags & FieldAttr::Static) != 0;
        }
        const size_t off = ex.il2cpp_field_get_offset ? ex.il2cpp_field_get_offset(resolved) : kUnresolved;

        isStatic_.store(isStatic, std::memory_order_release);
        offset_.store(off, std::memory_order_release);
        field_.store(resolved, std::memory_order_release);
        state_.store(static_cast<uint8_t>(BindState::Resolved), std::memory_order_release);
        return resolved;
    }

    isStatic_.store(false, std::memory_order_release);
    offset_.store(kUnresolved, std::memory_order_release);
    field_.store(nullptr, std::memory_order_release);
    state_.store(static_cast<uint8_t>(BindState::Failed), std::memory_order_release);
    return nullptr;
}

// =============================================================================
// BoundMethodBase Implementation
// =============================================================================
void BoundMethodBase::Reset() noexcept {
    std::lock_guard lock(GetBindingResolveMutex(this));
    state_.store(static_cast<uint8_t>(BindState::Unresolved), std::memory_order_release);
    method_.store(nullptr, std::memory_order_release);
}

void BoundMethodBase::ResetFromNode(void* self) noexcept {
    static_cast<BoundMethodBase*>(self)->Reset();
}

void BoundMethodBase::SeedResolved(const MethodInfo* method) noexcept {
    std::lock_guard lock(GetBindingResolveMutex(this));
    RegisterBindingNode(&node_);
    state_.store(static_cast<uint8_t>(BindState::Unresolved), std::memory_order_release);
    method_.store(method, std::memory_order_release);
    state_.store(static_cast<uint8_t>(method ? BindState::Resolved : BindState::Failed),
                 std::memory_order_release);
}

void BoundMethodBase::AddFallback(TinyResolver<const MethodInfo*> resolver) {
    if (!resolver.Valid()) return;
    std::lock_guard lock(GetBindingResolveMutex(this));
    if (!fallbacks_) {
        fallbacks_ = std::make_unique<std::vector<TinyResolver<const MethodInfo*>>>();
    }
    fallbacks_->push_back(std::move(resolver));
    if (State() == BindState::Failed) {
        Reset();
    }
}

void BoundMethodBase::AppendFallbacks(ResolveChain<const MethodInfo*> chain) {
    auto steps = chain.TakeSteps();
    for (auto& step : steps) {
        AddFallback(std::move(step));
    }
}

const MethodInfo* BoundMethodBase::ResolveSlow() const noexcept {
    if (!IsInitialized()) {
        return nullptr;
    }

    std::lock_guard lock(GetBindingResolveMutex(this));
    const uint8_t curState = state_.load(std::memory_order_acquire);
    if (curState == static_cast<uint8_t>(BindState::Resolved)) {
        return method_.load(std::memory_order_acquire);
    }
    if (curState == static_cast<uint8_t>(BindState::Failed)) {
        return nullptr;
    }

    const MethodInfo* resolved = nullptr;
    if (resolver_.Valid()) {
        resolved = resolver_.Invoke();
    } else if (hintOwner_ && hintName_) {
        resolved = FindMethodOnClass(hintOwner_->Raw(), hintName_, hintArgCount_);
    }

    if (!resolved && fallbacks_) {
        for (const auto& step : *fallbacks_) {
            if (const MethodInfo* candidate = step.Invoke()) {
                resolved = candidate;
                break;
            }
        }
    }

    if (!IsInitialized()) {
        return nullptr;
    }

    RegisterBindingNode(&node_);

    if (resolved) {
        method_.store(resolved, std::memory_order_release);
        state_.store(static_cast<uint8_t>(BindState::Resolved), std::memory_order_release);
        return resolved;
    }

    method_.store(nullptr, std::memory_order_release);
    state_.store(static_cast<uint8_t>(BindState::Failed), std::memory_order_release);
    return nullptr;
}

} // namespace Detail

// =============================================================================
// BoundClass Implementation
// =============================================================================
void BoundClass::Reset() noexcept {
    std::lock_guard lock(GetBindingResolveMutex(this));
    state_.store(static_cast<uint8_t>(BindState::Unresolved), std::memory_order_release);
    cached_.store(nullptr, std::memory_order_release);
}

void BoundClass::ResetFromNode(void* self) noexcept {
    static_cast<BoundClass*>(self)->Reset();
}

void BoundClass::SeedResolved(Il2CppClass* cls) noexcept {
    std::lock_guard lock(GetBindingResolveMutex(this));
    Detail::RegisterBindingNode(&node_);
    state_.store(static_cast<uint8_t>(BindState::Unresolved), std::memory_order_release);
    cached_.store(cls, std::memory_order_release);
    state_.store(static_cast<uint8_t>(cls ? BindState::Resolved : BindState::Failed),
                 std::memory_order_release);
}

void BoundClass::AddFallback(Detail::TinyResolver<Il2CppClass*> resolver) {
    if (!resolver.Valid()) return;
    std::lock_guard lock(GetBindingResolveMutex(this));
    if (!fallbacks_) {
        fallbacks_ = std::make_unique<std::vector<Detail::TinyResolver<Il2CppClass*>>>();
    }
    fallbacks_->push_back(std::move(resolver));
    if (State() == BindState::Failed) {
        Reset();
    }
}

void BoundClass::AppendFallbacks(ResolveChain<Il2CppClass*> chain) {
    auto steps = chain.TakeSteps();
    for (auto& step : steps) {
        AddFallback(std::move(step));
    }
}

BoundClass& BoundClass::Or(const char* assemblyName, const char* ns, const char* className) {
    AddFallback(Detail::TinyResolver<Il2CppClass*>([assemblyName, ns, className]() noexcept -> Il2CppClass* {
        return Detail::FindClassByName(assemblyName, ns, className);
    }));
    return *this;
}

BoundClass& BoundClass::Or(const char* nsOrAssembly, const char* classNameOrFullName) {
    AddFallback(Detail::TinyResolver<Il2CppClass*>([nsOrAssembly, classNameOrFullName]() noexcept -> Il2CppClass* {
        return Detail::FindClassByTwoArgs(nsOrAssembly, classNameOrFullName);
    }));
    return *this;
}

BoundClass& BoundClass::Or(ResolveChain<Il2CppClass*> chain) {
    AppendFallbacks(std::move(chain));
    return *this;
}

Il2CppClass* BoundClass::ResolveSlow() const noexcept {
    if (!IsInitialized()) {
        return nullptr;
    }

    std::lock_guard lock(GetBindingResolveMutex(this));
    const uint8_t curState = state_.load(std::memory_order_acquire);
    if (curState == static_cast<uint8_t>(BindState::Resolved)) {
        return cached_.load(std::memory_order_acquire);
    }
    if (curState == static_cast<uint8_t>(BindState::Failed)) {
        return nullptr;
    }

    Il2CppClass* resolved = nullptr;
    if (resolver_.Valid()) {
        resolved = resolver_.Invoke();
    } else if (hintName_) {
        if (twoArgMode_) {
            resolved = Detail::FindClassByTwoArgs(hintNamespace_, hintName_);
        } else if (hintAssembly_ == nullptr && hintNamespace_ == nullptr) {
            resolved = Detail::FindClassByFullName(hintName_);
        } else {
            resolved = Detail::FindClassByName(hintAssembly_, hintNamespace_, hintName_);
        }
    }

    if (!resolved && fallbacks_) {
        for (const auto& step : *fallbacks_) {
            if (Il2CppClass* candidate = step.Invoke()) {
                resolved = candidate;
                break;
            }
        }
    }

    if (!IsInitialized()) {
        return nullptr;
    }

    Detail::RegisterBindingNode(&node_);

    if (resolved) {
        cached_.store(resolved, std::memory_order_release);
        state_.store(static_cast<uint8_t>(BindState::Resolved), std::memory_order_release);
        return resolved;
    }

    cached_.store(nullptr, std::memory_order_release);
    state_.store(static_cast<uint8_t>(BindState::Failed), std::memory_order_release);
    return nullptr;
}

// =============================================================================
// BindingHealthReport & BindingSet Implementation
// =============================================================================
std::string BindingHealthReport::Format() const {
    char hdr[128]{};
    std::snprintf(hdr, sizeof(hdr),
                  "BindingHealthReport: %zu/%zu resolved, %zu failed",
                  resolved, total, failed);
    std::string out(hdr);

    for (const auto& f : failures) {
        out.append("\n  [FAIL] [");
        out.append(BindingKindName(f.kind));
        out.append("] ");
        out.append(f.label.empty() ? "<unnamed>" : f.label);
        out.append(" - ");
        out.append(f.reason);

        if (!f.candidates.empty()) {
            out.append("\n         Closest candidates:");
            for (size_t i = 0; i < f.candidates.size(); ++i) {
                char idxBuf[16]{};
                std::snprintf(idxBuf, sizeof(idxBuf), "\n           %zu. ", i + 1u);
                out.append(idxBuf);
                out.append(f.candidates[i]);
            }
        }
    }
    return out;
}

std::string BindingSet::DefaultFieldLabel(const Detail::BoundFieldBase& b) {
    std::string out;
    if (const BoundClass* owner = b.HintOwner()) {
        if (owner->HintName()) {
            if (owner->HintNamespace() && owner->HintNamespace()[0] != '\0' && !owner->IsTwoArgHint()) {
                out.append(owner->HintNamespace());
                out.push_back('.');
            }
            out.append(owner->HintName());
            out.push_back('.');
        }
    }
    if (b.HintName()) {
        out.append(b.HintName());
    } else if (out.empty()) {
        out = "<field>";
    }
    return out;
}

std::string BindingSet::DefaultMethodLabel(const Detail::BoundMethodBase& b) {
    std::string out;
    if (const BoundClass* owner = b.HintOwner()) {
        if (owner->HintName()) {
            if (owner->HintNamespace() && owner->HintNamespace()[0] != '\0' && !owner->IsTwoArgHint()) {
                out.append(owner->HintNamespace());
                out.push_back('.');
            }
            out.append(owner->HintName());
            out.push_back('.');
        }
    }
    if (b.HintName()) {
        out.append(b.HintName());
    } else if (out.empty()) {
        out = "<method>";
    }
    return out;
}

BindingSet& BindingSet::Add(BoundClass& binding, std::string_view label) {
    Entry e{};
    e.kind         = BindingKind::Class;
    e.classBinding = &binding;
    if (!label.empty()) {
        e.label = std::string(label);
    } else if (binding.HintName()) {
        if (binding.HintNamespace() && binding.HintNamespace()[0] != '\0' &&
            !(binding.IsTwoArgHint() && EndsWithIgnoreCase(binding.HintNamespace(), ".dll"))) {
            e.label.append(binding.HintNamespace());
            e.label.push_back('.');
        }
        e.label.append(binding.HintName());
    } else {
        e.label = "<class>";
    }
    entries_.push_back(std::move(e));
    return *this;
}

BindingSet& BindingSet::Add(BoundClass& binding, std::string_view label, ResolveChain<Il2CppClass*> fallbacks) {
    binding.Or(std::move(fallbacks));
    return Add(binding, label);
}

BindingHealthReport BindingSet::ResolveAll() const {
    BindingHealthReport report{};
    report.total = entries_.size();

    const Exports& ex = GetExports();

    for (const auto& entry : entries_) {
        if (entry.kind == BindingKind::Class) {
            Il2CppClass* cls = entry.classBinding ? entry.classBinding->Raw() : nullptr;
            if (cls != nullptr) {
                ++report.resolved;
            } else {
                ++report.failed;
                BindingFailure fail{};
                fail.kind       = BindingKind::Class;
                fail.label      = entry.label;
                fail.reason     = "class not found";
                fail.candidates = CollectTopClassCandidates(ex, entry.classBinding, entry.label);
                report.failures.push_back(std::move(fail));
            }
            continue;
        }

        if (entry.kind == BindingKind::Field) {
            FieldInfo* field = entry.fieldBinding ? entry.fieldBinding->Raw() : nullptr;
            Il2CppClass* ownerCls = (entry.fieldBinding && entry.fieldBinding->HintOwner())
                ? entry.fieldBinding->HintOwner()->Raw()
                : nullptr;
            const std::string_view fieldTargetName =
                (entry.fieldBinding && entry.fieldBinding->HintName())
                    ? std::string_view(entry.fieldBinding->HintName())
                    : ShortNameFromLabel(entry.label);

            if (!field) {
                ++report.failed;
                BindingFailure fail{};
                fail.kind  = BindingKind::Field;
                fail.label = entry.label;
                if (!ownerCls && entry.fieldBinding && entry.fieldBinding->HintOwner()) {
                    fail.reason = "owner class unresolved";
                } else {
                    fail.reason = ownerCls
                        ? ("field not found on '" + FormatClassFullName(ex, ownerCls) + "'")
                        : "field not found";
                    fail.candidates = CollectTopFieldCandidates(
                        ex, ownerCls, fieldTargetName, entry.returnOrFieldAbi, entry.expectedStatic);
                }
                report.failures.push_back(std::move(fail));
                continue;
            }

            // Bind-time ABI & static-expectation verification
            std::string abiReason;
            bool abiOk = true;
            const bool isStatic = entry.fieldBinding->IsStatic();
            if (entry.expectedStatic == ExpectedStatic::Static && !isStatic) {
                abiOk = false;
                abiReason = "static mismatch (expected static field, metadata is instance)";
            } else if (entry.expectedStatic == ExpectedStatic::Instance && isStatic) {
                abiOk = false;
                abiReason = "static mismatch (expected instance field, metadata is static)";
            }

            if (abiOk && ex.il2cpp_field_get_type) {
                const Il2CppType* fType = ex.il2cpp_field_get_type(field);
                abiOk = VerifyTypeAbi(ex, entry.returnOrFieldAbi, fType, "field type", abiReason);
            }

            if (abiOk) {
                ++report.resolved;
            } else {
                ++report.failed;
                BindingFailure fail{};
                fail.kind       = BindingKind::Field;
                fail.label      = entry.label;
                fail.reason     = std::move(abiReason);
                Il2CppClass* candOwner = ownerCls
                    ? ownerCls
                    : (ex.il2cpp_field_get_parent ? ex.il2cpp_field_get_parent(field) : nullptr);
                fail.candidates = CollectTopFieldCandidates(
                    ex, candOwner, fieldTargetName, entry.returnOrFieldAbi, entry.expectedStatic);
                report.failures.push_back(std::move(fail));
            }
            continue;
        }

        if (entry.kind == BindingKind::Method) {
            const MethodInfo* method = entry.methodBinding ? entry.methodBinding->Raw() : nullptr;
            Il2CppClass* ownerCls = (entry.methodBinding && entry.methodBinding->HintOwner())
                ? entry.methodBinding->HintOwner()->Raw()
                : nullptr;
            const std::string_view methodTargetName =
                (entry.methodBinding && entry.methodBinding->HintName())
                    ? std::string_view(entry.methodBinding->HintName())
                    : ShortNameFromLabel(entry.label);

            if (!method) {
                ++report.failed;
                BindingFailure fail{};
                fail.kind  = BindingKind::Method;
                fail.label = entry.label;
                if (!ownerCls && entry.methodBinding && entry.methodBinding->HintOwner()) {
                    fail.reason = "owner class unresolved";
                } else {
                    fail.reason = ownerCls
                        ? ("method not found on '" + FormatClassFullName(ex, ownerCls) + "'")
                        : "method not found";
                    fail.candidates = CollectTopMethodCandidates(
                        ex, ownerCls, methodTargetName, entry.expectedArgCount, entry.expectedStatic);
                }
                report.failures.push_back(std::move(fail));
                continue;
            }

            // Bind-time ABI verification: param count, static mismatch, return type, parameter types
            std::string abiReason;
            bool abiOk = true;

            bool isStatic = false;
            if (ex.il2cpp_method_is_instance) {
                isStatic = !ex.il2cpp_method_is_instance(method);
            } else if (ex.il2cpp_method_get_flags) {
                isStatic = (ex.il2cpp_method_get_flags(method, nullptr) & MethodAttr::Static) != 0;
            }

            if (entry.expectedStatic == ExpectedStatic::Static && !isStatic) {
                abiOk = false;
                abiReason = "static mismatch (expected static method, metadata is instance)";
            } else if (entry.expectedStatic == ExpectedStatic::Instance && isStatic) {
                abiOk = false;
                abiReason = "static mismatch (expected instance method, metadata is static)";
            }

            if (abiOk && ex.il2cpp_method_get_param_count) {
                const uint32_t actualArgs = ex.il2cpp_method_get_param_count(method);
                if (static_cast<size_t>(actualArgs) != entry.expectedArgCount) {
                    abiOk = false;
                    char buf[128]{};
                    std::snprintf(buf, sizeof(buf),
                                  "param count mismatch (expected %zu, metadata has %u)",
                                  entry.expectedArgCount, actualArgs);
                    abiReason = buf;
                }
            }

            if (abiOk && ex.il2cpp_method_get_return_type) {
                const Il2CppType* retType = ex.il2cpp_method_get_return_type(method);
                abiOk = VerifyTypeAbi(ex, entry.returnOrFieldAbi, retType, "return type", abiReason);
            }

            if (abiOk && ex.il2cpp_method_get_param) {
                for (size_t i = 0; i < entry.paramAbis.size(); ++i) {
                    const Il2CppType* pType = ex.il2cpp_method_get_param(method, static_cast<uint32_t>(i));
                    char pCtx[32]{};
                    std::snprintf(pCtx, sizeof(pCtx), "param[%zu]", i);
                    if (!VerifyTypeAbi(ex, entry.paramAbis[i], pType, pCtx, abiReason)) {
                        abiOk = false;
                        break;
                    }
                }
            }

            if (abiOk) {
                ++report.resolved;
            } else {
                ++report.failed;
                BindingFailure fail{};
                fail.kind       = BindingKind::Method;
                fail.label      = entry.label;
                fail.reason     = std::move(abiReason);
                Il2CppClass* candOwner = ownerCls
                    ? ownerCls
                    : (ex.il2cpp_method_get_declaring_type ? ex.il2cpp_method_get_declaring_type(method) : nullptr);
                fail.candidates = CollectTopMethodCandidates(
                    ex, candOwner, methodTargetName, entry.expectedArgCount, entry.expectedStatic);
                report.failures.push_back(std::move(fail));
            }
        }
    }

    return report;
}

void BindingSet::ResetAll() noexcept {
    for (const auto& entry : entries_) {
        if (entry.kind == BindingKind::Class && entry.classBinding) {
            entry.classBinding->Reset();
        } else if (entry.kind == BindingKind::Field && entry.fieldBinding) {
            entry.fieldBinding->Reset();
        } else if (entry.kind == BindingKind::Method && entry.methodBinding) {
            entry.methodBinding->Reset();
        }
    }
}

} // namespace Sx
