#pragma once

#include "TypeMap.hpp"
#include "../API/Class.hpp"
#include "../API/Object.hpp"
#include "../Core/Exports.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Sx::System {

namespace Detail {

template <typename T>
inline constexpr bool IsManagedHandleV = Sx::ManagedHandle<std::decay_t<T>>;

template <typename T>
inline constexpr bool IsManagedRefSlotV =
    Sx::Detail::IsVmManagedObjectPtrV<std::decay_t<T>> || Sx::ManagedHandle<std::decay_t<T>>;

template <typename T>
[[nodiscard]] inline void* ToRawManagedPtr(const T& val) noexcept {
    if constexpr (Sx::Detail::IsVmManagedObjectPtrV<std::decay_t<T>>) {
        return reinterpret_cast<void*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<std::decay_t<T>>>*>(val));
    } else if constexpr (Sx::ManagedHandle<std::decay_t<T>>) {
        return reinterpret_cast<void*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<decltype(val.Raw())>>*>(val.Raw()));
    } else {
        return nullptr;
    }
}

template <typename T>
[[nodiscard]] inline auto MarshalInvokeValue(const T& val) noexcept {
    if constexpr (Sx::ManagedHandle<std::decay_t<T>>) {
        return reinterpret_cast<Il2CppObject*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<decltype(val.Raw())>>*>(val.Raw()));
    } else {
        return val;
    }
}

template <typename T>
[[nodiscard]] inline void* MarshalRawInvokeParam(T& val) noexcept {
    if constexpr (Sx::Detail::IsVmManagedObjectPtrV<std::decay_t<T>>) {
        return reinterpret_cast<void*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<std::decay_t<T>>>*>(val));
    } else if constexpr (Sx::ManagedHandle<std::decay_t<T>>) {
        return reinterpret_cast<void*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<decltype(val.Raw())>>*>(val.Raw()));
    } else {
        return static_cast<void*>(&val);
    }
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Array<T>: Trivially copyable non-owning handle wrapping Il2CppArray*
// -----------------------------------------------------------------------------
template <typename T>
class Array : public Sx::ManagedHandleTag {
public:
    using value_type   = T;
    using SpanElementT = std::conditional_t<Detail::IsManagedRefSlotV<T>, const T, T>;

    // Write-barrier-enforcing subscript proxy for managed reference / handle elements.
    class ElementProxy {
    public:
        constexpr ElementProxy(Array<T> arr, size_t index) noexcept
            : arr_(arr), index_(index) {}

        constexpr ElementProxy(const ElementProxy&) noexcept = default;
        constexpr ElementProxy(ElementProxy&&) noexcept      = default;

        const ElementProxy& operator=(const T& value) const noexcept {
            arr_.Set(index_, value);
            return *this;
        }

        const ElementProxy& operator=(const ElementProxy& other) const noexcept {
            arr_.Set(index_, other.Get());
            return *this;
        }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, T>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ElementProxy>) &&
                     std::is_convertible_v<U, T>
        const ElementProxy& operator=(U&& value) const {
            arr_.Set(index_, static_cast<T>(std::forward<U>(value)));
            return *this;
        }

        [[nodiscard]] T Get() const noexcept { return arr_.At(index_); }
        [[nodiscard]] operator T() const noexcept { return Get(); }
        [[nodiscard]] explicit operator bool() const noexcept {
            return Detail::ToRawManagedPtr(Get()) != nullptr;
        }

        [[nodiscard]] bool operator==(const T& rhs) const noexcept { return Get() == rhs; }
        [[nodiscard]] bool operator==(const ElementProxy& rhs) const noexcept { return Get() == rhs.Get(); }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, T>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ElementProxy>) &&
                     requires(const T& lhs, const U& u) {
                         requires std::is_convertible_v<decltype(lhs == u), bool>;
                     }
        [[nodiscard]] bool operator==(const U& rhs) const noexcept {
            return static_cast<bool>(Get() == rhs);
        }

    private:
        Array<T> arr_{};
        size_t   index_ = 0;
    };

    constexpr Array() noexcept = default;
    constexpr Array(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Array(Il2CppArray* raw) noexcept : raw_(raw) {}
    explicit Array(Sx::Object obj) noexcept : raw_(reinterpret_cast<Il2CppArray*>(obj.Raw())) {}

    // C#-style ergonomic constructors (GC-collectible allocations)
    Array(std::span<const T> items) : raw_(New(items).Raw()) {}
    Array(std::initializer_list<ManagedArg<T>> values);

    Array(const char8_t* utf8) requires std::is_same_v<T, uint8_t>
        : raw_(utf8 ? FromUtf8(std::u8string_view(utf8)).Raw() : nullptr) {}
    Array(std::u8string_view utf8) requires std::is_same_v<T, uint8_t>
        : raw_(FromUtf8(utf8).Raw()) {}
    Array(const std::u8string& utf8) requires std::is_same_v<T, uint8_t>
        : raw_(FromUtf8(utf8).Raw()) {}

    [[nodiscard]] constexpr Il2CppArray* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Array& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept {
        return Sx::Object(reinterpret_cast<Il2CppObject*>(raw_));
    }

    // Length & data access using RuntimeLayout (handles both 64-bit uintptr_t and
    // Unity 2018 32-bit uint32_t max_length headers without over-reading Data()[0]).
    [[nodiscard]] size_t Length() const noexcept {
        if (!raw_) return 0;
        const auto& layout = Layout();
        const auto* base   = reinterpret_cast<const uint8_t*>(raw_);
        if (layout.arrayHeaderSize >= layout.arrayLengthOffset + sizeof(Il2CppArraySize)) {
            Il2CppArraySize len = 0;
            std::memcpy(&len, base + layout.arrayLengthOffset, sizeof(Il2CppArraySize));
            return static_cast<size_t>(len);
        }
        const Exports& ex = GetExports();
        if (ex.il2cpp_array_length) {
            return static_cast<size_t>(ex.il2cpp_array_length(raw_));
        }
        uint32_t len32 = 0;
        std::memcpy(&len32, base + layout.arrayLengthOffset, sizeof(uint32_t));
        return static_cast<size_t>(len32);
    }

    [[nodiscard]] bool Empty() const noexcept { return Length() == 0; }

    [[nodiscard]] T* Data() const noexcept {
        if (!raw_) return nullptr;
        const auto& layout = Layout();
        auto* base = reinterpret_cast<uint8_t*>(raw_);
        return reinterpret_cast<T*>(base + layout.arrayHeaderSize);
    }

    [[nodiscard]] std::span<SpanElementT> AsSpan() const noexcept {
        if (!raw_) return {};
        SpanElementT* d  = Data();
        const size_t len = Length();
        return (d && len > 0) ? std::span<SpanElementT>(d, len) : std::span<SpanElementT>{};
    }

    // Bounds-checked element read
    [[nodiscard]] T At(size_t index) const noexcept {
        if (!raw_ || index >= Length()) return T{};
        const T* data = Data();
        if (!data) return T{};
        T out{};
        std::memcpy(&out, data + index, sizeof(T));
        return out;
    }

    // Element subscript (returns GC-write-barrier proxy for managed reference types, T& for values)
    [[nodiscard]] decltype(auto) operator[](size_t index) const noexcept {
        if constexpr (Detail::IsManagedRefSlotV<T>) {
            return ElementProxy(*this, index);
        } else {
            return (Data()[index]);
        }
    }

    // Bounds-checked element write (GC write barrier for VM object pointers & managed handles)
    void Set(size_t index, const T& value) const noexcept {
        if (!raw_ || index >= Length()) return;
        T* data = Data();
        if (!data) return;
        if constexpr (Detail::IsManagedRefSlotV<T>) {
            GcWriteField(raw_,
                         reinterpret_cast<void**>(data + index),
                         Detail::ToRawManagedPtr(value));
        } else {
            std::memcpy(data + index, &value, sizeof(T));
        }
    }

    // Range-for iterators (null-safe; const T* for reference slots so GC write barriers aren't bypassed)
    [[nodiscard]] SpanElementT* begin() const noexcept { return Data(); }
    [[nodiscard]] SpanElementT* end() const noexcept {
        SpanElementT* d = Data();
        return d ? d + Length() : nullptr;
    }

    [[nodiscard]] std::vector<T> ToVector() const {
        const size_t len = Length();
        const T* data    = Data();
        if (!data || len == 0) return {};
        if constexpr (sizeof(T) > 1u) {
            if (len > (std::numeric_limits<size_t>::max)() / sizeof(T)) return {};
        }
        if constexpr (std::is_trivially_copyable_v<T>) {
            std::vector<T> out(len);
            std::memcpy(out.data(), data, len * sizeof(T));
            return out;
        } else {
            return std::vector<T>(data, data + len);
        }
    }

    [[nodiscard]] Sx::Class ElementClass() const noexcept {
        if (!raw_) return {};
        const Sx::Class arrCls = AsObject().GetClass();
        return arrCls.Valid() ? arrCls.ElementClass() : Sx::Class{};
    }

    [[nodiscard]] Array<T> Clone() const noexcept {
        if (!raw_) return {};
        const Exports& ex = GetExports();
        if (!ex.il2cpp_array_new) return {};

        const Sx::Class elemCls = ElementClass();
        if (!elemCls.Valid()) return {};

        const size_t len = Length();
        if constexpr (sizeof(T) > 1u) {
            if (len > (std::numeric_limits<size_t>::max)() / sizeof(T)) return {};
        }
        Array<T> copy(ex.il2cpp_array_new(elemCls.Raw(), static_cast<Il2CppArraySize>(len)));
        if (!copy.Valid() || len == 0) return copy;

        if constexpr (Detail::IsManagedRefSlotV<T>) {
            const Sx::GcRoot<Il2CppArray> srcRoot(raw_);
            const Sx::GcRoot<Il2CppArray> dstRoot(copy.Raw());
            const Array<T> liveSrc(srcRoot.Valid() ? srcRoot.Get() : raw_);
            const Array<T> liveDst(dstRoot.Valid() ? dstRoot.Get() : copy.Raw());
            for (size_t i = 0; i < len; ++i) {
                liveDst.Set(i, liveSrc.At(i));
            }
            return liveDst;
        } else {
            const T* src = Data();
            T* dst = copy.Data();
            if (src && dst) {
                std::memcpy(dst, src, len * sizeof(T));
            }
            return copy;
        }
    }

    // Factory helpers
    [[nodiscard]] static Array<T> New(size_t count) {
        if constexpr (sizeof(T) > 1u) {
            if (count > (std::numeric_limits<size_t>::max)() / sizeof(T)) return {};
        }
        const Exports& ex = GetExports();
        if (!ex.il2cpp_array_new) return {};
        const Sx::Class elemCls = ToIl2CppClass<T>();
        if (!elemCls.Valid()) return {};
        return Array<T>(ex.il2cpp_array_new(elemCls.Raw(), static_cast<Il2CppArraySize>(count)));
    }

    [[nodiscard]] static Array<T> New(std::span<const T> items) {
        if constexpr (sizeof(T) > 1u) {
            if (items.size() > (std::numeric_limits<size_t>::max)() / sizeof(T)) return {};
        }
        Array<T> arr = New(items.size());
        if (!arr.Valid() || items.empty()) return arr;
        if constexpr (Detail::IsManagedRefSlotV<T>) {
            const Sx::GcRoot<Il2CppArray> arrRoot(arr.Raw());
            const Array<T> liveArr(arrRoot.Valid() ? arrRoot.Get() : arr.Raw());
            for (size_t i = 0; i < items.size(); ++i) {
                liveArr.Set(i, items[i]);
            }
            return liveArr;
        } else {
            if (T* dst = arr.Data()) {
                std::memcpy(dst, items.data(), items.size() * sizeof(T));
            }
            return arr;
        }
    }

    // ByteArray-specific helpers (safe on null & empty arrays)
    [[nodiscard]] std::string ToString() const requires std::is_same_v<T, uint8_t> {
        const size_t len = Length();
        const uint8_t* data = Data();
        if (!data || len == 0) return {};
        return std::string(reinterpret_cast<const char*>(data), len);
    }

    [[nodiscard]] static Array<uint8_t> FromBytes(std::span<const uint8_t> bytes)
        requires std::is_same_v<T, uint8_t>
    {
        return New(bytes);
    }

    [[nodiscard]] static Array<uint8_t> FromString(std::string_view sv)
        requires std::is_same_v<T, uint8_t>
    {
        if (sv.empty()) {
            return New(0);
        }
        return New(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(sv.data()), sv.size()));
    }

    [[nodiscard]] static Array<uint8_t> FromUtf8(std::u8string_view sv)
        requires std::is_same_v<T, uint8_t>
    {
        if (sv.empty()) {
            return New(0);
        }
        return New(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(sv.data()), sv.size()));
    }

private:
    Il2CppArray* raw_ = nullptr;
};

using ByteArray = Array<uint8_t>;

static_assert(std::is_trivially_copyable_v<Array<int32_t>>, "Array<T> must be trivially copyable");
static_assert(sizeof(Array<int32_t>) == sizeof(void*), "Array<T> must be pointer-sized");
static_assert(Sx::ManagedHandle<Array<int32_t>>, "Array<T> must satisfy Sx::ManagedHandle");
static_assert(std::is_trivially_copyable_v<ByteArray>, "ByteArray must be trivially copyable");
static_assert(Sx::ManagedHandle<ByteArray>, "ByteArray must satisfy Sx::ManagedHandle");

} // namespace Sx::System
