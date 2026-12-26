#include "../../include/SxIL2CPP/API/Domain.hpp"
#include "../../include/SxIL2CPP/API/Assembly.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Query.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"

#include <algorithm>
#include <cstring>
#include <string>

namespace Sx {

Domain Domain::Current() noexcept {
    if (Il2CppDomain* cached = RawDomain()) {
        return Domain(cached);
    }
    const Exports& ex = GetExports();
    return Domain(ex.il2cpp_domain_get ? ex.il2cpp_domain_get() : nullptr);
}

std::vector<Assembly> Domain::Assemblies() const {
    std::vector<Assembly> result;
    if (!raw_) return result;

    const Exports& ex = GetExports();
    if (!ex.il2cpp_domain_get_assemblies) return result;

    size_t count = 0;
    const Il2CppAssembly** list = ex.il2cpp_domain_get_assemblies(raw_, &count);
    if (!list || count == 0) return result;

    result.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        if (list[i]) {
            result.emplace_back(list[i]);
        }
    }
    return result;
}

Assembly Domain::OpenAssembly(std::string_view name) const {
    if (!raw_ || name.empty()) return {};

    const Exports& ex = GetExports();
    if (ex.il2cpp_domain_assembly_open) {
        char stackBuf[256];
        std::string heapBuf;
        const char* nameCStr = nullptr;
        if (name.size() < sizeof(stackBuf)) {
            std::memcpy(stackBuf, name.data(), name.size());
            stackBuf[name.size()] = '\0';
            nameCStr = stackBuf;
        } else {
            heapBuf.assign(name);
            nameCStr = heapBuf.c_str();
        }
        if (const Il2CppAssembly* asmPtr = ex.il2cpp_domain_assembly_open(raw_, nameCStr)) {
            return Assembly(asmPtr);
        }
    }

    // Fallback: match against loaded assemblies by image name.
    Image img = FindImage(name);
    return img ? img.GetAssembly() : Assembly{};
}

Image Domain::FindImage(std::string_view name) const {
    if (!raw_ || name.empty()) return {};
    return Image::Find(name);
}

Class Domain::FindClass(const ClassQuery& q) const {
    if (!raw_) return {};

    // Fast path for the active root domain: uses MetadataIndex candidate narrowing.
    if (raw_ == Domain::Current().Raw()) {
        return q.Find(Image{});
    }

    const bool unique = q.RequiresUnique();
    Class match{};
    for (const Assembly& asmHandle : Assemblies()) {
        const Image img = asmHandle.GetImage();
        if (!img.Valid()) continue;
        const size_t count = img.ClassCount();
        for (size_t i = 0; i < count; ++i) {
            const Class cls = img.ClassAt(i);
            if (!cls.Valid() || !q.Matches(cls)) continue;
            if (!unique) return cls;
            if (match.Valid()) return {};
            match = cls;
        }
    }
    return match;
}

std::vector<Class> Domain::FindClasses(const ClassQuery& q) const {
    if (!raw_) return {};

    if (raw_ == Domain::Current().Raw()) {
        return q.FindAll(Image{});
    }

    std::vector<Class> matches;
    for (const Assembly& asmHandle : Assemblies()) {
        const Image img = asmHandle.GetImage();
        if (!img.Valid()) continue;
        const size_t count = img.ClassCount();
        for (size_t i = 0; i < count; ++i) {
            const Class cls = img.ClassAt(i);
            if (cls.Valid() && q.Matches(cls)) {
                matches.push_back(cls);
            }
        }
    }
    return matches;
}

ScoredClassMatch Domain::FindBestClass(const ClassQuery& q, float minScore, float minMargin) const {
    if (!raw_) return {};

    if (raw_ == Domain::Current().Raw()) {
        return q.FindBest(Image{}, minScore, minMargin);
    }

    std::vector<ScoredClassMatch> scored;
    for (const Assembly& asmHandle : Assemblies()) {
        const Image img = asmHandle.GetImage();
        if (!img.Valid()) continue;
        const size_t count = img.ClassCount();
        for (size_t i = 0; i < count; ++i) {
            const Class cls = img.ClassAt(i);
            if (!cls.Valid() || !q.Matches(cls)) continue;
            scored.push_back(ScoredClassMatch{cls, q.Score(cls), 0.0f});
        }
    }

    if (scored.empty()) return {};

    std::stable_sort(scored.begin(), scored.end(), [](const ScoredClassMatch& a, const ScoredClassMatch& b) {
        return a.score > b.score;
    });

    ScoredClassMatch best = scored[0];
    best.runnerUpScore = (scored.size() >= 2u) ? scored[1].score : 0.0f;
    if (best.score < minScore || best.Margin() < minMargin) {
        return {};
    }
    return best;
}

} // namespace Sx
