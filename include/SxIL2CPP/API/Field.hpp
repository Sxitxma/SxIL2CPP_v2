#pragma once

#include "../Core/GcHandle.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>

namespace Sx {

class Class;
class Object;
class Type;

namespace Detail {

void FieldStaticGetRaw(FieldInfo* field, void* outBuffer) noexcept;
void FieldStaticSetRaw(FieldInfo* field, const void* inBuffer) noexcept;

} // namespace Detail

// -----------------------------------------------------------------------------
// Field: Lightweight value handle wrapping FieldInfo*
// -----------------------------------------------------------------------------
class Field {
public:
    constexpr Field() noexcept = default;
    constexpr explicit Field(FieldInfo* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr FieldInfo* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Field&) const noexcept = default;

    // Metadata
    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] Sx::Type GetType() const noexcept;
    [[nodiscard]] Sx::Type Type() const noexcept;
    [[nodiscard]] Sx::Class Parent() const noexcept;
    [[nodiscard]] size_t Offset() const noexcept;
    [[nodiscard]] uint32_t Flags() const noexcept;

    [[nodiscard]] bool IsStatic() const noexcept;
    [[nodiscard]] bool IsLiteral() const noexcept;
    [[nodiscard]] bool IsConst() const noexcept { return IsLiteral(); }
    [[nodiscard]] bool IsReadonly() const noexcept;
    [[nodiscard]] bool IsPrivate() const noexcept;
    [[nodiscard]] bool IsPublic() const noexcept;

    [[nodiscard]] std::string AccessName() const;
    [[nodiscard]] std::string Pattern() const;
    [[nodiscard]] std::string Dump() const;

    // Instance field pointer (null-safe; returns nullptr for static/invalid fields)
    template <typename T, typename Obj>
    [[nodiscard]] T* Ptr(const Obj& instance) const noexcept {
        if (!raw_ || IsStatic()) return nullptr;
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return nullptr;
        const size_t off = Offset();
        return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
    }

    // Instance field reference (non-static fields)
    template <typename T, typename Obj>
    [[nodiscard]] T& Ref(const Obj& instance) const noexcept {
        if (T* p = Ptr<T>(instance)) {
            return *p;
        }
        static thread_local T fallback{};
        fallback = T{};
        return fallback;
    }

    // Instance field read (constructs any ManagedHandle from stored raw pointer)
    template <typename T, typename Obj>
    [[nodiscard]] T Get(const Obj& instance) const
        noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        using Decayed = std::decay_t<T>;
        if constexpr (ManagedHandle<Decayed>) {
            void* const* slot = Ptr<void*>(instance);
            return Detail::FromRawHandle<Decayed>(slot ? *slot : nullptr);
        } else if constexpr (std::is_same_v<Decayed, std::string>) {
            Il2CppString* const* slot = Ptr<Il2CppString*>(instance);
            return Detail::ManagedStringToUtf8(slot ? *slot : nullptr);
        } else {
            const T* p = Ptr<T>(instance);
            if (!p) return T{};
            T value{};
            std::memcpy(&value, p, sizeof(T));
            return value;
        }
    }

    // Instance field write (uses GC write barrier for any pointer or ManagedHandle)
    template <typename T, typename Obj>
    void Set(const Obj& instance, const T& value) const noexcept {
        if (!raw_ || IsStatic()) return;
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return;
        const size_t off = Offset();
        uint8_t* addr = reinterpret_cast<uint8_t*>(obj) + off;

        using Decayed = std::decay_t<T>;
        if constexpr (ManagedHandle<Decayed>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), Detail::ToRawHandle(value));
        } else if constexpr (Detail::IsGcSmartHandleV<Decayed>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), reinterpret_cast<void*>(value.Get()));
        } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), nullptr);
        } else if constexpr (std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>) {
            const char* cstr = value;
            Il2CppString* str = cstr ? Detail::AllocManagedString(cstr, std::strlen(cstr)) : nullptr;
            GcWriteField(obj, reinterpret_cast<void**>(addr), str);
        } else if constexpr (std::is_same_v<std::remove_cvref_t<T>, std::string_view> ||
                             std::is_same_v<std::remove_cvref_t<T>, std::string>) {
            Il2CppString* str = Detail::AllocManagedString(value.data(), value.size());
            GcWriteField(obj, reinterpret_cast<void**>(addr), str);
        } else if constexpr (std::is_pointer_v<Decayed>) {
            GcWriteField(obj,
                         reinterpret_cast<void**>(addr),
                         reinterpret_cast<void*>(
                             const_cast<std::remove_const_t<std::remove_pointer_t<Decayed>>*>(value)));
        } else {
            std::memcpy(addr, &value, sizeof(T));
        }
    }

    // Static / literal field read
    template <typename T>
    [[nodiscard]] T GetStatic() const
        noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        if (!raw_) return T{};
        using Decayed = std::decay_t<T>;
        if constexpr (ManagedHandle<Decayed>) {
            void* out = nullptr;
            Detail::FieldStaticGetRaw(raw_, &out);
            return Detail::FromRawHandle<Decayed>(out);
        } else if constexpr (std::is_same_v<Decayed, std::string>) {
            Il2CppString* out = nullptr;
            Detail::FieldStaticGetRaw(raw_, &out);
            return Detail::ManagedStringToUtf8(out);
        } else {
            T out{};
            Detail::FieldStaticGetRaw(raw_, &out);
            return out;
        }
    }

    // Static field write
    template <typename T>
    void SetStatic(const T& value) const noexcept {
        if (!raw_) return;
        using Decayed = std::decay_t<T>;
        if constexpr (ManagedHandle<Decayed>) {
            void* rawVal = Detail::ToRawHandle(value);
            Detail::FieldStaticSetRaw(raw_, &rawVal);
        } else if constexpr (Detail::IsGcSmartHandleV<Decayed>) {
            void* rawVal = reinterpret_cast<void*>(value.Get());
            Detail::FieldStaticSetRaw(raw_, &rawVal);
        } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
            void* rawVal = nullptr;
            Detail::FieldStaticSetRaw(raw_, &rawVal);
        } else if constexpr (std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>) {
            const char* cstr = value;
            Il2CppString* rawStr = cstr ? Detail::AllocManagedString(cstr, std::strlen(cstr)) : nullptr;
            Detail::FieldStaticSetRaw(raw_, &rawStr);
        } else if constexpr (std::is_same_v<std::remove_cvref_t<T>, std::string_view> ||
                             std::is_same_v<std::remove_cvref_t<T>, std::string>) {
            Il2CppString* rawStr = Detail::AllocManagedString(value.data(), value.size());
            Detail::FieldStaticSetRaw(raw_, &rawStr);
        } else {
            Detail::FieldStaticSetRaw(raw_, &value);
        }
    }

private:
    FieldInfo* raw_ = nullptr;
};

} // namespace Sx
