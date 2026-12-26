#include "../../include/SxIL2CPP/API/Exception.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"

#include <cstring>
#include <vector>

namespace Sx {

namespace {

std::string Utf16ToUtf8(const Il2CppChar* chars, int32_t len) {
    if (!chars || len <= 0) return {};
    std::string out;
    out.reserve(static_cast<size_t>(len));

    for (int32_t i = 0; i < len; ++i) {
        uint32_t cp = static_cast<uint32_t>(chars[i]);
        if (cp >= 0xD800u && cp <= 0xDBFFu && (i + 1) < len) {
            const uint32_t lo = static_cast<uint32_t>(chars[i + 1]);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
                ++i;
            }
        }
        if (cp >= 0xD800u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }

        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
}

std::string ReadManagedStringField(Il2CppObject* obj, const char* fieldName) {
    if (!obj || !fieldName) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_get_class || !ex.il2cpp_class_get_field_from_name ||
        !ex.il2cpp_field_get_value || !ex.il2cpp_string_length || !ex.il2cpp_string_chars) {
        return {};
    }

    Il2CppClass* klass = ex.il2cpp_object_get_class(obj);
    FieldInfo* field = nullptr;
    Il2CppClass* cur = klass;
    for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
        if (FieldInfo* candidate = ex.il2cpp_class_get_field_from_name(cur, fieldName)) {
            bool validStringField = true;
            if (ex.il2cpp_field_get_flags) {
                const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(candidate));
                if ((flags & FieldAttr::Static) != 0u) {
                    validStringField = false;
                }
            }
            if (validStringField && ex.il2cpp_field_get_type && ex.il2cpp_type_get_type) {
                const Il2CppType* ft = ex.il2cpp_field_get_type(candidate);
                if (!ft || static_cast<TypeEnum>(ex.il2cpp_type_get_type(ft) & 0xFF) != TypeEnum::String) {
                    validStringField = false;
                }
            }
            if (validStringField) {
                field = candidate;
                break;
            }
        }
        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }
    if (!field) return {};

    Il2CppString* str = nullptr;
    ex.il2cpp_field_get_value(obj, field, &str);
    if (!str) return {};

    const int32_t len = ex.il2cpp_string_length(str);
    const Il2CppChar* chars = ex.il2cpp_string_chars(str);
    return Utf16ToUtf8(chars, len);
}

} // namespace

std::string Exception::Message() const {
    if (!raw_) return {};

    // Try reading System.Exception's message field directly first (cleanest message without type prefix).
    if (std::string msg = ReadManagedStringField(AsObjectRaw(), "message"); !msg.empty()) {
        return msg;
    }
    if (std::string msg = ReadManagedStringField(AsObjectRaw(), "_message"); !msg.empty()) {
        return msg;
    }

    const Exports& ex = GetExports();
    if (ex.il2cpp_format_exception) {
        char buf[4096]{};
        ex.il2cpp_format_exception(raw_, buf, static_cast<int>(sizeof(buf)));
        buf[sizeof(buf) - 1u] = '\0';
        return std::string(buf);
    }
    return {};
}

std::string Exception::StackTrace() const {
    if (!raw_) return {};

    const Exports& ex = GetExports();
    if (ex.il2cpp_format_stack_trace) {
        std::vector<char> buf(8192, '\0');
        ex.il2cpp_format_stack_trace(raw_, buf.data(), static_cast<int>(buf.size()));
        buf.back() = '\0';
        if (buf[0] != '\0') {
            return std::string(buf.data());
        }
    }

    if (std::string trace = ReadManagedStringField(AsObjectRaw(), "stack_trace"); !trace.empty()) {
        return trace;
    }
    return ReadManagedStringField(AsObjectRaw(), "_stackTraceString");
}

std::string Exception::Format() const {
    if (!raw_) return {};

    const Exports& ex = GetExports();
    std::string header;
    if (ex.il2cpp_format_exception) {
        char buf[4096]{};
        ex.il2cpp_format_exception(raw_, buf, static_cast<int>(sizeof(buf)));
        buf[sizeof(buf) - 1u] = '\0';
        header = buf;
    } else {
        header = Message();
    }

    std::string trace = StackTrace();
    if (trace.empty()) {
        return header;
    }
    if (header.empty()) {
        return trace;
    }
    header.push_back('\n');
    header.append(trace);
    return header;
}

} // namespace Sx
