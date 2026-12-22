#pragma once

#include "../Core/GcHandle.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <vector>

namespace Sx::Inspector {

// Scans the live IL2CPP GC heap via il2cpp_gc_foreach_heap and returns RAII
// GcRoot<Il2CppObject> handles for matching instances. Performs zero managed
// or GCHandle allocations inside the GC heap-walk callback.
[[nodiscard]] std::vector<GcRoot<Il2CppObject>> FindHeapObjects(Il2CppClass* klass,
                                                                bool         includeSubclasses = true,
                                                                size_t       maxResults        = 4096);

} // namespace Sx::Inspector
