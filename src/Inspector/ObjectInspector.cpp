#include "../../include/SxIL2CPP/Inspector/ObjectInspector.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace Sx::Inspector {

namespace {

constexpr size_t kThreadStaticSentinel = static_cast<size_t>(-1);
constexpr size_t kMaxReasonableOffset  = 0x01000000u;

struct DumpContext {
    const Exports&                  ex;
    const RuntimeLayout&            layout;
    const InspectOptions&           opts;
    std::unordered_set<const void*> visiting; // Active recursion stack (true cycles)
    std::unordered_set<const void*> visited;  // Previously completed nodes (shared DAG refs)
    std::string                     out;
};

struct VisitingScope {
    DumpContext& ctx;
    const void*  ptr;

    VisitingScope(DumpContext& c, const void* p) : ctx(c), ptr(p) {
        ctx.visiting.insert(ptr);
    }
    ~VisitingScope() {
        ctx.visiting.erase(ptr);
        ctx.visited.insert(ptr);
    }

    VisitingScope(const VisitingScope&)            = delete;
    VisitingScope& operator=(const VisitingScope&) = delete;
};

void AppendIndent(std::string& out, int indent) {
    if (indent > 0) {
        out.append(static_cast<size_t>(indent) * 2u, ' ');
    }
}

void AppendPtr(std::string& out, const void* ptr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%" PRIxPTR, reinterpret_cast<uintptr_t>(ptr));
    out.append(buf);
}

void AppendHexOffset(std::string& out, size_t offset) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%zX", offset);
    out.append(buf);
}

std::string GetClassFullName(const Exports& ex, Il2CppClass* klass) {
    if (klass == nullptr) {
        return "<null-class>";
    }
    const char* ns   = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(klass) : nullptr;
    const char* name = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(klass) : nullptr;
    std::string result;
    if (ns && ns[0] != '\0') {
        result.append(ns);
        result.push_back('.');
    }
    result.append(name ? name : "<unnamed>");
    return result;
}

template <typename T>
T ReadUnaligned(const void* addr) noexcept {
    T val{};
    std::memcpy(&val, addr, sizeof(T));
    return val;
}

void AppendEscapedUtf16(std::string& out, const Il2CppChar* chars, int32_t len, size_t maxLen) {
    out.push_back('"');
    const size_t total = static_cast<size_t>(len);
    const size_t limit = (std::min)(total, maxLen);
    for (size_t i = 0; i < limit; ++i) {
        const uint32_t unit = static_cast<uint32_t>(chars[i]);

        // Decode UTF-16 surrogate pairs into valid 4-byte UTF-8 (never CESU-8).
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
            if ((i + 1) < total) {
                const uint32_t low = static_cast<uint32_t>(chars[i + 1]);
                if (low >= 0xDC00u && low <= 0xDFFFu) {
                    const uint32_t cp = 0x10000u + (((unit - 0xD800u) << 10u) | (low - 0xDC00u));
                    out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    ++i;
                    continue;
                }
            }
            char buf[12];
            std::snprintf(buf, sizeof(buf), "\\u%04X", unit);
            out.append(buf);
            continue;
        }
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            char buf[12];
            std::snprintf(buf, sizeof(buf), "\\u%04X", unit);
            out.append(buf);
            continue;
        }

        switch (unit) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (unit < 0x20u || unit == 0x7Fu) {
                    char buf[12];
                    std::snprintf(buf, sizeof(buf), "\\u%04X", unit);
                    out.append(buf);
                } else if (unit < 0x80u) {
                    out.push_back(static_cast<char>(unit));
                } else if (unit < 0x800u) {
                    out.push_back(static_cast<char>(0xC0u | (unit >> 6u)));
                    out.push_back(static_cast<char>(0x80u | (unit & 0x3Fu)));
                } else {
                    out.push_back(static_cast<char>(0xE0u | (unit >> 12u)));
                    out.push_back(static_cast<char>(0x80u | ((unit >> 6u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (unit & 0x3Fu)));
                }
                break;
        }
    }
    if (total > maxLen) {
        out.append("...");
    }
    out.push_back('"');
}

void FormatStringObject(DumpContext& ctx, Il2CppString* str) {
    if (str == nullptr) {
        ctx.out.append("null");
        return;
    }
    if (!ctx.ex.il2cpp_string_length || !ctx.ex.il2cpp_string_chars) {
        ctx.out.append("<string @ ");
        AppendPtr(ctx.out, str);
        ctx.out.push_back('>');
        return;
    }

    const int32_t len = ctx.ex.il2cpp_string_length(str);
    if (len < 0 || len > 10000000) {
        ctx.out.append("<invalid-string>");
        return;
    }
    const Il2CppChar* chars = ctx.ex.il2cpp_string_chars(str);
    if (chars == nullptr && len > 0) {
        ctx.out.append("<invalid-string>");
        return;
    }
    AppendEscapedUtf16(ctx.out, chars, len, ctx.opts.maxStringLength);
}

void FormatPrimitive(std::string& out, TypeEnum typeEnum, const void* addr) {
    char buf[64];
    switch (typeEnum) {
        case TypeEnum::Boolean: {
            const uint8_t b = ReadUnaligned<uint8_t>(addr);
            out.append(b != 0 ? "true" : "false");
            return;
        }
        case TypeEnum::Char: {
            const uint16_t ch = ReadUnaligned<uint16_t>(addr);
            if (ch >= 0x20u && ch < 0x7Fu) {
                std::snprintf(buf, sizeof(buf), "'%c' (0x%04X)", static_cast<char>(ch), ch);
            } else {
                std::snprintf(buf, sizeof(buf), "'\\u%04X'", ch);
            }
            out.append(buf);
            return;
        }
        case TypeEnum::I1:
            std::snprintf(buf, sizeof(buf), "%" PRId8, ReadUnaligned<int8_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::U1:
            std::snprintf(buf, sizeof(buf), "%" PRIu8, ReadUnaligned<uint8_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::I2:
            std::snprintf(buf, sizeof(buf), "%" PRId16, ReadUnaligned<int16_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::U2:
            std::snprintf(buf, sizeof(buf), "%" PRIu16, ReadUnaligned<uint16_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::I4:
            std::snprintf(buf, sizeof(buf), "%" PRId32, ReadUnaligned<int32_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::U4:
            std::snprintf(buf, sizeof(buf), "%" PRIu32, ReadUnaligned<uint32_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::I8:
            std::snprintf(buf, sizeof(buf), "%" PRId64, ReadUnaligned<int64_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::U8:
            std::snprintf(buf, sizeof(buf), "%" PRIu64, ReadUnaligned<uint64_t>(addr));
            out.append(buf);
            return;
        case TypeEnum::R4:
            std::snprintf(buf, sizeof(buf), "%.6g", static_cast<double>(ReadUnaligned<float>(addr)));
            out.append(buf);
            return;
        case TypeEnum::R8:
            std::snprintf(buf, sizeof(buf), "%.12g", ReadUnaligned<double>(addr));
            out.append(buf);
            return;
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
            AppendPtr(out, ReadUnaligned<const void*>(addr));
            return;
        default:
            out.append("<unsupported>");
            return;
    }
}

void DumpObjectInternal(DumpContext& ctx, Il2CppObject* obj, int depth, int indent);
void DumpValue(DumpContext& ctx, const Il2CppType* type, const void* addr, int depth, int indent);

void DumpStructFields(DumpContext& ctx, Il2CppClass* structClass, const uint8_t* structBase, int depth, int indent) {
    ctx.out.append(GetClassFullName(ctx.ex, structClass));
    if (depth >= ctx.opts.maxDepth) {
        ctx.out.append(" { ... }");
        return;
    }

    ctx.out.append(" {\n");
    void* iter = nullptr;
    while (FieldInfo* field = ctx.ex.il2cpp_class_get_fields(structClass, &iter)) {
        const uint32_t flags = static_cast<uint32_t>(ctx.ex.il2cpp_field_get_flags(field));
        if ((flags & FieldAttr::Static) != 0u || (flags & FieldAttr::Literal) != 0u) {
            continue;
        }

        const char*       fName  = ctx.ex.il2cpp_field_get_name(field);
        const Il2CppType* fType  = ctx.ex.il2cpp_field_get_type(field);
        const size_t      rawOff = ctx.ex.il2cpp_field_get_offset(field);

        // IL2CPP reports struct field offsets including objectHeaderSize (boxed layout).
        const size_t relOff = rawOff >= ctx.layout.objectHeaderSize
                                  ? (rawOff - ctx.layout.objectHeaderSize)
                                  : rawOff;

        AppendIndent(ctx.out, indent + 1);
        ctx.out.append(fName ? fName : "<unnamed>");
        if (ctx.opts.includeFieldOffsets) {
            ctx.out.append(" (+");
            AppendHexOffset(ctx.out, relOff);
            ctx.out.push_back(')');
        }
        ctx.out.append(" = ");
        if (fType != nullptr) {
            DumpValue(ctx, fType, structBase + relOff, depth + 1, indent + 1);
        } else {
            ctx.out.append("<unknown-type>");
        }
        ctx.out.push_back('\n');
    }
    AppendIndent(ctx.out, indent);
    ctx.out.push_back('}');
}

void DumpArrayObject(DumpContext& ctx, Il2CppArray* arr, int depth, int indent) {
    if (arr == nullptr) {
        ctx.out.append("null");
        return;
    }

    Il2CppClass* arrClass = ctx.ex.il2cpp_object_get_class(reinterpret_cast<Il2CppObject*>(arr));
    const uint32_t len    = ctx.ex.il2cpp_array_length ? ctx.ex.il2cpp_array_length(arr) : 0u;

    ctx.out.append(GetClassFullName(ctx.ex, arrClass));
    char lenBuf[32];
    std::snprintf(lenBuf, sizeof(lenBuf), "[%u]", len);
    ctx.out.append(lenBuf);
    if (ctx.opts.includeAddresses) {
        ctx.out.append(" @ ");
        AppendPtr(ctx.out, arr);
    }

    if (depth >= ctx.opts.maxDepth || len == 0u || !ctx.ex.il2cpp_class_get_element_class) {
        return;
    }

    if (ctx.visiting.find(arr) != ctx.visiting.end()) {
        ctx.out.append(" <cycle>");
        return;
    }
    if (ctx.visited.find(arr) != ctx.visited.end()) {
        ctx.out.append(" <ref ");
        AppendPtr(ctx.out, arr);
        ctx.out.push_back('>');
        return;
    }
    VisitingScope visitGuard(ctx, arr);

    Il2CppClass* elemClass = ctx.ex.il2cpp_class_get_element_class(arrClass);
    if (elemClass == nullptr) {
        return;
    }

    int elemSize = 0;
    if (ctx.ex.il2cpp_array_element_size) {
        elemSize = ctx.ex.il2cpp_array_element_size(arrClass);
    } else if (ctx.ex.il2cpp_class_array_element_size) {
        elemSize = ctx.ex.il2cpp_class_array_element_size(elemClass);
    }
    if (elemSize <= 0) {
        return;
    }

    const Il2CppType* elemType = ctx.ex.il2cpp_class_get_type(elemClass);
    const auto*       dataBase = reinterpret_cast<const uint8_t*>(arr) + ctx.layout.arrayHeaderSize;
    const size_t      toShow   = (std::min)(static_cast<size_t>(len), ctx.opts.maxArrayElements);

    ctx.out.append(" {\n");
    for (size_t i = 0; i < toShow; ++i) {
        AppendIndent(ctx.out, indent + 1);
        char idxBuf[24];
        std::snprintf(idxBuf, sizeof(idxBuf), "[%zu] = ", i);
        ctx.out.append(idxBuf);
        if (elemType != nullptr) {
            DumpValue(ctx, elemType, dataBase + i * static_cast<size_t>(elemSize), depth + 1, indent + 1);
        } else {
            ctx.out.append("<unknown>");
        }
        ctx.out.push_back('\n');
    }
    if (static_cast<size_t>(len) > toShow) {
        AppendIndent(ctx.out, indent + 1);
        char remBuf[48];
        std::snprintf(remBuf, sizeof(remBuf), "... (%zu more elements)\n", static_cast<size_t>(len) - toShow);
        ctx.out.append(remBuf);
    }
    AppendIndent(ctx.out, indent);
    ctx.out.push_back('}');
}

void DumpValue(DumpContext& ctx, const Il2CppType* type, const void* addr, int depth, int indent) {
    if (type == nullptr || addr == nullptr) {
        ctx.out.append("<null>");
        return;
    }

    const auto typeEnum = static_cast<TypeEnum>(ctx.ex.il2cpp_type_get_type(type));
    switch (typeEnum) {
        case TypeEnum::Boolean:
        case TypeEnum::Char:
        case TypeEnum::I1:
        case TypeEnum::U1:
        case TypeEnum::I2:
        case TypeEnum::U2:
        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R4:
        case TypeEnum::R8:
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
            FormatPrimitive(ctx.out, typeEnum, addr);
            return;

        case TypeEnum::String: {
            auto* str = ReadUnaligned<Il2CppString*>(addr);
            FormatStringObject(ctx, str);
            return;
        }

        case TypeEnum::SzArray:
        case TypeEnum::Array: {
            auto* arr = ReadUnaligned<Il2CppArray*>(addr);
            DumpArrayObject(ctx, arr, depth, indent);
            return;
        }

        case TypeEnum::ValueType:
        case TypeEnum::GenericInst: {
            Il2CppClass* klass = ctx.ex.il2cpp_class_from_type(type);
            if (klass != nullptr && ctx.ex.il2cpp_class_is_valuetype(klass)) {
                if (ctx.ex.il2cpp_class_is_enum(klass)) {
                    ctx.out.append(GetClassFullName(ctx.ex, klass));
                    ctx.out.push_back('(');
                    TypeEnum baseEnum = TypeEnum::I4;
                    if (ctx.ex.il2cpp_class_enum_basetype) {
                        if (const Il2CppType* baseType = ctx.ex.il2cpp_class_enum_basetype(klass)) {
                            baseEnum = static_cast<TypeEnum>(ctx.ex.il2cpp_type_get_type(baseType));
                        }
                    }
                    FormatPrimitive(ctx.out, baseEnum, addr);
                    ctx.out.push_back(')');
                    return;
                }
                DumpStructFields(ctx, klass, static_cast<const uint8_t*>(addr), depth, indent);
                return;
            }
            // Reference-type GenericInst falls through to object reference handling.
            auto* refObj = ReadUnaligned<Il2CppObject*>(addr);
            DumpObjectInternal(ctx, refObj, depth, indent);
            return;
        }

        case TypeEnum::Class:
        case TypeEnum::Object: {
            auto* refObj = ReadUnaligned<Il2CppObject*>(addr);
            DumpObjectInternal(ctx, refObj, depth, indent);
            return;
        }

        default: {
            const char* tName = ctx.ex.il2cpp_type_get_name ? ctx.ex.il2cpp_type_get_name(type) : nullptr;
            ctx.out.append("<");
            ctx.out.append(tName ? tName : "unknown");
            ctx.out.append(">");
            if (tName && ctx.ex.il2cpp_free) {
                ctx.ex.il2cpp_free(const_cast<char*>(tName));
            }
            return;
        }
    }
}

void DumpClassStaticFieldsInternal(DumpContext& ctx, Il2CppClass* klass, int depth, int indent) {
    if (!ctx.ex.il2cpp_class_get_static_field_data) {
        AppendIndent(ctx.out, indent);
        ctx.out.append("<il2cpp_class_get_static_field_data unavailable>\n");
        return;
    }

    const void* staticData = ctx.ex.il2cpp_class_get_static_field_data(klass);
    void*       iter       = nullptr;
    while (FieldInfo* field = ctx.ex.il2cpp_class_get_fields(klass, &iter)) {
        const uint32_t flags = static_cast<uint32_t>(ctx.ex.il2cpp_field_get_flags(field));
        if ((flags & FieldAttr::Static) == 0u) {
            continue;
        }

        const char*       fName  = ctx.ex.il2cpp_field_get_name(field);
        const Il2CppType* fType  = ctx.ex.il2cpp_field_get_type(field);
        const size_t      offset = ctx.ex.il2cpp_field_get_offset(field);

        AppendIndent(ctx.out, indent);
        ctx.out.append("static ");
        ctx.out.append(fName ? fName : "<unnamed>");

        if ((flags & FieldAttr::Literal) != 0u) {
            ctx.out.append(" = <const>\n");
            continue;
        }

        if (offset == kThreadStaticSentinel || offset > kMaxReasonableOffset) {
            ctx.out.append(" = <thread-static>\n");
            continue;
        }

        if (ctx.opts.includeFieldOffsets) {
            ctx.out.append(" (+");
            AppendHexOffset(ctx.out, offset);
            ctx.out.push_back(')');
        }
        ctx.out.append(" = ");

        if (staticData == nullptr) {
            ctx.out.append("<uninitialized>\n");
            continue;
        }

        if (fType != nullptr) {
            DumpValue(ctx, fType, static_cast<const uint8_t*>(staticData) + offset, depth + 1, indent);
        } else {
            ctx.out.append("<unknown-type>");
        }
        ctx.out.push_back('\n');
    }
}

void DumpObjectInternal(DumpContext& ctx, Il2CppObject* obj, int depth, int indent) {
    if (obj == nullptr) {
        ctx.out.append("null");
        return;
    }

    Il2CppClass* klass = ctx.ex.il2cpp_object_get_class(obj);
    if (klass == nullptr) {
        ctx.out.append("<invalid-object @ ");
        AppendPtr(ctx.out, obj);
        ctx.out.push_back('>');
        return;
    }

    // Handle strings and arrays directly if passed at top level or as System.Object.
    const Il2CppType* objType = ctx.ex.il2cpp_class_get_type(klass);
    if (objType != nullptr) {
        const auto te = static_cast<TypeEnum>(ctx.ex.il2cpp_type_get_type(objType));
        if (te == TypeEnum::String) {
            FormatStringObject(ctx, reinterpret_cast<Il2CppString*>(obj));
            return;
        }
        if (te == TypeEnum::SzArray || te == TypeEnum::Array) {
            DumpArrayObject(ctx, reinterpret_cast<Il2CppArray*>(obj), depth, indent);
            return;
        }
    }

    ctx.out.append(GetClassFullName(ctx.ex, klass));
    if (ctx.opts.includeAddresses) {
        ctx.out.append(" @ ");
        AppendPtr(ctx.out, obj);
    }

    if (ctx.visiting.find(obj) != ctx.visiting.end()) {
        ctx.out.append(" <cycle>");
        return;
    }
    if (ctx.visited.find(obj) != ctx.visited.end()) {
        ctx.out.append(" <ref ");
        AppendPtr(ctx.out, obj);
        ctx.out.push_back('>');
        return;
    }

    if (depth >= ctx.opts.maxDepth) {
        ctx.out.append(" { ... }");
        return;
    }

    VisitingScope visitGuard(ctx, obj);

    // Collect class hierarchy (derived -> base).
    std::vector<Il2CppClass*> chain;
    for (Il2CppClass* cur = klass; cur != nullptr; cur = ctx.ex.il2cpp_class_get_parent(cur)) {
        chain.push_back(cur);
        if (!ctx.opts.includeInherited) {
            break;
        }
    }

    ctx.out.append(" {\n");
    const auto* objBytes = reinterpret_cast<const uint8_t*>(obj);

    for (Il2CppClass* curClass : chain) {
        void* iter = nullptr;
        while (FieldInfo* field = ctx.ex.il2cpp_class_get_fields(curClass, &iter)) {
            const uint32_t flags = static_cast<uint32_t>(ctx.ex.il2cpp_field_get_flags(field));
            if ((flags & FieldAttr::Static) != 0u || (flags & FieldAttr::Literal) != 0u) {
                continue;
            }

            const char*       fName  = ctx.ex.il2cpp_field_get_name(field);
            const Il2CppType* fType  = ctx.ex.il2cpp_field_get_type(field);
            const size_t      offset = ctx.ex.il2cpp_field_get_offset(field);

            AppendIndent(ctx.out, indent + 1);
            ctx.out.append(fName ? fName : "<unnamed>");
            if (ctx.opts.includeFieldOffsets) {
                ctx.out.append(" (+");
                AppendHexOffset(ctx.out, offset);
                ctx.out.push_back(')');
            }
            ctx.out.append(" = ");
            if (fType != nullptr) {
                DumpValue(ctx, fType, objBytes + offset, depth + 1, indent + 1);
            } else {
                ctx.out.append("<unknown-type>");
            }
            ctx.out.push_back('\n');
        }

        if (ctx.opts.includeStatic) {
            DumpClassStaticFieldsInternal(ctx, curClass, depth, indent + 1);
        }
    }

    AppendIndent(ctx.out, indent);
    ctx.out.push_back('}');
}

} // namespace

std::string DumpObject(Il2CppObject* obj, const InspectOptions& options) {
    if (obj == nullptr) {
        return "null";
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_get_class || !ex.il2cpp_class_get_fields ||
        !ex.il2cpp_field_get_name || !ex.il2cpp_field_get_type ||
        !ex.il2cpp_field_get_offset || !ex.il2cpp_field_get_flags) {
        return "<SxIL2CPP not initialized>";
    }

    DumpContext ctx{ex, Layout(), options, {}, {}, {}};
    ctx.out.reserve(512);
    DumpObjectInternal(ctx, obj, 0, 0);
    return ctx.out;
}

std::string DumpStaticFields(Il2CppClass* klass, const InspectOptions& options) {
    if (klass == nullptr) {
        return "<null-class>";
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_fields || !ex.il2cpp_field_get_name ||
        !ex.il2cpp_field_get_type || !ex.il2cpp_field_get_offset ||
        !ex.il2cpp_field_get_flags) {
        return "<SxIL2CPP not initialized>";
    }

    DumpContext ctx{ex, Layout(), options, {}, {}, {}};
    ctx.out.reserve(512);
    ctx.out.append("static ");
    ctx.out.append(GetClassFullName(ex, klass));
    if (options.includeAddresses) {
        ctx.out.append(" @ ");
        AppendPtr(ctx.out, klass);
    }
    ctx.out.append(" {\n");

    for (Il2CppClass* cur = klass; cur != nullptr; cur = ex.il2cpp_class_get_parent(cur)) {
        DumpClassStaticFieldsInternal(ctx, cur, 0, 1);
        if (!options.includeInherited) {
            break;
        }
    }

    ctx.out.push_back('}');
    return ctx.out;
}

} // namespace Sx::Inspector
