#pragma once

#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace Sx::Inspector {

struct InspectOptions {
    int    maxDepth            = 3;
    size_t maxArrayElements    = 16;
    size_t maxStringLength     = 256;
    bool   includeInherited    = true;
    bool   includeStatic       = false;
    bool   includeAddresses    = true;
    bool   includeFieldOffsets = true;
};

// Cycle-safe live managed object dumper. Uses IL2CPP Exports directly with zero
// managed allocations and zero .cctor side effects.
[[nodiscard]] std::string DumpObject(Il2CppObject* obj, const InspectOptions& options = {});

// Safe static-field dumper using il2cpp_class_get_static_field_data (does NOT
// invoke il2cpp_runtime_class_init / .cctor).
[[nodiscard]] std::string DumpStaticFields(Il2CppClass* klass, const InspectOptions& options = {});

} // namespace Sx::Inspector
