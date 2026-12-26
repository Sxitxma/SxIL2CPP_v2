#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

namespace Sx {

namespace {

RuntimeLayout g_layout{};

// Minimal ABI view matching Il2CppType's leading layout (data ptr + bits)
// used only as a safe fallback for open SZARRAY element inspection.
struct TypeDataView {
    const void* data;
    uint32_t    bits;
};

struct InstanceFieldInfo {
    FieldInfo*        field  = nullptr;
    const Il2CppType* type   = nullptr;
    const char*       name   = nullptr;
    size_t            offset = RuntimeLayout::kInvalidOffset;
    TypeEnum          kind   = TypeEnum::End;
};

constexpr size_t AlignUpSize(size_t value, size_t align) noexcept {
    return (align > 1u) ? ((value + align - 1u) & ~(align - 1u)) : value;
}

size_t ProbeFieldOffset(const Exports& ex,
                        Il2CppClass* klass,
                        std::initializer_list<const char*> candidateNames) noexcept {
    if (!klass || !ex.il2cpp_class_get_field_from_name || !ex.il2cpp_field_get_offset) {
        return RuntimeLayout::kInvalidOffset;
    }

    for (const char* name : candidateNames) {
        if (!name) continue;
        // Walk class and its base classes in case a field moved to a parent in another runtime version.
        for (Il2CppClass* cur = klass; cur != nullptr;
             cur = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr) {
            if (FieldInfo* field = ex.il2cpp_class_get_field_from_name(cur, name)) {
                if (ex.il2cpp_field_get_flags) {
                    const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
                    if ((flags & FieldAttr::Static) != 0) {
                        continue; // Never return static field offsets as instance offsets.
                    }
                }
                return ex.il2cpp_field_get_offset(field);
            }
            if (ex.il2cpp_class_get_parent && ex.il2cpp_class_get_parent(cur) == cur) {
                break;
            }
        }
    }
    return RuntimeLayout::kInvalidOffset;
}

void CollectInstanceFields(const Exports& ex,
                           Il2CppClass* klass,
                           std::vector<InstanceFieldInfo>& out) noexcept {
    out.clear();
    if (!klass || !ex.il2cpp_class_get_fields) return;

    void* iter = nullptr;
    while (FieldInfo* f = ex.il2cpp_class_get_fields(klass, &iter)) {
        if (ex.il2cpp_field_get_flags) {
            const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(f));
            if ((flags & FieldAttr::Static) != 0) {
                continue;
            }
        }

        InstanceFieldInfo info{};
        info.field  = f;
        info.name   = ex.il2cpp_field_get_name ? ex.il2cpp_field_get_name(f) : nullptr;
        info.offset = ex.il2cpp_field_get_offset ? ex.il2cpp_field_get_offset(f) : RuntimeLayout::kInvalidOffset;
        info.type   = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(f) : nullptr;
        if (info.type && ex.il2cpp_type_get_type) {
            info.kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(info.type) & 0xFF);
        }
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            out.push_back(info);
        } catch (...) {
            break;
        }
#else
        out.push_back(info);
#endif
    }
}

bool IsIntPtrKind(TypeEnum kind) noexcept {
    return kind == TypeEnum::I || kind == TypeEnum::U;
}

bool IsObjectField(const Exports& ex, const InstanceFieldInfo& f) noexcept {
    if (f.kind == TypeEnum::Object) return true;
    if (f.kind == TypeEnum::Class && f.type && ex.il2cpp_class_from_type &&
        ex.il2cpp_class_get_name && ex.il2cpp_class_get_namespace) {
        if (Il2CppClass* cls = ex.il2cpp_class_from_type(f.type)) {
            const char* ns = ex.il2cpp_class_get_namespace(cls);
            const char* nm = ex.il2cpp_class_get_name(cls);
            if (ns && nm && std::strcmp(ns, "System") == 0 && std::strcmp(nm, "Object") == 0) {
                return true;
            }
        }
    }
    return false;
}

// Inspects the element TypeEnum of an SZARRAY field type safely across both closed and open generic arrays.
TypeEnum GetSzArrayElementKind(const Exports& ex, const Il2CppType* arrayType) noexcept {
    if (!arrayType || !ex.il2cpp_type_get_type) return TypeEnum::End;

    // 1. Prefer official element-class export when available.
    if (ex.il2cpp_type_get_class_or_element_class && ex.il2cpp_class_get_type) {
        if (Il2CppClass* elemCls = ex.il2cpp_type_get_class_or_element_class(arrayType)) {
            if (const Il2CppType* elemType = ex.il2cpp_class_get_type(elemCls)) {
                const auto ek = static_cast<TypeEnum>(ex.il2cpp_type_get_type(elemType) & 0xFF);
                if (ek != TypeEnum::SzArray && ek != TypeEnum::Array && ek != TypeEnum::End) {
                    return ek;
                }
            }
        }
    }

    // 2. Try il2cpp_class_from_type -> il2cpp_class_get_element_class.
    if (ex.il2cpp_class_from_type && ex.il2cpp_class_get_element_class && ex.il2cpp_class_get_type) {
        if (Il2CppClass* arrCls = ex.il2cpp_class_from_type(arrayType)) {
            if (Il2CppClass* elemCls = ex.il2cpp_class_get_element_class(arrCls)) {
                if (elemCls != arrCls) {
                    if (const Il2CppType* elemType = ex.il2cpp_class_get_type(elemCls)) {
                        const auto ek = static_cast<TypeEnum>(ex.il2cpp_type_get_type(elemType) & 0xFF);
                        if (ek != TypeEnum::End) {
                            return ek;
                        }
                    }
                }
            }
        }
    }

    // 3. Fallback for open generic SZARRAY (e.g., Dictionary<TKey,TValue>.Entry[]):
    //    Il2CppType::data holds const Il2CppType* elementType.
    const auto arrKind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(arrayType) & 0xFF);
    if (arrKind == TypeEnum::SzArray &&
        Platform::SafeMem::IsReadable(arrayType, sizeof(TypeDataView))) {
        TypeDataView view{};
        if (Platform::SafeMem::ReadNoFault(arrayType, view) &&
            view.data != nullptr &&
            Platform::SafeMem::IsReadable(view.data, sizeof(TypeDataView))) {
            const auto* elemType = reinterpret_cast<const Il2CppType*>(view.data);
            return static_cast<TypeEnum>(ex.il2cpp_type_get_type(elemType) & 0xFF);
        }
    }

    return TypeEnum::End;
}

void ProbeMethodAbi(const Exports& ex, const Il2CppImage* corlib) noexcept {
    // Safe defaults: Unity 2021.2+ / Unity 6 layout
    g_layout.staticMethodHasDummyThis = false;
    g_layout.methodInfoSize = (sizeof(void*) == 8) ? 88u : 48u;

    if (!corlib || !ex.il2cpp_class_from_name || !ex.il2cpp_class_get_methods ||
        !ex.il2cpp_method_get_name || !ex.il2cpp_method_get_declaring_type) {
        return;
    }

    Il2CppClass* objClass = ex.il2cpp_class_from_name(corlib, "System", "Object");
    if (!objClass) return;

    const MethodInfo* methods[16]{};
    size_t methodCount = 0;
    void* iter = nullptr;
    while (methodCount < 16) {
        const MethodInfo* m = ex.il2cpp_class_get_methods(objClass, &iter);
        if (!m) break;
        methods[methodCount++] = m;
    }
    if (methodCount == 0) return;

    // Probe MethodInfo header layout via pointer-equality only (zero dereference of unknown pointers):
    //   Unity <2021.2:  [0]=methodPointer, [1]=invoker, [2]=name, [3]=klass
    //   Unity >=2021.2: [0]=methodPointer, [1]=virtualMethodPointer, [2]=invoker, [3]=name, [4]=klass
    size_t baseSize = g_layout.methodInfoSize;
    for (size_t i = 0; i < methodCount; ++i) {
        const MethodInfo* m = methods[i];
        const char* expectedName = ex.il2cpp_method_get_name(m);
        Il2CppClass* expectedKlass = ex.il2cpp_method_get_declaring_type(m);
        if (!expectedName || !expectedKlass) continue;

        const void* words[5]{};
        if (!Platform::SafeMem::ReadNoFault(m, words)) {
            continue;
        }
        if (words[3] == expectedName && words[4] == expectedKlass) {
            g_layout.staticMethodHasDummyThis = false;
            baseSize = (sizeof(void*) == 8) ? 88u : 48u;
            break;
        }
        if (words[2] == expectedName && words[3] == expectedKlass) {
            g_layout.staticMethodHasDummyThis = true;
            baseSize = (sizeof(void*) == 8) ? 80u : 44u;
            break;
        }
    }

    g_layout.methodInfoSize = baseSize;

    // Refine MethodInfo size when IL2CPP allocates contiguous MethodInfo slabs (e.g., 96B on Unity 6).
    if (methodCount >= 4) {
        size_t candidateStride = 0;
        size_t matchingPairs = 0;
        for (size_t i = 0; i + 1 < methodCount; ++i) {
            const uintptr_t a = reinterpret_cast<uintptr_t>(methods[i]);
            const uintptr_t b = reinterpret_cast<uintptr_t>(methods[i + 1]);
            if (b <= a) continue;
            const size_t delta = static_cast<size_t>(b - a);
            if (delta < baseSize || delta > 128u || (delta % sizeof(void*)) != 0) continue;
            if (candidateStride == 0) {
                candidateStride = delta;
                matchingPairs = 1;
            } else if (delta == candidateStride) {
                ++matchingPairs;
            } else {
                candidateStride = 0;
                matchingPairs = 0;
                break;
            }
        }
        if (candidateStride != 0 && matchingPairs >= 3) {
            g_layout.methodInfoSize = candidateStride;
        }
    }
}

void ProbeNullableLayout(const Exports& ex, const Il2CppImage* corlib) noexcept {
    // Tier 3 default: follows detected BCL era (CoreFX >=2021.2 puts hasValue first; Mono <2021.2 puts value first).
    g_layout.nullableHasValueFirst = !g_layout.staticMethodHasDummyThis;
    g_layout.nullableSource        = LayoutSource::Fallback;

    if (!corlib || !ex.il2cpp_class_from_name) return;
    Il2CppClass* nullableClass = ex.il2cpp_class_from_name(corlib, "System", "Nullable`1");
    if (!nullableClass) return;

    // Tier 1: Multi-name probe (CoreFX / Mono / .NET 4.x)
    const size_t offHas = ProbeFieldOffset(ex, nullableClass, {"hasValue", "has_value", "_hasValue"});
    const size_t offVal = ProbeFieldOffset(ex, nullableClass, {"value", "_value"});
    if (offHas != RuntimeLayout::kInvalidOffset &&
        offVal != RuntimeLayout::kInvalidOffset &&
        offHas != offVal) {
        g_layout.nullableHasValueFirst = (offHas < offVal);
        g_layout.nullableSource        = LayoutSource::Name;
        return;
    }

    // Collect instance fields for uninflated name declaration order + Tier 2 structural probing.
    std::vector<InstanceFieldInfo> fields;
    CollectInstanceFields(ex, nullableClass, fields);
    if (fields.empty()) return;

    // Tier 1b: uninflated Nullable`1 where field offsets may be equal — inspect named declaration order.
    for (const auto& f : fields) {
        if (!f.name) continue;
        if (std::strcmp(f.name, "hasValue") == 0 ||
            std::strcmp(f.name, "has_value") == 0 ||
            std::strcmp(f.name, "_hasValue") == 0) {
            g_layout.nullableHasValueFirst = true;
            g_layout.nullableSource        = LayoutSource::Name;
            return;
        }
        if (std::strcmp(f.name, "value") == 0 ||
            std::strcmp(f.name, "_value") == 0) {
            g_layout.nullableHasValueFirst = false;
            g_layout.nullableSource        = LayoutSource::Name;
            return;
        }
    }

    // Tier 2: Structural Type-Signature Probing (survives obfuscated corlib field names).
    size_t boolIdx = static_cast<size_t>(-1);
    size_t valIdx  = static_cast<size_t>(-1);
    for (size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].kind == TypeEnum::Boolean) {
            if (boolIdx == static_cast<size_t>(-1)) boolIdx = i;
        } else if (fields[i].kind != TypeEnum::End) {
            if (valIdx == static_cast<size_t>(-1)) valIdx = i;
        }
    }

    if (boolIdx != static_cast<size_t>(-1) && valIdx != static_cast<size_t>(-1)) {
        const size_t bOff = fields[boolIdx].offset;
        const size_t vOff = fields[valIdx].offset;
        if (bOff != RuntimeLayout::kInvalidOffset &&
            vOff != RuntimeLayout::kInvalidOffset &&
            bOff != vOff) {
            g_layout.nullableHasValueFirst = (bOff < vOff);
        } else {
            g_layout.nullableHasValueFirst = (boolIdx < valIdx);
        }
        g_layout.nullableSource = LayoutSource::Structural;
    } else if (fields[0].kind != TypeEnum::End) {
        g_layout.nullableHasValueFirst = (fields[0].kind == TypeEnum::Boolean);
        g_layout.nullableSource        = LayoutSource::Structural;
    }
}

void ProbeListLayout(const Exports& ex, const Il2CppImage* corlib, size_t objHdr, size_t ptrSize) noexcept {
    auto& out = g_layout.list;
    Il2CppClass* listClass = (corlib && ex.il2cpp_class_from_name)
        ? ex.il2cpp_class_from_name(corlib, "System.Collections.Generic", "List`1")
        : nullptr;

    // Tier 1: Multi-name probe (CoreFX / Mono / Unity 6)
    if (listClass) {
        out.items   = ProbeFieldOffset(ex, listClass, {"_items", "items"});
        out.size    = ProbeFieldOffset(ex, listClass, {"_size", "size"});
        out.version = ProbeFieldOffset(ex, listClass, {"_version", "version"});

        if (out.items != RuntimeLayout::kInvalidOffset &&
            out.size  != RuntimeLayout::kInvalidOffset) {
            out.source = LayoutSource::Name;
        } else {
            // Tier 2: Structural Type-Signature Probing (survives obfuscated corlib)
            // Sole SZARRAY = items; first I4 = size; second I4 = version.
            std::vector<InstanceFieldInfo> fields;
            CollectInstanceFields(ex, listClass, fields);

            size_t szArrayCount = 0;
            size_t soleSzArrayOff = RuntimeLayout::kInvalidOffset;
            size_t firstI4 = RuntimeLayout::kInvalidOffset;
            size_t secondI4 = RuntimeLayout::kInvalidOffset;

            for (const auto& f : fields) {
                if (f.offset == RuntimeLayout::kInvalidOffset) continue;
                if (f.kind == TypeEnum::SzArray) {
                    ++szArrayCount;
                    if (szArrayCount == 1) soleSzArrayOff = f.offset;
                } else if (f.kind == TypeEnum::I4) {
                    if (firstI4 == RuntimeLayout::kInvalidOffset) {
                        firstI4 = f.offset;
                    } else if (secondI4 == RuntimeLayout::kInvalidOffset) {
                        secondI4 = f.offset;
                    }
                }
            }

            bool structuralHit = false;
            if (out.items == RuntimeLayout::kInvalidOffset && szArrayCount == 1) {
                out.items = soleSzArrayOff;
                structuralHit = true;
            }
            if (out.size == RuntimeLayout::kInvalidOffset && firstI4 != RuntimeLayout::kInvalidOffset) {
                out.size = firstI4;
                structuralHit = true;
            }
            if (out.version == RuntimeLayout::kInvalidOffset && secondI4 != RuntimeLayout::kInvalidOffset) {
                out.version = secondI4;
            }

            if (structuralHit &&
                out.items != RuntimeLayout::kInvalidOffset &&
                out.size  != RuntimeLayout::kInvalidOffset) {
                out.source = LayoutSource::Structural;
            }
        }
    }

    // Tier 3: Arch-verified safe fallback defaults
    if (out.items == RuntimeLayout::kInvalidOffset || out.size == RuntimeLayout::kInvalidOffset) {
        if (out.items == RuntimeLayout::kInvalidOffset) {
            out.items = objHdr;
        }
        if (out.size == RuntimeLayout::kInvalidOffset) {
            out.size = objHdr + ptrSize;
        }
        if (out.version == RuntimeLayout::kInvalidOffset) {
            out.version = objHdr + ptrSize + 4u;
        }
        out.source = LayoutSource::Fallback;
    }
}

bool ProbeDictionaryEntryFreeUsesNext(const Exports& ex, Il2CppClass* dictClass) noexcept {
    // Tier 3 default follows BCL era: CoreFX (>=2021.2) uses uint hashCode + next < -1; Mono (<2021.2) uses int hashCode < 0.
    const bool fallbackCoreFx = !g_layout.staticMethodHasDummyThis;
    if (!dictClass) return fallbackCoreFx;

    // Tier 1: Inspect nested Dictionary`2.Entry struct's leading hashCode field type (U4 = CoreFX, I4 = Mono).
    if (ex.il2cpp_class_get_nested_types && ex.il2cpp_class_get_fields) {
        Il2CppClass* namedEntry      = nullptr;
        Il2CppClass* structuralEntry = nullptr;
        void*        nIter           = nullptr;

        while (Il2CppClass* nested = ex.il2cpp_class_get_nested_types(dictClass, &nIter)) {
            const char* nm = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(nested) : nullptr;
            if (nm && (std::strcmp(nm, "Entry") == 0 || std::strncmp(nm, "Entry`", 6) == 0)) {
                namedEntry = nested;
                break;
            }
            if (!structuralEntry &&
                (!ex.il2cpp_class_is_valuetype || ex.il2cpp_class_is_valuetype(nested))) {
                std::vector<InstanceFieldInfo> nFields;
                CollectInstanceFields(ex, nested, nFields);
                if (nFields.size() >= 4u &&
                    (nFields[0].kind == TypeEnum::U4 || nFields[0].kind == TypeEnum::I4) &&
                    nFields[1].kind == TypeEnum::I4) {
                    structuralEntry = nested;
                }
            }
        }

        if (Il2CppClass* entryCls = namedEntry ? namedEntry : structuralEntry) {
            std::vector<InstanceFieldInfo> eFields;
            CollectInstanceFields(ex, entryCls, eFields);
            size_t   bestOff  = RuntimeLayout::kInvalidOffset;
            TypeEnum bestKind = TypeEnum::End;
            for (const auto& f : eFields) {
                if (f.kind != TypeEnum::U4 && f.kind != TypeEnum::I4) continue;
                if (bestKind == TypeEnum::End ||
                    (f.offset != RuntimeLayout::kInvalidOffset && f.offset < bestOff)) {
                    bestOff  = f.offset;
                    bestKind = f.kind;
                }
            }
            if (bestKind == TypeEnum::U4) return true;
            if (bestKind == TypeEnum::I4) return false;
        }
    }

    // Tier 2: Inspect Dictionary`2 field naming convention (_entries/_buckets = CoreFX, entries/buckets = Mono).
    if (ProbeFieldOffset(ex, dictClass, {"_entries", "_buckets"}) != RuntimeLayout::kInvalidOffset) {
        return true;
    }
    if (ProbeFieldOffset(ex, dictClass, {"entries", "buckets"}) != RuntimeLayout::kInvalidOffset) {
        return false;
    }

    return fallbackCoreFx;
}

void ProbeDictionaryLayout(const Exports& ex, const Il2CppImage* corlib, size_t objHdr, size_t ptrSize) noexcept {
    auto& out = g_layout.dictionary;
    Il2CppClass* dictClass = (corlib && ex.il2cpp_class_from_name)
        ? ex.il2cpp_class_from_name(corlib, "System.Collections.Generic", "Dictionary`2")
        : nullptr;

    out.entryFreeUsesNext = ProbeDictionaryEntryFreeUsesNext(ex, dictClass);

    // Tier 1: Multi-name probe (CoreFX / Mono / Unity 6)
    if (dictClass) {
        out.buckets   = ProbeFieldOffset(ex, dictClass, {"_buckets", "buckets"});
        out.entries   = ProbeFieldOffset(ex, dictClass, {"_entries", "entries"});
        out.count     = ProbeFieldOffset(ex, dictClass, {"_count", "count"});
        out.freeList  = ProbeFieldOffset(ex, dictClass, {"_freeList", "freeList"});
        out.freeCount = ProbeFieldOffset(ex, dictClass, {"_freeCount", "freeCount"});
        out.version   = ProbeFieldOffset(ex, dictClass, {"_version", "version"});
        out.comparer  = ProbeFieldOffset(ex, dictClass, {"_comparer", "comparer"});
        out.keys      = ProbeFieldOffset(ex, dictClass, {"_keys", "keys"});
        out.values    = ProbeFieldOffset(ex, dictClass, {"_values", "values"});

        if (out.buckets != RuntimeLayout::kInvalidOffset &&
            out.entries != RuntimeLayout::kInvalidOffset &&
            out.count   != RuntimeLayout::kInvalidOffset) {
            out.source = LayoutSource::Name;
        } else {
            // Tier 2: Structural Type-Signature Probing (survives obfuscated corlib)
            // SZARRAY of I4 = buckets; SZARRAY of ValueType/non-I4 = entries;
            // sequential I4 fields = count / freeList / freeCount / version.
            std::vector<InstanceFieldInfo> fields;
            CollectInstanceFields(ex, dictClass, fields);

            std::vector<size_t> unknownSzArrays;
            size_t i4Offsets[4]{
                RuntimeLayout::kInvalidOffset,
                RuntimeLayout::kInvalidOffset,
                RuntimeLayout::kInvalidOffset,
                RuntimeLayout::kInvalidOffset,
            };
            size_t i4Count = 0;

            for (const auto& f : fields) {
                if (f.offset == RuntimeLayout::kInvalidOffset) continue;
                if (f.kind == TypeEnum::SzArray) {
                    const TypeEnum elemKind = GetSzArrayElementKind(ex, f.type);
                    if (elemKind == TypeEnum::I4) {
                        if (out.buckets == RuntimeLayout::kInvalidOffset) {
                            out.buckets = f.offset;
                        }
                    } else if (elemKind != TypeEnum::End) {
                        if (out.entries == RuntimeLayout::kInvalidOffset) {
                            out.entries = f.offset;
                        }
                    } else {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
                        try {
                            unknownSzArrays.push_back(f.offset);
                        } catch (...) {
                        }
#else
                        unknownSzArrays.push_back(f.offset);
#endif
                    }
                } else if (f.kind == TypeEnum::I4 && i4Count < 4) {
                    i4Offsets[i4Count++] = f.offset;
                }
            }

            // If SZARRAY element types could not be resolved, assign in declaration order.
            for (size_t off : unknownSzArrays) {
                if (out.buckets == RuntimeLayout::kInvalidOffset) {
                    out.buckets = off;
                } else if (out.entries == RuntimeLayout::kInvalidOffset && off != out.buckets) {
                    out.entries = off;
                }
            }

            if (out.count     == RuntimeLayout::kInvalidOffset) out.count     = i4Offsets[0];
            if (out.freeList  == RuntimeLayout::kInvalidOffset) out.freeList  = i4Offsets[1];
            if (out.freeCount == RuntimeLayout::kInvalidOffset) out.freeCount = i4Offsets[2];
            if (out.version   == RuntimeLayout::kInvalidOffset) out.version   = i4Offsets[3];

            if (out.buckets != RuntimeLayout::kInvalidOffset &&
                out.entries != RuntimeLayout::kInvalidOffset &&
                out.count   != RuntimeLayout::kInvalidOffset) {
                out.source = LayoutSource::Structural;
            }
        }
    }

    // Tier 3: Arch-verified safe fallback defaults
    if (out.buckets == RuntimeLayout::kInvalidOffset ||
        out.entries == RuntimeLayout::kInvalidOffset ||
        out.count   == RuntimeLayout::kInvalidOffset) {
        if (out.buckets   == RuntimeLayout::kInvalidOffset) out.buckets   = objHdr;
        if (out.entries   == RuntimeLayout::kInvalidOffset) out.entries   = objHdr + ptrSize;
        if (out.count     == RuntimeLayout::kInvalidOffset) out.count     = objHdr + 2u * ptrSize;
        if (out.freeList  == RuntimeLayout::kInvalidOffset) out.freeList  = objHdr + 2u * ptrSize + 4u;
        if (out.freeCount == RuntimeLayout::kInvalidOffset) out.freeCount = objHdr + 2u * ptrSize + 8u;
        if (out.version   == RuntimeLayout::kInvalidOffset) out.version   = objHdr + 2u * ptrSize + 12u;
        out.source = LayoutSource::Fallback;
    }
}

void ProbeDelegateLayouts(const Exports& ex, const Il2CppImage* corlib, size_t objHdr, size_t ptrSize) noexcept {
    auto& dl = g_layout.delegate;
    auto& mc = g_layout.multicastDelegate;

    Il2CppClass* delClass = (corlib && ex.il2cpp_class_from_name)
        ? ex.il2cpp_class_from_name(corlib, "System", "Delegate")
        : nullptr;

    // --- System.Delegate ---
    if (delClass) {
        // Tier 1: Multi-name probes (Mono / CoreFX / Unity 6)
        dl.methodPtr          = ProbeFieldOffset(ex, delClass, {"method_ptr", "_methodPtr"});
        dl.invokeImpl         = ProbeFieldOffset(ex, delClass, {"invoke_impl", "_invokeImpl"});
        dl.target             = ProbeFieldOffset(ex, delClass, {"m_target", "_target"});
        dl.method             = ProbeFieldOffset(ex, delClass, {"method", "_method"});
        dl.delegateTrampoline = ProbeFieldOffset(ex, delClass, {"delegate_trampoline"});
        dl.extraArg           = ProbeFieldOffset(ex, delClass, {"extra_arg"});
        dl.methodCode         = ProbeFieldOffset(ex, delClass, {"method_code", "_methodBase"});
        dl.interpMethod       = ProbeFieldOffset(ex, delClass, {"interp_method"});
        dl.interpInvokeImpl   = ProbeFieldOffset(ex, delClass, {"interp_invoke_impl"});
        dl.methodInfo         = ProbeFieldOffset(ex, delClass, {"method_info"});
        dl.originalMethodInfo = ProbeFieldOffset(ex, delClass, {"original_method_info"});
        dl.data               = ProbeFieldOffset(ex, delClass, {"data"});
        dl.methodIsVirtual    = ProbeFieldOffset(ex, delClass, {"method_is_virtual"});

        if (dl.methodPtr  != RuntimeLayout::kInvalidOffset &&
            dl.invokeImpl != RuntimeLayout::kInvalidOffset &&
            dl.target     != RuntimeLayout::kInvalidOffset &&
            dl.method     != RuntimeLayout::kInvalidOffset) {
            dl.source = LayoutSource::Name;
        } else {
            // Tier 2: Structural Type-Signature Probing (survives obfuscated corlib)
            // First I/U = methodPtr, second I/U = invokeImpl, first Object = target, third I/U = method.
            std::vector<InstanceFieldInfo> fields;
            CollectInstanceFields(ex, delClass, fields);

            size_t intPtrIdx = 0;
            for (const auto& f : fields) {
                if (f.offset == RuntimeLayout::kInvalidOffset) continue;
                if (IsIntPtrKind(f.kind)) {
                    if (intPtrIdx == 0 && dl.methodPtr == RuntimeLayout::kInvalidOffset) {
                        dl.methodPtr = f.offset;
                    } else if (intPtrIdx == 1 && dl.invokeImpl == RuntimeLayout::kInvalidOffset) {
                        dl.invokeImpl = f.offset;
                    } else if (intPtrIdx == 2 && dl.method == RuntimeLayout::kInvalidOffset) {
                        dl.method = f.offset;
                    } else if (intPtrIdx == 3 && dl.delegateTrampoline == RuntimeLayout::kInvalidOffset) {
                        dl.delegateTrampoline = f.offset;
                    } else if (intPtrIdx == 4 && dl.extraArg == RuntimeLayout::kInvalidOffset) {
                        dl.extraArg = f.offset;
                    }
                    ++intPtrIdx;
                } else if (IsObjectField(ex, f)) {
                    if (dl.target == RuntimeLayout::kInvalidOffset) {
                        dl.target = f.offset;
                    }
                } else if (f.kind == TypeEnum::Boolean) {
                    if (dl.methodIsVirtual == RuntimeLayout::kInvalidOffset) {
                        dl.methodIsVirtual = f.offset;
                    }
                }
            }

            if (dl.methodPtr  != RuntimeLayout::kInvalidOffset &&
                dl.invokeImpl != RuntimeLayout::kInvalidOffset &&
                dl.target     != RuntimeLayout::kInvalidOffset &&
                dl.method     != RuntimeLayout::kInvalidOffset) {
                dl.source = LayoutSource::Structural;
            }
        }
    }

    // Tier 3: Arch-verified safe fallback defaults for Il2CppDelegate core fields
    if (dl.methodPtr  == RuntimeLayout::kInvalidOffset ||
        dl.invokeImpl == RuntimeLayout::kInvalidOffset ||
        dl.target     == RuntimeLayout::kInvalidOffset ||
        dl.method     == RuntimeLayout::kInvalidOffset) {
        if (dl.methodPtr  == RuntimeLayout::kInvalidOffset) dl.methodPtr  = objHdr;
        if (dl.invokeImpl == RuntimeLayout::kInvalidOffset) dl.invokeImpl = objHdr + ptrSize;
        if (dl.target     == RuntimeLayout::kInvalidOffset) dl.target     = objHdr + 2u * ptrSize;
        if (dl.method     == RuntimeLayout::kInvalidOffset) dl.method     = objHdr + 3u * ptrSize;
        dl.source = LayoutSource::Fallback;
    }

    // --- System.MulticastDelegate ---
    Il2CppClass* mcDelClass = (corlib && ex.il2cpp_class_from_name)
        ? ex.il2cpp_class_from_name(corlib, "System", "MulticastDelegate")
        : nullptr;

    if (mcDelClass) {
        // Tier 1: Multi-name probe (Mono / CoreFX / Unity 6)
        mc.delegates = ProbeFieldOffset(ex, mcDelClass, {"delegates", "_invocationList"});
        if (mc.delegates != RuntimeLayout::kInvalidOffset) {
            mc.source = LayoutSource::Name;
        } else {
            // Tier 2: Structural probe — sole SZARRAY field declared on MulticastDelegate.
            std::vector<InstanceFieldInfo> fields;
            CollectInstanceFields(ex, mcDelClass, fields);

            size_t szArrayCount = 0;
            size_t soleSzArrayOff = RuntimeLayout::kInvalidOffset;
            for (const auto& f : fields) {
                if (f.offset == RuntimeLayout::kInvalidOffset) continue;
                if (f.kind == TypeEnum::SzArray) {
                    ++szArrayCount;
                    if (szArrayCount == 1) soleSzArrayOff = f.offset;
                }
            }
            if (szArrayCount == 1) {
                mc.delegates = soleSzArrayOff;
                mc.source    = LayoutSource::Structural;
            }
        }
    }

    // Tier 3: Safe fallback — derive from instance sizes only when proven safe, else leave kInvalidOffset.
    if (mc.delegates == RuntimeLayout::kInvalidOffset) {
        if (delClass && mcDelClass && ex.il2cpp_class_instance_size) {
            const int32_t delSz = ex.il2cpp_class_instance_size(delClass);
            const int32_t mcSz  = ex.il2cpp_class_instance_size(mcDelClass);
            if (delSz > static_cast<int32_t>(objHdr)) {
                const size_t candidateOff = AlignUpSize(static_cast<size_t>(delSz), ptrSize);
                if (mcSz >= static_cast<int32_t>(candidateOff + ptrSize)) {
                    mc.delegates = candidateOff;
                }
            }
        }
        mc.source = LayoutSource::Fallback;
    }
}

Il2CppClass* FindClassAcrossAssemblies(const Exports& ex,
                                       const char* ns,
                                       const char* name,
                                       std::initializer_list<const char*> preferredImages) noexcept {
    if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies ||
        !ex.il2cpp_assembly_get_image || !ex.il2cpp_class_from_name) {
        return nullptr;
    }

    Il2CppDomain* domain = ex.il2cpp_domain_get();
    if (!domain) return nullptr;

    size_t count = 0;
    const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &count);
    if (!assemblies || count == 0) return nullptr;

    // Pass 1: check preferred image names first to avoid touching unrelated assemblies
    if (ex.il2cpp_image_get_name) {
        for (const char* preferred : preferredImages) {
            for (size_t i = 0; i < count; ++i) {
                const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
                if (!img) continue;
                const char* imgName = ex.il2cpp_image_get_name(img);
                if (imgName && std::strcmp(imgName, preferred) == 0) {
                    if (Il2CppClass* k = ex.il2cpp_class_from_name(img, ns, name)) {
                        return k;
                    }
                }
            }
        }
    }

    // Pass 2: scan remaining assemblies
    for (size_t i = 0; i < count; ++i) {
        const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
        if (!img) continue;
        if (Il2CppClass* k = ex.il2cpp_class_from_name(img, ns, name)) {
            return k;
        }
    }

    return nullptr;
}

const MethodInfo* FindMethodByNameAnyArity(const Exports& ex,
                                           Il2CppClass* klass,
                                           const char* methodName) noexcept {
    if (!klass || !methodName) return nullptr;
    if (ex.il2cpp_class_get_methods && ex.il2cpp_method_get_name) {
        void* iter = nullptr;
        while (const MethodInfo* m = ex.il2cpp_class_get_methods(klass, &iter)) {
            const char* n = ex.il2cpp_method_get_name(m);
            if (n && std::strcmp(n, methodName) == 0) {
                return m;
            }
        }
    }
    if (ex.il2cpp_class_get_method_from_name) {
        return ex.il2cpp_class_get_method_from_name(klass, methodName, -1);
    }
    return nullptr;
}

bool MethodParam0IsIntPtr(const Exports& ex, const MethodInfo* method) noexcept {
    if (!method || !ex.il2cpp_method_get_param_count || !ex.il2cpp_method_get_param || !ex.il2cpp_type_get_type) {
        return false;
    }
    if (ex.il2cpp_method_get_param_count(method) < 1u) return false;
    const Il2CppType* p0 = ex.il2cpp_method_get_param(method, 0u);
    if (!p0) return false;
    if (ex.il2cpp_type_is_byref && ex.il2cpp_type_is_byref(p0)) return false;
    const auto kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(p0) & 0xFF);
    return kind == TypeEnum::I || kind == TypeEnum::U || kind == TypeEnum::Ptr;
}

void ProbeUnityObjectAndUnity6(const Exports& ex, size_t objHdr) noexcept {
    auto& uo = g_layout.unityObject;
    g_layout.hasFindObjectsByType   = false;
    g_layout.unity6MarshalledICalls = false;

    Il2CppClass* unityObjClass = FindClassAcrossAssemblies(
        ex, "UnityEngine", "Object", {"UnityEngine.CoreModule.dll", "UnityEngine.dll"});

    if (unityObjClass) {
        // Tier 1: Multi-name probe
        uo.cachedPtr = ProbeFieldOffset(ex, unityObjClass, {"m_CachedPtr", "_cachedPtr", "cachedPtr"});
        if (uo.cachedPtr != RuntimeLayout::kInvalidOffset) {
            uo.source = LayoutSource::Name;
        } else {
            // Tier 2: Structural probe — sole I/U (IntPtr) instance field on UnityEngine.Object.
            std::vector<InstanceFieldInfo> fields;
            CollectInstanceFields(ex, unityObjClass, fields);

            size_t intPtrCount = 0;
            size_t soleIntPtrOff = RuntimeLayout::kInvalidOffset;
            size_t atHdrIntPtrOff = RuntimeLayout::kInvalidOffset;
            for (const auto& f : fields) {
                if (f.offset == RuntimeLayout::kInvalidOffset) continue;
                if (IsIntPtrKind(f.kind)) {
                    ++intPtrCount;
                    if (intPtrCount == 1) soleIntPtrOff = f.offset;
                    if (f.offset == objHdr) atHdrIntPtrOff = f.offset;
                }
            }
            if (intPtrCount == 1) {
                uo.cachedPtr = soleIntPtrOff;
                uo.source    = LayoutSource::Structural;
            } else if (atHdrIntPtrOff != RuntimeLayout::kInvalidOffset) {
                uo.cachedPtr = atHdrIntPtrOff;
                uo.source    = LayoutSource::Structural;
            }
        }

        // Unity 2022.2+ / Unity 6 FindObjectsByType API probe
        if (FindMethodByNameAnyArity(ex, unityObjClass, "FindObjectsByType") != nullptr) {
            g_layout.hasFindObjectsByType = true;
        }
    }

    // Tier 3: Arch-verified safe fallback default for UnityEngine.Object.m_CachedPtr
    if (uo.cachedPtr == RuntimeLayout::kInvalidOffset) {
        uo.cachedPtr = objHdr;
        uo.source    = LayoutSource::Fallback;
    }

    // Unity 6 marshalled ICall ABI probe:
    // Primary: Transform::get_position_Injected param-0 TypeEnum:
    //   Unity <=2022: instance void get_position_Injected(out Vector3 ret) -> param-0 is ByRef ValueType
    //   Unity 6:      static   void get_position_Injected(IntPtr _unity_self, out Vector3 ret) -> param-0 is I/U/Ptr
    bool probedICallAbi = false;
    if (Il2CppClass* transformClass = FindClassAcrossAssemblies(
            ex, "UnityEngine", "Transform", {"UnityEngine.CoreModule.dll", "UnityEngine.dll"})) {
        if (const MethodInfo* getPosInj = FindMethodByNameAnyArity(ex, transformClass, "get_position_Injected")) {
            g_layout.unity6MarshalledICalls = MethodParam0IsIntPtr(ex, getPosInj);
            probedICallAbi = true;
        }
    }

    // Secondary probe on UnityEngine.Object when Transform::get_position_Injected is stripped/absent.
    if (!probedICallAbi && unityObjClass) {
        const MethodInfo* objProbe = FindMethodByNameAnyArity(ex, unityObjClass, "GetName_Injected");
        if (!objProbe) objProbe = FindMethodByNameAnyArity(ex, unityObjClass, "SetName_Injected");
        if (!objProbe) objProbe = FindMethodByNameAnyArity(ex, unityObjClass, "GetName");
        if (objProbe) {
            g_layout.unity6MarshalledICalls = MethodParam0IsIntPtr(ex, objProbe);
        }
    }
}

void AppendOffsetHex(std::string& out, size_t off) {
    if (off == RuntimeLayout::kInvalidOffset) {
        out.append("n/a");
        return;
    }
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%zx", off);
    out.append(buf);
}

} // namespace

std::string RuntimeLayout::Summary() const {
    char buf[512]{};
    std::string out;
    out.reserve(512);

    std::snprintf(buf, sizeof(buf),
                  "RuntimeLayout(probed=%s, ptr=%zuB): "
                  "VM[objHdr=%u, arrHdr=%u, arrBounds=%u, arrLen=%u, strLen=%u, strChars=%u] "
                  "ABI[methodInfo=%zuB, staticDummyThis=%s, nullableHasValueFirst=%s(%s)] "
                  "Unity6[hasFindObjectsByType=%s, marshalledICalls=%s]\n",
                  probed ? "yes" : "no",
                  sizeof(void*),
                  objectHeaderSize,
                  arrayHeaderSize,
                  arrayBoundsOffset,
                  arrayLengthOffset,
                  stringLengthOffset,
                  stringCharsOffset,
                  methodInfoSize,
                  staticMethodHasDummyThis ? "true" : "false",
                  nullableHasValueFirst ? "true" : "false",
                  LayoutSourceName(nullableSource),
                  hasFindObjectsByType ? "true" : "false",
                  unity6MarshalledICalls ? "true" : "false");
    out.append(buf);

    out.append("  List[");
    out.append(LayoutSourceName(list.source));
    out.append("]: items="); AppendOffsetHex(out, list.items);
    out.append(", size=");   AppendOffsetHex(out, list.size);
    out.append(", version="); AppendOffsetHex(out, list.version);
    out.push_back('\n');

    out.append("  Dictionary[");
    out.append(LayoutSourceName(dictionary.source));
    out.append("]: buckets=");   AppendOffsetHex(out, dictionary.buckets);
    out.append(", entries=");    AppendOffsetHex(out, dictionary.entries);
    out.append(", count=");      AppendOffsetHex(out, dictionary.count);
    out.append(", freeList=");   AppendOffsetHex(out, dictionary.freeList);
    out.append(", freeCount=");  AppendOffsetHex(out, dictionary.freeCount);
    out.append(", version=");    AppendOffsetHex(out, dictionary.version);
    out.append(", entryFreeUsesNext=");
    out.append(dictionary.entryFreeUsesNext ? "true" : "false");
    out.push_back('\n');

    out.append("  Delegate[");
    out.append(LayoutSourceName(delegate.source));
    out.append("]: methodPtr=");   AppendOffsetHex(out, delegate.methodPtr);
    out.append(", invokeImpl=");   AppendOffsetHex(out, delegate.invokeImpl);
    out.append(", target=");       AppendOffsetHex(out, delegate.target);
    out.append(", method=");       AppendOffsetHex(out, delegate.method);
    out.push_back('\n');

    out.append("  MulticastDelegate[");
    out.append(LayoutSourceName(multicastDelegate.source));
    out.append("]: delegates="); AppendOffsetHex(out, multicastDelegate.delegates);
    out.push_back('\n');

    out.append("  UnityObject[");
    out.append(LayoutSourceName(unityObject.source));
    out.append("]: cachedPtr="); AppendOffsetHex(out, unityObject.cachedPtr);

    return out;
}

const RuntimeLayout& Layout() noexcept {
    return g_layout;
}

void ProbeRuntimeLayout() noexcept {
    g_layout = RuntimeLayout{};

    const Exports& ex = GetExports();

    // 1. VM header sizes (fallback to pointer-size defaults if exports are absent)
    const uint32_t ptrSize = static_cast<uint32_t>(sizeof(void*));
    g_layout.objectHeaderSize = (ex.il2cpp_object_header_size && ex.il2cpp_object_header_size() > 0)
        ? ex.il2cpp_object_header_size()
        : (2u * ptrSize);

    g_layout.arrayHeaderSize = (ex.il2cpp_array_object_header_size && ex.il2cpp_array_object_header_size() > 0)
        ? ex.il2cpp_array_object_header_size()
        : (4u * ptrSize);

    g_layout.arrayBoundsOffset = ex.il2cpp_offset_of_array_bounds_in_array_object_header
        ? ex.il2cpp_offset_of_array_bounds_in_array_object_header()
        : (2u * ptrSize);

    g_layout.arrayLengthOffset = ex.il2cpp_offset_of_array_length_in_array_object_header
        ? ex.il2cpp_offset_of_array_length_in_array_object_header()
        : (3u * ptrSize);

    g_layout.stringLengthOffset = g_layout.objectHeaderSize;
    g_layout.stringCharsOffset  = g_layout.objectHeaderSize + static_cast<uint32_t>(sizeof(int32_t));

    // 2. Managed corlib types & 3-tier probes (Tier 1 Name -> Tier 2 Structural -> Tier 3 Fallback)
    const Il2CppImage* corlib = ex.il2cpp_get_corlib ? ex.il2cpp_get_corlib() : nullptr;
    ProbeMethodAbi(ex, corlib);
    ProbeNullableLayout(ex, corlib);
    ProbeListLayout(ex, corlib, g_layout.objectHeaderSize, ptrSize);
    ProbeDictionaryLayout(ex, corlib, g_layout.objectHeaderSize, ptrSize);
    ProbeDelegateLayouts(ex, corlib, g_layout.objectHeaderSize, ptrSize);

    if (corlib && ex.il2cpp_class_from_name) {
        // System.Reflection.ParameterInfo
        if (Il2CppClass* paramClass = ex.il2cpp_class_from_name(corlib, "System.Reflection", "ParameterInfo")) {
            g_layout.parameterInfo.defaultValueImpl = ProbeFieldOffset(ex, paramClass, {"DefaultValueImpl", "_defaultValue"});
            g_layout.parameterInfo.nameImpl         = ProbeFieldOffset(ex, paramClass, {"NameImpl", "_name"});
            g_layout.parameterInfo.positionImpl     = ProbeFieldOffset(ex, paramClass, {"PositionImpl", "_position"});
            g_layout.parameterInfo.attrsImpl        = ProbeFieldOffset(ex, paramClass, {"AttrsImpl", "_attrs"});
            g_layout.parameterInfo.classImpl        = ProbeFieldOffset(ex, paramClass, {"ClassImpl", "_class"});
            g_layout.parameterInfo.memberImpl       = ProbeFieldOffset(ex, paramClass, {"MemberImpl", "_member"});
        }

        // System.Diagnostics.StackFrame
        if (Il2CppClass* sfClass = ex.il2cpp_class_from_name(corlib, "System.Diagnostics", "StackFrame")) {
            g_layout.stackFrame.ilOffset           = ProbeFieldOffset(ex, sfClass, {"ilOffset", "_ilOffset"});
            g_layout.stackFrame.nativeOffset       = ProbeFieldOffset(ex, sfClass, {"nativeOffset", "_nativeOffset"});
            g_layout.stackFrame.methodAddress      = ProbeFieldOffset(ex, sfClass, {"methodAddress"});
            g_layout.stackFrame.methodIndex        = ProbeFieldOffset(ex, sfClass, {"methodIndex"});
            g_layout.stackFrame.methodBase         = ProbeFieldOffset(ex, sfClass, {"methodBase", "_method"});
            g_layout.stackFrame.fileName           = ProbeFieldOffset(ex, sfClass, {"fileName", "_fileName"});
            g_layout.stackFrame.lineNumber         = ProbeFieldOffset(ex, sfClass, {"lineNumber", "_lineNumber"});
            g_layout.stackFrame.columnNumber       = ProbeFieldOffset(ex, sfClass, {"columnNumber", "_columnNumber"});
            g_layout.stackFrame.internalMethodName = ProbeFieldOffset(ex, sfClass, {"internalMethodName"});
        }
    }

    // 3. UnityEngine.Object.m_CachedPtr + Unity 6 feature/ABI probes
    ProbeUnityObjectAndUnity6(ex, g_layout.objectHeaderSize);

    g_layout.probed = true;

    SX_LOG_DEBUG("RuntimeLayout",
                 "Probed VM headers: obj=%u array=%u arrayLen=%u arrayBounds=%u UnityObject.m_CachedPtr=0x%zx(%s) "
                 "List(%s) Dict(%s) Del(%s) MCDel(%s) Nullable(%s) methodInfoSize=%zu staticDummyThis=%d "
                 "nullableHasValueFirst=%d hasFindObjectsByType=%d unity6MarshalledICalls=%d",
                 g_layout.objectHeaderSize,
                 g_layout.arrayHeaderSize,
                 g_layout.arrayLengthOffset,
                 g_layout.arrayBoundsOffset,
                 g_layout.unityObject.cachedPtr,
                 LayoutSourceName(g_layout.unityObject.source),
                 LayoutSourceName(g_layout.list.source),
                 LayoutSourceName(g_layout.dictionary.source),
                 LayoutSourceName(g_layout.delegate.source),
                 LayoutSourceName(g_layout.multicastDelegate.source),
                 LayoutSourceName(g_layout.nullableSource),
                 g_layout.methodInfoSize,
                 g_layout.staticMethodHasDummyThis ? 1 : 0,
                 g_layout.nullableHasValueFirst ? 1 : 0,
                 g_layout.hasFindObjectsByType ? 1 : 0,
                 g_layout.unity6MarshalledICalls ? 1 : 0);
}

void ResetRuntimeLayout() noexcept {
    g_layout = RuntimeLayout{};
}

} // namespace Sx
