#pragma once

#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace Sx {

enum class LayoutSource : uint8_t {
    Fallback   = 0,
    Name       = 1,
    Structural = 2,
};

[[nodiscard]] constexpr const char* LayoutSourceName(LayoutSource src) noexcept {
    switch (src) {
        case LayoutSource::Name:       return "Name";
        case LayoutSource::Structural: return "Structural";
        case LayoutSource::Fallback:
        default:                       return "Fallback";
    }
}

struct RuntimeLayout {
    static constexpr size_t kInvalidOffset = static_cast<size_t>(-1);

    // VM Object / Array / String header layout (dynamically probed via exports)
    uint32_t objectHeaderSize   = static_cast<uint32_t>(2 * sizeof(void*));
    uint32_t arrayHeaderSize    = static_cast<uint32_t>(4 * sizeof(void*));
    uint32_t arrayBoundsOffset  = static_cast<uint32_t>(2 * sizeof(void*));
    uint32_t arrayLengthOffset  = static_cast<uint32_t>(3 * sizeof(void*));
    uint32_t stringLengthOffset = static_cast<uint32_t>(2 * sizeof(void*));
    uint32_t stringCharsOffset  = static_cast<uint32_t>(2 * sizeof(void*) + sizeof(int32_t));

    // System.Collections.Generic.List`1
    struct ListLayout {
        size_t       items   = kInvalidOffset;
        size_t       size    = kInvalidOffset;
        size_t       version = kInvalidOffset;
        LayoutSource source  = LayoutSource::Fallback;
    } list{};

    // System.Collections.Generic.Dictionary`2
    struct DictionaryLayout {
        size_t       buckets           = kInvalidOffset;
        size_t       entries           = kInvalidOffset;
        size_t       count             = kInvalidOffset;
        size_t       freeList          = kInvalidOffset;
        size_t       freeCount         = kInvalidOffset;
        size_t       version           = kInvalidOffset;
        size_t       comparer          = kInvalidOffset;
        size_t       keys              = kInvalidOffset;
        size_t       values            = kInvalidOffset;
        bool         entryFreeUsesNext = false;
        LayoutSource source            = LayoutSource::Fallback;
    } dictionary{};

    // System.Delegate
    struct DelegateLayout {
        size_t       methodPtr          = kInvalidOffset;
        size_t       invokeImpl         = kInvalidOffset;
        size_t       target             = kInvalidOffset;
        size_t       method             = kInvalidOffset;
        size_t       delegateTrampoline = kInvalidOffset;
        size_t       extraArg           = kInvalidOffset;
        size_t       methodCode         = kInvalidOffset;
        size_t       interpMethod       = kInvalidOffset;
        size_t       interpInvokeImpl   = kInvalidOffset;
        size_t       methodInfo         = kInvalidOffset;
        size_t       originalMethodInfo = kInvalidOffset;
        size_t       data               = kInvalidOffset;
        size_t       methodIsVirtual    = kInvalidOffset;
        LayoutSource source             = LayoutSource::Fallback;
    } delegate{};

    // System.MulticastDelegate
    struct MulticastDelegateLayout {
        size_t       delegates = kInvalidOffset;
        LayoutSource source    = LayoutSource::Fallback;
    } multicastDelegate{};

    // System.Reflection.ParameterInfo
    struct ParameterInfoLayout {
        size_t defaultValueImpl = kInvalidOffset;
        size_t nameImpl         = kInvalidOffset;
        size_t positionImpl     = kInvalidOffset;
        size_t attrsImpl        = kInvalidOffset;
        size_t classImpl        = kInvalidOffset;
        size_t memberImpl       = kInvalidOffset;
    } parameterInfo{};

    // System.Diagnostics.StackFrame
    struct StackFrameLayout {
        size_t ilOffset           = kInvalidOffset;
        size_t nativeOffset       = kInvalidOffset;
        size_t methodAddress      = kInvalidOffset;
        size_t methodIndex        = kInvalidOffset;
        size_t methodBase         = kInvalidOffset;
        size_t fileName           = kInvalidOffset;
        size_t lineNumber         = kInvalidOffset;
        size_t columnNumber       = kInvalidOffset;
        size_t internalMethodName = kInvalidOffset;
    } stackFrame{};

    // UnityEngine.Object
    struct UnityObjectLayout {
        size_t       cachedPtr = kInvalidOffset;
        LayoutSource source    = LayoutSource::Fallback;
    } unityObject{};

    // ABI & BCL version probes
    bool         staticMethodHasDummyThis = false;
    bool         nullableHasValueFirst    = true;
    LayoutSource nullableSource           = LayoutSource::Fallback;
    size_t       methodInfoSize           = (sizeof(void*) == 8) ? 88u : 48u;

    // Unity 6 feature / ABI probes
    bool hasFindObjectsByType   = false;
    bool unity6MarshalledICalls = false;

    bool probed = false;

    [[nodiscard]] std::string Summary() const;
};

[[nodiscard]] const RuntimeLayout& Layout() noexcept;

// Internal lifecycle helpers invoked by Sx::Init() / Sx::Shutdown().
void ProbeRuntimeLayout() noexcept;
void ResetRuntimeLayout() noexcept;

} // namespace Sx
