#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace Sx {

namespace {

struct InflateMethodKey {
    const MethodInfo*         method = nullptr;
    std::vector<Il2CppClass*> args;

    bool operator==(const InflateMethodKey& other) const noexcept {
        return method == other.method && args == other.args;
    }
};

struct InflateMethodKeyHash {
    size_t operator()(const InflateMethodKey& key) const noexcept {
        size_t h = std::hash<const void*>{}(key.method);
        for (Il2CppClass* c : key.args) {
            const size_t hc = std::hash<const void*>{}(c);
            constexpr size_t kGoldenRatio = static_cast<size_t>(0x9e3779b97f4a7c15ULL);
            h ^= hc + kGoldenRatio + (h << 6) + (h >> 2);
        }
        return h;
    }
};

std::shared_mutex g_methodInflateMutex;
std::unordered_map<InflateMethodKey, const MethodInfo*, InflateMethodKeyHash> g_methodInflateCache;
std::once_flag g_methodHookOnce;

void ClearMethodCaches() {
    std::unique_lock lock(g_methodInflateMutex);
    g_methodInflateCache.clear();
}

void EnsureMethodShutdownHook() {
    std::call_once(g_methodHookOnce, []() {
        RegisterShutdownHook(&ClearMethodCaches);
    });
}

} // namespace

namespace Detail {

Il2CppObject* RuntimeInvokeRaw(const MethodInfo* method,
                               void* instance,
                               void** params,
                               Il2CppException** exc) noexcept {
    if (exc) *exc = nullptr;
    if (!method || !IsInitialized()) return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) return nullptr;
    return ex.il2cpp_runtime_invoke(method, instance, params, exc);
}

bool RuntimeInvokeRawChecked(const MethodInfo* method,
                             void* instance,
                             void** params,
                             Il2CppObject*& outRet,
                             Il2CppException*& outExc) noexcept {
    outRet = nullptr;
    outExc = nullptr;
    if (!method || !IsInitialized()) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) return false;
    outRet = ex.il2cpp_runtime_invoke(method, instance, params, &outExc);
    return true;
}

void* ObjectUnboxRaw(Il2CppObject* obj) noexcept {
    if (!obj) return nullptr;
    const Exports& ex = GetExports();
    return ex.il2cpp_object_unbox ? ex.il2cpp_object_unbox(obj) : nullptr;
}

bool ValidateRuntimeReturnUnboxSize(Il2CppObject* retObj, size_t expectedSize) noexcept {
    if (!retObj) return false;
    const Exports& ex = GetExports();
    if (ex.il2cpp_object_get_class) {
        Il2CppClass* cls = ex.il2cpp_object_get_class(retObj);
        if (!cls) return false;
        if (ex.il2cpp_class_is_valuetype && !ex.il2cpp_class_is_valuetype(cls)) {
            return false;
        }
        if (ex.il2cpp_class_value_size) {
            uint32_t align = 0u;
            const int32_t sz = ex.il2cpp_class_value_size(cls, &align);
            if (sz > 0 && static_cast<size_t>(sz) < expectedSize) {
                return false;
            }
        }
    }
    return true;
}

bool MethodParamByRefInfoRaw(const MethodInfo* method,
                             uint32_t index,
                             bool& outIsPointerOrIntPtr) noexcept {
    outIsPointerOrIntPtr = false;
    if (!method) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_param || !ex.il2cpp_type_is_byref) return false;
    if (ex.il2cpp_method_get_param_count && index >= ex.il2cpp_method_get_param_count(method)) {
        return false;
    }
    const Il2CppType* pt = ex.il2cpp_method_get_param(method, index);
    if (!pt || !ex.il2cpp_type_is_byref(pt)) return false;
    if (ex.il2cpp_type_get_type) {
        const TypeEnum k = static_cast<TypeEnum>(ex.il2cpp_type_get_type(pt) & 0xFF);
        outIsPointerOrIntPtr =
            (k == TypeEnum::I || k == TypeEnum::U || k == TypeEnum::Ptr || k == TypeEnum::FnPtr);
    }
    return true;
}

} // namespace Detail

std::string_view Method::Name() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_name) return {};
    const char* n = ex.il2cpp_method_get_name(raw_);
    return n ? std::string_view(n) : std::string_view{};
}

Sx::Class Method::DeclaringClass() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (ex.il2cpp_method_get_declaring_type) {
        return Sx::Class(ex.il2cpp_method_get_declaring_type(raw_));
    }
    return GetClass();
}

Sx::Class Method::GetClass() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (ex.il2cpp_method_get_class) {
        if (Il2CppClass* c = ex.il2cpp_method_get_class(raw_)) {
            return Sx::Class(c);
        }
    }
    if (ex.il2cpp_method_get_declaring_type) {
        return Sx::Class(ex.il2cpp_method_get_declaring_type(raw_));
    }
    return {};
}

Sx::Type Method::ReturnType() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_return_type) return {};
    return Sx::Type(ex.il2cpp_method_get_return_type(raw_));
}

uint32_t Method::ParamCount() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_param_count) return 0;
    return ex.il2cpp_method_get_param_count(raw_);
}

Sx::Type Method::ParamType(uint32_t index) const noexcept {
    if (!raw_ || index >= ParamCount()) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_param) return {};
    return Sx::Type(ex.il2cpp_method_get_param(raw_, index));
}

std::string_view Method::ParamName(uint32_t index) const noexcept {
    if (!raw_ || index >= ParamCount()) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_param_name) return {};
    const char* n = ex.il2cpp_method_get_param_name(raw_, index);
    return n ? std::string_view(n) : std::string_view{};
}

uint32_t Method::Flags() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_flags) return 0;
    return ex.il2cpp_method_get_flags(raw_, nullptr);
}

uint32_t Method::ImplFlags() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_flags) return 0;
    uint32_t iflags = 0;
    (void)ex.il2cpp_method_get_flags(raw_, &iflags);
    return iflags;
}

bool Method::IsStatic() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    if (ex.il2cpp_method_is_instance) {
        return !ex.il2cpp_method_is_instance(raw_);
    }
    return (Flags() & MethodAttr::Static) != 0;
}

bool Method::IsVirtual() const noexcept {
    return (Flags() & MethodAttr::Virtual) != 0;
}

bool Method::IsAbstract() const noexcept {
    return (Flags() & MethodAttr::Abstract) != 0;
}

bool Method::IsGeneric() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_method_is_generic ? ex.il2cpp_method_is_generic(raw_) : false;
}

bool Method::IsInflated() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_method_is_inflated ? ex.il2cpp_method_is_inflated(raw_) : false;
}

Il2CppMethodPointer Method::MethodPointer() const noexcept {
    if (!raw_) return nullptr;
    // Across all IL2CPP versions (Unity 5.x - Unity 6), MethodInfo::methodPointer is at offset 0.
    void* rawPtr = nullptr;
    std::memcpy(&rawPtr, raw_, sizeof(rawPtr));
    return reinterpret_cast<Il2CppMethodPointer>(SX_SIGN_PAC_FN(rawPtr));
}

uintptr_t Method::VA() const noexcept {
    return reinterpret_cast<uintptr_t>(SX_STRIP_PAC(MethodPointer()));
}

uintptr_t Method::RVA() const noexcept {
    const uintptr_t va = VA();
    if (va == 0) return 0;
    const uintptr_t base = ModuleBase();
    if (base == 0 || va < base) return 0;
    return va - base;
}

std::string Method::AccessName() const {
    if (!raw_) return {};

    std::string result;
    result.reserve(40);
    auto appendPart = [&result](std::string_view part) {
        if (!result.empty()) result.push_back(' ');
        result.append(part);
    };

    const uint32_t attrs = Flags();
    const uint32_t access = attrs & MethodAttr::AccessMask;

    switch (access) {
        case MethodAttr::Private:
            appendPart("private");
            break;
        case MethodAttr::Public:
            appendPart("public");
            break;
        case MethodAttr::Family:
            appendPart("protected");
            break;
        case MethodAttr::Assem:
        case MethodAttr::FamAndAssem:
            appendPart("internal");
            break;
        case MethodAttr::FamOrAssem:
            appendPart("protected internal");
            break;
        default:
            break;
    }

    if ((attrs & MethodAttr::Static) != 0) {
        appendPart("static");
    }

    if ((attrs & MethodAttr::Abstract) != 0) {
        appendPart("abstract");
        if ((attrs & MethodAttr::VtableLayoutMask) == MethodAttr::ReuseSlot) {
            appendPart("override");
        }
    } else if ((attrs & MethodAttr::Final) != 0) {
        if ((attrs & MethodAttr::VtableLayoutMask) == MethodAttr::ReuseSlot) {
            appendPart("sealed override");
        }
    } else if ((attrs & MethodAttr::Virtual) != 0) {
        if ((attrs & MethodAttr::VtableLayoutMask) == MethodAttr::NewSlot) {
            appendPart("virtual");
        } else {
            appendPart("override");
        }
    }

    if ((attrs & MethodAttr::PinvokeImpl) != 0) {
        appendPart("extern");
    }

    return result;
}

std::string Method::Pattern() const {
    if (!raw_) return {};
    std::string out;
    out.push_back('{');
    out.append(PatternFormat(AccessName()));
    out.append(", ");
    out.append(PatternFormat(ReturnType().PatternFullName()));
    out.append(", ");
    out.append(PatternFormat(Name()));
    out.append(", {");

    const uint32_t count = ParamCount();
    for (uint32_t i = 0; i < count; ++i) {
        if (i > 0) out.append(", ");
        out.append(PatternFormat(ParamType(i).PatternFullName()));
    }
    out.append("}}");
    return out;
}

std::string Method::Dump() const {
    if (!raw_) return {};
    // Fast metadata-only signature dump (zero reflection calls)
    std::string out = AccessName();
    if (!out.empty()) out.push_back(' ');
    out.append(ReturnType().FullName());
    out.push_back(' ');
    out.append(Name());
    out.push_back('(');

    const uint32_t count = ParamCount();
    for (uint32_t i = 0; i < count; ++i) {
        if (i > 0) out.append(", ");
        out.append(ParamType(i).FullName());
        const std::string_view pName = ParamName(i);
        if (!pName.empty()) {
            out.push_back(' ');
            out.append(pName);
        }
    }
    out.push_back(')');
    return out;
}

Sx::Object Method::ReflectionObject() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_object) return {};
    Il2CppReflectionMethod* refl = ex.il2cpp_method_get_object(raw_, GetClass().Raw());
    return Sx::Object(reinterpret_cast<Il2CppObject*>(refl));
}

Method Method::FromReflection(Il2CppReflectionMethod* reflectionMethod) noexcept {
    if (!reflectionMethod) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_method_get_from_reflection) return {};
    return Method(ex.il2cpp_method_get_from_reflection(reflectionMethod));
}

Method Method::Inflate(std::span<const Sx::Class> typeArgs) const {
    if (!raw_) return {};
    if (typeArgs.empty()) return *this;

    EnsureMethodShutdownHook();

    InflateMethodKey key;
    key.method = raw_;
    key.args.reserve(typeArgs.size());
    for (const Sx::Class& cls : typeArgs) {
        if (!cls.Valid()) return {};
        key.args.push_back(cls.Raw());
    }

    {
        std::shared_lock lock(g_methodInflateMutex);
        if (auto it = g_methodInflateCache.find(key); it != g_methodInflateCache.end()) {
            return Method(it->second);
        }
    }

    // Perform IL2CPP reflection inflation outside any lock to avoid deadlocks.
    const Exports& ex = GetExports();
    if (!ex.il2cpp_array_new || !ex.il2cpp_method_get_from_reflection) {
        return {};
    }

    Sx::Object reflObj = ReflectionObject();
    if (!reflObj.Valid()) return {};

    const GcRoot<Il2CppObject> reflRoot(reflObj.Raw());
    Sx::Class reflClass = Sx::Object(reflRoot.Valid() ? reflRoot.Get() : reflObj.Raw()).GetClass();
    Method makeGeneric = reflClass.Method("MakeGenericMethod", 1);
    if (!makeGeneric.Valid()) return {};

    Sx::Class systemTypeClass = Sx::Class::WellKnown::Type();
    if (!systemTypeClass.Valid()) return {};

    Il2CppArray* arr = ex.il2cpp_array_new(systemTypeClass.Raw(), static_cast<Il2CppArraySize>(typeArgs.size()));
    if (!arr) return {};

    const GcRoot<Il2CppArray> arrRoot(arr);
    const uint32_t headerSize = Layout().arrayHeaderSize;
    for (size_t i = 0; i < typeArgs.size(); ++i) {
        Sx::Object tObj = typeArgs[i].GetType().ReflectionObject();
        if (!tObj.Valid()) return {};
        Il2CppArray* liveArr = arrRoot.Valid() ? arrRoot.Get() : arr;
        auto** elems = reinterpret_cast<Il2CppObject**>(reinterpret_cast<uint8_t*>(liveArr) + headerSize);
        GcWriteField(liveArr, reinterpret_cast<void**>(&elems[i]), tObj.Raw());
    }

    const Sx::Object liveRefl(reflRoot.Valid() ? reflRoot.Get() : reflObj.Raw());
    Il2CppArray* liveArr = arrRoot.Valid() ? arrRoot.Get() : arr;
    auto res = makeGeneric.TryRuntimeInvoke<Il2CppReflectionMethod*>(liveRefl, liveArr);
    if (!res.Ok() || !res.Value()) return {};

    const MethodInfo* inflated = ex.il2cpp_method_get_from_reflection(res.Value());
    if (inflated) {
        std::unique_lock lock(g_methodInflateMutex);
        g_methodInflateCache.emplace(std::move(key), inflated);
    }
    return Method(inflated);
}

} // namespace Sx
