#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Assembly.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Domain.hpp"
#include "../../include/SxIL2CPP/API/Query.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace Sx {

namespace {

struct StringHash {
    using is_transparent = void;
    size_t operator()(std::string_view sv) const noexcept {
        return std::hash<std::string_view>{}(sv);
    }
};

struct ClassCacheKey {
    const Il2CppImage* image = nullptr;
    std::string        name;

    bool operator==(const ClassCacheKey& other) const noexcept {
        return image == other.image && name == other.name;
    }
};

struct ClassCacheKeyView {
    const Il2CppImage* image = nullptr;
    std::string_view   name{};
};

struct ClassCacheKeyHash {
    using is_transparent = void;

    [[nodiscard]] static size_t HashParts(const Il2CppImage* img, std::string_view nm) noexcept {
        const size_t h1 = std::hash<const void*>{}(img);
        const size_t h2 = std::hash<std::string_view>{}(nm);
        constexpr size_t kGoldenRatio = static_cast<size_t>(0x9e3779b97f4a7c15ULL);
        return h1 ^ (h2 + kGoldenRatio + (h1 << 6) + (h1 >> 2));
    }

    size_t operator()(const ClassCacheKey& key) const noexcept {
        return HashParts(key.image, key.name);
    }

    size_t operator()(const ClassCacheKeyView& key) const noexcept {
        return HashParts(key.image, key.name);
    }
};

struct ClassCacheKeyEqual {
    using is_transparent = void;

    bool operator()(const ClassCacheKey& a, const ClassCacheKey& b) const noexcept {
        return a.image == b.image && a.name == b.name;
    }

    bool operator()(const ClassCacheKey& a, const ClassCacheKeyView& b) const noexcept {
        return a.image == b.image && a.name == b.name;
    }

    bool operator()(const ClassCacheKeyView& a, const ClassCacheKey& b) const noexcept {
        return a.image == b.image && a.name == b.name;
    }
};

std::shared_mutex g_imageCacheMutex;
std::unordered_map<std::string, const Il2CppImage*, StringHash, std::equal_to<>> g_imageByNameCache;
std::unordered_map<ClassCacheKey, Il2CppClass*, ClassCacheKeyHash, ClassCacheKeyEqual> g_classByNameCache;
std::once_flag g_imageHookOnce;

void ClearImageCaches() {
    std::unique_lock lock(g_imageCacheMutex);
    g_imageByNameCache.clear();
    g_classByNameCache.clear();
}

void EnsureShutdownHookRegistered() {
    std::call_once(g_imageHookOnce, []() {
        RegisterShutdownHook(&ClearImageCaches);
    });
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

std::string_view StripDllSuffix(std::string_view s) noexcept {
    if (s.size() > 4 && EqualsIgnoreCase(s.substr(s.size() - 4), ".dll")) {
        return s.substr(0, s.size() - 4);
    }
    return s;
}

Il2CppClass* ClassFromNameView(const Exports& ex,
                               const Il2CppImage* img,
                               std::string_view ns,
                               std::string_view name) {
    if (!img || !ex.il2cpp_class_from_name) return nullptr;
    char nsStack[256];
    char nameStack[256];
    std::string nsHeap;
    std::string nameHeap;

    const char* nsCStr = "";
    if (!ns.empty()) {
        if (ns.size() < sizeof(nsStack)) {
            std::memcpy(nsStack, ns.data(), ns.size());
            nsStack[ns.size()] = '\0';
            nsCStr = nsStack;
        } else {
            nsHeap.assign(ns);
            nsCStr = nsHeap.c_str();
        }
    }

    const char* nameCStr = "";
    if (!name.empty()) {
        if (name.size() < sizeof(nameStack)) {
            std::memcpy(nameStack, name.data(), name.size());
            nameStack[name.size()] = '\0';
            nameCStr = nameStack;
        } else {
            nameHeap.assign(name);
            nameCStr = nameHeap.c_str();
        }
    }

    return ex.il2cpp_class_from_name(img, nsCStr, nameCStr);
}

Il2CppClass* ResolveClassByNameUncached(const Il2CppImage* img, std::string_view fullName) {
    if (!img || fullName.empty()) return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_from_name) return nullptr;

    // 1. Direct nested syntax with '/' or '+' (e.g., "Namespace.Outer/Inner" or "Outer+Inner")
    const size_t nestedSep = fullName.find_first_of("/+");
    if (nestedSep != std::string_view::npos) {
        const std::string_view outerPart = fullName.substr(0, nestedSep);
        const std::string_view innerChain = fullName.substr(nestedSep + 1);
        Il2CppClass* outer = ResolveClassByNameUncached(img, outerPart);
        if (!outer) return nullptr;

        Class cur(outer);
        size_t pos = 0;
        while (pos < innerChain.size() && cur.Valid()) {
            const size_t next = innerChain.find_first_of("/+", pos);
            const std::string_view seg = (next == std::string_view::npos)
                                             ? innerChain.substr(pos)
                                             : innerChain.substr(pos, next - pos);
            cur = cur.NestedClass(seg);
            if (next == std::string_view::npos) break;
            pos = next + 1;
        }
        return cur.Raw();
    }

    // 2. Try standard "Namespace.Name" split at the last '.'
    const size_t lastDot = fullName.rfind('.');
    if (lastDot == std::string_view::npos) {
        return ClassFromNameView(ex, img, {}, fullName);
    }

    if (Il2CppClass* direct = ClassFromNameView(ex, img, fullName.substr(0, lastDot), fullName.substr(lastDot + 1))) {
        return direct;
    }

    // 3. Nested class using '.' separator: "Namespace.Outer.Inner" or "Outer.Inner"
    // Walk dots from left to right to find the outermost valid class, then descend NestedClass().
    size_t split = lastDot;
    while (split != std::string_view::npos) {
        const std::string_view prefix = fullName.substr(0, split);
        const size_t prefixDot = prefix.rfind('.');
        const std::string_view nsView = (prefixDot == std::string_view::npos)
                                            ? std::string_view{}
                                            : prefix.substr(0, prefixDot);
        const std::string_view outerView = (prefixDot == std::string_view::npos)
                                               ? prefix
                                               : prefix.substr(prefixDot + 1);

        if (Il2CppClass* outer = ClassFromNameView(ex, img, nsView, outerView)) {
            Class cur(outer);
            size_t pos = split + 1;
            while (pos < fullName.size() && cur.Valid()) {
                const size_t next = fullName.find('.', pos);
                const std::string_view seg = (next == std::string_view::npos)
                                                 ? fullName.substr(pos)
                                                 : fullName.substr(pos, next - pos);
                cur = cur.NestedClass(seg);
                if (next == std::string_view::npos) break;
                pos = next + 1;
            }
            if (cur.Valid()) {
                return cur.Raw();
            }
        }

        if (prefixDot == std::string_view::npos) break;
        split = prefixDot;
    }

    return nullptr;
}

} // namespace

Image Image::Find(std::string_view name) {
    if (name.empty()) return {};
    EnsureShutdownHookRegistered();

    {
        std::shared_lock lock(g_imageCacheMutex);
#if defined(__cpp_lib_generic_unordered_lookup) && (__cpp_lib_generic_unordered_lookup >= 201811L)
        const auto it = g_imageByNameCache.find(name);
#else
        const auto it = g_imageByNameCache.find(std::string(name));
#endif
        if (it != g_imageByNameCache.end()) {
            return Image(it->second);
        }
    }

    // Compute outside any lock
    const std::string_view stripped = StripDllSuffix(name);
    const std::vector<Image> allImages = All();
    const Il2CppImage* found = nullptr;

    // Exact match first
    for (const Image& img : allImages) {
        const std::string_view imgName = img.Name();
        if (imgName == name || StripDllSuffix(imgName) == stripped) {
            found = img.Raw();
            break;
        }
    }

    // Case-insensitive fallback
    if (!found) {
        for (const Image& img : allImages) {
            const std::string_view imgName = img.Name();
            if (EqualsIgnoreCase(imgName, name) || EqualsIgnoreCase(StripDllSuffix(imgName), stripped)) {
                found = img.Raw();
                break;
            }
        }
    }

    if (found) {
        std::unique_lock lock(g_imageCacheMutex);
        g_imageByNameCache.emplace(std::string(name), found);
    }

    return Image(found);
}

std::vector<Image> Image::All() {
    std::vector<Image> result;
    Domain dom = Domain::Current();
    if (!dom.Valid()) return result;

    const std::vector<Assembly> assemblies = dom.Assemblies();
    result.reserve(assemblies.size());
    for (const Assembly& asmHandle : assemblies) {
        Image img = asmHandle.GetImage();
        if (img.Valid()) {
            result.push_back(img);
        }
    }
    return result;
}

Image Image::Corlib() {
    const Exports& ex = GetExports();
    if (ex.il2cpp_get_corlib) {
        if (const Il2CppImage* img = ex.il2cpp_get_corlib()) {
            return Image(img);
        }
    }
    return Find("mscorlib.dll");
}

Image Image::AssemblyCSharp() {
    return Find("Assembly-CSharp.dll");
}

Image Image::UnityCore() {
    return Find("UnityEngine.CoreModule.dll");
}

std::string_view Image::Name() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_image_get_name) return {};
    const char* n = ex.il2cpp_image_get_name(raw_);
    return n ? std::string_view(n) : std::string_view{};
}

std::string_view Image::FileName() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_image_get_filename) return Name();
    const char* n = ex.il2cpp_image_get_filename(raw_);
    return n ? std::string_view(n) : std::string_view{};
}

Assembly Image::GetAssembly() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_image_get_assembly) return {};
    return Assembly(ex.il2cpp_image_get_assembly(raw_));
}

size_t Image::ClassCount() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_image_get_class_count) return 0;
    return ex.il2cpp_image_get_class_count(raw_);
}

Sx::Class Image::ClassAt(size_t index) const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_image_get_class || !ex.il2cpp_image_get_class_count) return {};
    if (index >= ex.il2cpp_image_get_class_count(raw_)) return {};
    return Sx::Class(ex.il2cpp_image_get_class(raw_, index));
}

Sx::Class Image::GetClass(std::string_view ns, std::string_view name) const {
    if (!raw_ || name.empty()) return {};
    const Exports& ex = GetExports();
    return Sx::Class(ClassFromNameView(ex, raw_, ns, name));
}

Sx::Class Image::Class(std::string_view fullName) const {
    if (!raw_ || fullName.empty()) return {};
    EnsureShutdownHookRegistered();

#if defined(__cpp_lib_generic_unordered_lookup) && (__cpp_lib_generic_unordered_lookup >= 201811L)
    const ClassCacheKeyView lookupKey{raw_, fullName};
#else
    const ClassCacheKey lookupKey{raw_, std::string(fullName)};
#endif
    {
        std::shared_lock lock(g_imageCacheMutex);
        if (auto it = g_classByNameCache.find(lookupKey); it != g_classByNameCache.end()) {
            return Sx::Class(it->second);
        }
    }

    // Resolve outside unique lock to prevent IL2CPP deadlocks
    Il2CppClass* resolved = ResolveClassByNameUncached(raw_, fullName);
    if (resolved) {
        std::unique_lock lock(g_imageCacheMutex);
        g_classByNameCache.emplace(ClassCacheKey{raw_, std::string(fullName)}, resolved);
    }
    return Sx::Class(resolved);
}

Sx::Class Image::FindClass(const ClassQuery& query) const {
    if (!raw_) return {};
    const size_t count = ClassCount();
    const bool unique = query.RequiresUnique();
    Sx::Class match{};

    for (size_t i = 0; i < count; ++i) {
        Sx::Class cls = ClassAt(i);
        if (!cls.Valid() || !query.Matches(cls)) continue;
        if (!unique) {
            return cls;
        }
        if (match.Valid()) {
            // More than one match violates Unique()
            return {};
        }
        match = cls;
    }
    return match;
}

std::vector<Sx::Class> Image::FindClasses(const ClassQuery& query) const {
    std::vector<Sx::Class> matches;
    if (!raw_) return matches;

    const size_t count = ClassCount();
    for (size_t i = 0; i < count; ++i) {
        Sx::Class cls = ClassAt(i);
        if (cls.Valid() && query.Matches(cls)) {
            matches.push_back(cls);
        }
    }
    return matches;
}

} // namespace Sx
