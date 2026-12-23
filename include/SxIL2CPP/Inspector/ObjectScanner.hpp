#pragma once

#include "../Core/GcHandle.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <vector>

namespace Sx::Inspector {

// Scans the live IL2CPP GC heap via il2cpp_gc_foreach_heap (holding GC disable +
// world-stop with zero allocations/locks/IL2CPP calls while stopped) and returns
// RAII GcRoot<Il2CppObject> handles for matching instances.
//
// Reconstructs BoehmGC hblk (4 KB) chunk pairs to scan exact slot strides without
// probing interior fields or unzeroed free blocks. Falls back to scanning live
// strong/pinned GCHandles via il2cpp_gchandle_foreach_get_target if
// il2cpp_gc_foreach_heap is unavailable or yields zero chunks.
//
// Note: BoehmGC lazy sweeping can occasionally surface recently-dead objects in
// unswept blocks until the next reclaim; for UnityEngine.Object subclasses,
// callers can also verify m_CachedPtr != nullptr.
[[nodiscard]] std::vector<GcRoot<Il2CppObject>> FindHeapObjects(Il2CppClass* klass,
                                                                bool         includeSubclasses = true,
                                                                size_t       maxResults        = 4096);

// Scans live strong/pinned GCHandles via il2cpp_gchandle_foreach_get_target
// without stopping the GC world. Useful for lightweight subset scans or runtimes
// where il2cpp_gc_foreach_heap is unavailable.
[[nodiscard]] std::vector<GcRoot<Il2CppObject>> FindGCHandleObjects(Il2CppClass* klass,
                                                                    bool         includeSubclasses = true,
                                                                    size_t       maxResults        = 4096);

} // namespace Sx::Inspector
