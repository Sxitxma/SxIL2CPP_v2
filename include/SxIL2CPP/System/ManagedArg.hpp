#pragma once

#include "Array.hpp"
#include "Dictionary.hpp"
#include "List.hpp"
#include "String.hpp"
#include "TypeMap.hpp"
#include "../API/Object.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx::System {

namespace Detail {

template <typename T>
struct IsManagedArg : std::false_type {};

template <typename U>
struct IsManagedArg<ManagedArg<U>> : std::true_type {};

template <typename T>
inline constexpr bool IsManagedArgV = IsManagedArg<std::remove_cvref_t<T>>::value;

[[nodiscard]] inline bool CheckedManagedCapacity(size_t count, int32_t& outCapacity) noexcept {
    if (count > static_cast<size_t>((std::numeric_limits<int32_t>::max)())) {
        return false;
    }
    outCapacity = static_cast<int32_t>(count);
    return true;
}

} // namespace Detail

// -----------------------------------------------------------------------------
// ManagedArg<T>: Clean, GC-collectible C#-style argument/initializer adapter.
// Zero verify_sig hacks, zero permanent GC handle leaks.
// -----------------------------------------------------------------------------
template <typename T>
class ManagedArg {
public:
    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(T value) noexcept(std::is_nothrow_move_constructible_v<T>)
        : value_(std::move(value)) {}

    [[nodiscard]] constexpr const T& Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator T() const noexcept(std::is_nothrow_copy_constructible_v<T>) {
        return value_;
    }

private:
    T value_{};
};

// -----------------------------------------------------------------------------
// ManagedArg<String>
// -----------------------------------------------------------------------------
template <>
class ManagedArg<String> {
public:
    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(String value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppString* raw) noexcept : value_(raw) {}
    ManagedArg(const char* utf8) noexcept : value_(utf8) {}
    ManagedArg(std::string_view utf8) noexcept : value_(utf8) {}
    ManagedArg(const std::string& utf8) noexcept : value_(utf8) {}

    [[nodiscard]] constexpr String Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator String() const noexcept { return value_; }

private:
    String value_{};
};

// -----------------------------------------------------------------------------
// ManagedArg<Array<T>>
// -----------------------------------------------------------------------------
template <typename T>
class ManagedArg<Array<T>> {
public:
    using Item = ManagedArg<T>;

    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(Array<T> value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppArray* raw) noexcept : value_(raw) {}
    ManagedArg(std::span<const T> items) : value_(items) {}
    ManagedArg(std::initializer_list<Item> values) : value_(values) {}

    ManagedArg(const char8_t* utf8) requires std::is_same_v<T, uint8_t>
        : value_(utf8) {}
    ManagedArg(std::u8string_view utf8) requires std::is_same_v<T, uint8_t>
        : value_(utf8) {}
    ManagedArg(const std::u8string& utf8) requires std::is_same_v<T, uint8_t>
        : value_(utf8) {}

    [[nodiscard]] constexpr Array<T> Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator Array<T>() const noexcept { return value_; }

private:
    Array<T> value_{};
};

// -----------------------------------------------------------------------------
// ManagedArg<List<T>>
// -----------------------------------------------------------------------------
template <typename T>
class ManagedArg<List<T>> {
public:
    using Item = ManagedArg<T>;

    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(List<T> value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppObject* raw) noexcept : value_(raw) {}
    ManagedArg(std::initializer_list<Item> values) : value_(values) {}

    [[nodiscard]] constexpr List<T> Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator List<T>() const noexcept { return value_; }

private:
    List<T> value_{};
};

// -----------------------------------------------------------------------------
// ManagedArg<Dictionary<K, V>>
// -----------------------------------------------------------------------------
template <typename K, typename V>
class ManagedArg<Dictionary<K, V>> {
public:
    using Item = std::pair<ManagedArg<K>, ManagedArg<V>>;

    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(Dictionary<K, V> value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppObject* raw) noexcept : value_(raw) {}
    ManagedArg(std::initializer_list<Item> values) : value_(values) {}

    [[nodiscard]] constexpr Dictionary<K, V> Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator Dictionary<K, V>() const noexcept { return value_; }

private:
    Dictionary<K, V> value_{};
};

// -----------------------------------------------------------------------------
// ManagedArg<Sx::Object>
// Accepts Object, any ManagedHandle, UTF-8 string literals/views (-> String),
// char8_t literals/views/byte spans (-> ByteArray), nested dicts/lists,
// nullptr, or value types/structs (-> Object::Box).
// -----------------------------------------------------------------------------
template <>
class ManagedArg<Sx::Object> {
public:
    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(Sx::Object value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppObject* raw) noexcept : value_(raw) {}
    ManagedArg(Il2CppString* raw) noexcept
        : value_(reinterpret_cast<Il2CppObject*>(raw)) {}
    ManagedArg(Il2CppArray* raw) noexcept
        : value_(reinterpret_cast<Il2CppObject*>(raw)) {}

    template <Sx::ManagedHandle H>
        requires (!std::is_same_v<std::remove_cvref_t<H>, Sx::Object>)
    ManagedArg(const H& handle) noexcept
        : value_(reinterpret_cast<Il2CppObject*>(handle.Raw())) {}

    // UTF-8 strings -> managed System.String (GC-collectible via NewTemp)
    ManagedArg(const char* utf8) noexcept
        : value_(utf8 ? String::NewTemp(std::string_view(utf8)).AsObject() : Sx::Object{}) {}
    ManagedArg(std::string_view utf8) noexcept
        : value_(String::NewTemp(utf8).AsObject()) {}
    ManagedArg(const std::string& utf8) noexcept
        : value_(String::NewTemp(utf8).AsObject()) {}

    // char8_t strings / byte spans -> managed System.Byte[]
    ManagedArg(const char8_t* utf8)
        : value_(utf8 ? ByteArray::FromUtf8(std::u8string_view(utf8)).AsObject() : Sx::Object{}) {}
    ManagedArg(std::u8string_view utf8)
        : value_(ByteArray::FromUtf8(utf8).AsObject()) {}
    ManagedArg(const std::u8string& utf8)
        : value_(ByteArray::FromUtf8(utf8).AsObject()) {}
    ManagedArg(std::span<const uint8_t> bytes)
        : value_(ByteArray::FromBytes(bytes).AsObject()) {}

    // Nested Dictionary<String, Object> literal (defined out-of-line below)
    ManagedArg(std::initializer_list<std::pair<ManagedArg<String>, ManagedArg<Sx::Object>>> dictValues);

    // Unwrap another ManagedArg<U>
    template <typename U>
        requires (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>)
    ManagedArg(const ManagedArg<U>& other)
        : ManagedArg(other.Get()) {}

    // Value types (primitives, Unity math structs, custom TypeMapTraits types) -> Object::Box
    template <typename T>
        requires (!Sx::ManagedHandle<T>) &&
                 (!std::is_pointer_v<std::remove_cvref_t<T>>) &&
                 (!std::is_array_v<std::remove_cvref_t<T>>) &&
                 (!std::is_same_v<std::remove_cvref_t<T>, std::nullptr_t>) &&
                 (!std::is_same_v<std::remove_cvref_t<T>, std::string>) &&
                 (!std::is_same_v<std::remove_cvref_t<T>, std::string_view>) &&
                 (!std::is_same_v<std::remove_cvref_t<T>, std::u8string>) &&
                 (!std::is_same_v<std::remove_cvref_t<T>, std::u8string_view>) &&
                 (!std::is_same_v<std::remove_cvref_t<T>, std::span<const uint8_t>>) &&
                 (!Detail::IsManagedArgV<std::remove_cvref_t<T>>)
    ManagedArg(const T& value)
        : value_(Sx::Object::Box(ToIl2CppClass<T>(), value)) {}

    [[nodiscard]] constexpr Sx::Object Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator Sx::Object() const noexcept { return value_; }

private:
    Sx::Object value_{};
};

// -----------------------------------------------------------------------------
// Out-of-line ergonomic initializer-list constructor definitions for
// Array<T>, List<T>, Dictionary<K, V>, and nested ManagedArg<Sx::Object>.
// -----------------------------------------------------------------------------
template <typename T>
inline Array<T>::Array(std::initializer_list<ManagedArg<T>> values) {
    std::vector<Sx::GcRoot<Il2CppObject>> itemRoots;
    if constexpr (Detail::IsManagedRefSlotV<T>) {
        if (values.size() > 1u) {
            itemRoots.reserve(values.size());
            for (const auto& item : values) {
                if (void* p = Detail::ToRawManagedPtr(item.Get())) {
                    itemRoots.emplace_back(static_cast<Il2CppObject*>(p));
                }
            }
        }
    }
    Array<T> created = Array<T>::New(values.size());
    if (!created.Valid()) return;
    const Sx::GcRoot<Il2CppArray> arrRoot(created.Raw());
    const Array<T> liveArr(arrRoot.Valid() ? arrRoot.Get() : created.Raw());
    size_t idx = 0;
    for (const auto& item : values) {
        liveArr.Set(idx++, item.Get());
    }
    raw_ = arrRoot.Valid() ? arrRoot.Get() : liveArr.Raw();
}

template <typename T>
inline List<T>::List(std::initializer_list<ManagedArg<T>> values) {
    int32_t cap = 0;
    if (!Detail::CheckedManagedCapacity(values.size(), cap)) return;
    std::vector<Sx::GcRoot<Il2CppObject>> itemRoots;
    if constexpr (Detail::IsManagedRefSlotV<T>) {
        if (values.size() > 1u) {
            itemRoots.reserve(values.size());
            for (const auto& item : values) {
                if (void* p = Detail::ToRawManagedPtr(item.Get())) {
                    itemRoots.emplace_back(static_cast<Il2CppObject*>(p));
                }
            }
        }
    }
    List<T> created = List<T>::New(cap);
    if (!created.Valid()) return;
    const Sx::GcRoot<Il2CppObject> listRoot(created.Raw());
    const List<T> liveList(listRoot.Valid() ? listRoot.Get() : created.Raw());
    for (const auto& item : values) {
        liveList.Add(item.Get());
    }
    raw_ = listRoot.Valid() ? listRoot.Get() : liveList.Raw();
}

template <typename K, typename V>
inline Dictionary<K, V>::Dictionary(
    std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>> values) {
    int32_t cap = 0;
    if (!Detail::CheckedManagedCapacity(values.size(), cap)) return;
    std::vector<Sx::GcRoot<Il2CppObject>> itemRoots;
    if constexpr (Detail::IsManagedRefSlotV<K> || Detail::IsManagedRefSlotV<V>) {
        if (values.size() >= 1u) {
            itemRoots.reserve(values.size() * 2u);
            for (const auto& [key, value] : values) {
                if constexpr (Detail::IsManagedRefSlotV<K>) {
                    if (void* kp = Detail::ToRawManagedPtr(key.Get())) {
                        itemRoots.emplace_back(static_cast<Il2CppObject*>(kp));
                    }
                }
                if constexpr (Detail::IsManagedRefSlotV<V>) {
                    if (void* vp = Detail::ToRawManagedPtr(value.Get())) {
                        itemRoots.emplace_back(static_cast<Il2CppObject*>(vp));
                    }
                }
            }
        }
    }
    Dictionary<K, V> created = Dictionary<K, V>::New(cap);
    if (!created.Valid()) return;
    const Sx::GcRoot<Il2CppObject> dictRoot(created.Raw());
    const Dictionary<K, V> liveDict(dictRoot.Valid() ? dictRoot.Get() : created.Raw());
    for (const auto& [key, value] : values) {
        liveDict.Set(key.Get(), value.Get());
    }
    raw_ = dictRoot.Valid() ? dictRoot.Get() : liveDict.Raw();
}

inline ManagedArg<Sx::Object>::ManagedArg(
    std::initializer_list<std::pair<ManagedArg<String>, ManagedArg<Sx::Object>>> dictValues)
    : value_(Dictionary<String, Sx::Object>(dictValues).AsObject()) {}

} // namespace Sx::System
