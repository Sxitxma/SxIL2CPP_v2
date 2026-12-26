#pragma once

#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Sx {

class Class;

// -----------------------------------------------------------------------------
// MetadataIndex: Lazy, compact (<4 MiB) CSR inverted metadata graph.
// Built once on first query (thread-safe double-checked build) and cleared
// cleanly on Sx::Shutdown() via CacheRegistry.
// -----------------------------------------------------------------------------
class MetadataIndex {
public:
    // Lazily builds the index if not yet built (thread-safe).
    static void EnsureBuilt();

    // True when an index snapshot is currently active.
    [[nodiscard]] static bool IsBuilt() noexcept;

    // True when `cls` is present in the active TypeDef index snapshot.
    [[nodiscard]] static bool IsIndexed(Class cls) noexcept;

    // Force a fresh rebuild across all currently loaded assemblies.
    static void Rebuild();

    // Free all index tables (also invoked automatically on Sx::Shutdown()).
    static void Clear() noexcept;

    // Reverse-edge queries backed by compact flat CSR arenas
    [[nodiscard]] static std::vector<Class> DerivedClasses(Class parent, bool transitive = true);
    [[nodiscard]] static std::vector<Class> Implementers(Class iface);
    [[nodiscard]] static std::vector<Class> ClassesWithFieldOfType(Class fieldType);
    [[nodiscard]] static std::vector<Class> NestedClassesOf(Class declaring);

    // Zero-copy contiguous class list & footprint diagnostics
    [[nodiscard]] static std::span<Il2CppClass* const> AllClasses() noexcept;
    [[nodiscard]] static size_t ClassCount() noexcept;
    [[nodiscard]] static size_t ApproxMemoryBytes() noexcept;
};

} // namespace Sx
