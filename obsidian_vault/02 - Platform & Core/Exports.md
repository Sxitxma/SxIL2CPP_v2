---
title: Exports
tags:
  - api
  - layer/platform-core
  - core
  - exports
  - obfuscation
aliases:
  - Exports.hpp
  - SX_IL2CPP_EXPORTS
  - CustomExportResolver
  - GetExports
layer: Platform & Core
header: include/SxIL2CPP/Core/Exports.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Exports (`Core/Exports.hpp`)

## Plain-English Overview

`Core/Exports.hpp` owns the master `SX_IL2CPP_EXPORTS(REQ, OPT)` X-macro table of **165 IL2CPP C API functions** (`76` required `REQ` + `89` optional `OPT`, with `il2cpp_gchandle_*` typed using pointer-width `Il2CppGCHandle = uintptr_t` for Unity 2019–6000.5 ABI parity) and implements `SxIL2CPP_v2`'s **two-pass export resolution engine**:

1. **Pass 1 (Zero Table Scan Fast Path):** Calls the user's optional `CustomExportResolver` and `Sx::Platform::GetSymbol` directly for each export. On clean builds, initialization finishes with zero export-table scanning.
2. **Pass 2 (Single-Pass `O(S)` Obfuscated Affix Recovery):** Triggered *only* when any `REQ` export is missing. Walks the module's export table **once** via [EnumerateExports](DynLib.md):
   - Matches exact canonical names in `O(1)` using a 512-bucket FNV-1a table.
   - If `allowObfuscatedFallback` is `true`, detects obfuscated prefix/suffix affixes (e.g., `game_il2cpp_domain_get_wasting_your_life`) by voting across 11 longest-first canonical anchor exports (`il2cpp_property_get_get_method`, `il2cpp_method_get_return_type`, `il2cpp_domain_get_assemblies`, `il2cpp_image_get_class_count`, `il2cpp_gchandle_get_target`, `il2cpp_assembly_get_image`, `il2cpp_field_get_offset`, `il2cpp_class_from_name`, `il2cpp_thread_attach`, `il2cpp_get_corlib`, `il2cpp_domain_get`).
   - Once ≥2 votes agree (with at least one unique anchor), locks the affix, replays buffered pre-anchor candidates, and resolves all remaining exports in `O(1)`.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Exports.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Windows (PE export directory), Linux & Android (ELF `DT_SYMTAB`/`DT_HASH`/`DT_GNU_HASH`), iOS (Mach-O `LC_DYLD_EXPORTS_TRIE` + `LC_SYMTAB`).

---

## Complete Macro, Type & Function Reference

### 1. `SX_IL2CPP_EXPORTS(REQ, OPT)` Export Categories

Every `REQ` entry must resolve for `Sx::Init()` to succeed; every `OPT` entry may be `nullptr` on older/stripped Unity runtimes and **must be null-checked** before calling:

| Category | Required (`REQ`) Exports | Optional (`OPT`) Exports |
|---|---|---|
| **Domain & Assemblies** | `il2cpp_domain_get`, `il2cpp_domain_get_assemblies`, `il2cpp_assembly_get_image`, `il2cpp_get_corlib` | `il2cpp_domain_assembly_open` |
| **Image** | `il2cpp_image_get_name`, `il2cpp_image_get_class_count`, `il2cpp_image_get_class` | `il2cpp_image_get_assembly`, `il2cpp_image_get_filename`, `il2cpp_image_get_entry_point` |
| **Class** | `il2cpp_class_from_name`, `il2cpp_class_get_name`, `il2cpp_class_get_namespace`, `il2cpp_class_get_parent`, `il2cpp_class_get_declaring_type`, `il2cpp_class_get_image`, `il2cpp_class_get_type`, `il2cpp_class_from_type`, `il2cpp_class_get_flags`, `il2cpp_class_is_valuetype`, `il2cpp_class_is_enum`, `il2cpp_class_is_interface`, `il2cpp_class_is_abstract`, `il2cpp_class_is_generic`, `il2cpp_class_is_inflated`, `il2cpp_class_get_fields`, `il2cpp_class_get_field_from_name`, `il2cpp_class_get_methods`, `il2cpp_class_get_method_from_name`, `il2cpp_class_get_properties`, `il2cpp_class_get_nested_types`, `il2cpp_class_get_interfaces` | `il2cpp_class_for_each`, `il2cpp_class_enum_basetype`, `il2cpp_class_from_system_type`, `il2cpp_class_from_il2cpp_type`, `il2cpp_class_get_element_class`, `il2cpp_class_get_events`, `il2cpp_class_get_property_from_name`, `il2cpp_class_instance_size`, `il2cpp_class_num_fields`, `il2cpp_class_value_size`, `il2cpp_class_is_blittable`, `il2cpp_class_array_element_size`, `il2cpp_class_get_type_token`, `il2cpp_class_has_attribute`, `il2cpp_class_has_references`, `il2cpp_class_get_assemblyname`, `il2cpp_class_get_rank`, `il2cpp_class_get_data_size`, `il2cpp_class_get_static_field_data`, `il2cpp_class_is_assignable_from`, `il2cpp_class_is_subclass_of`, `il2cpp_class_has_parent` |
| **Type** | `il2cpp_type_get_type`, `il2cpp_type_get_name`, `il2cpp_type_is_byref`, `il2cpp_type_get_object` | `il2cpp_type_equals`, `il2cpp_type_is_static`, `il2cpp_type_is_pointer_type`, `il2cpp_type_get_attrs`, `il2cpp_type_get_class_or_element_class`, `il2cpp_type_get_assembly_qualified_name` |
| **Field** | `il2cpp_field_get_name`, `il2cpp_field_get_type`, `il2cpp_field_get_offset`, `il2cpp_field_get_flags`, `il2cpp_field_get_parent`, `il2cpp_field_get_value`, `il2cpp_field_set_value`, `il2cpp_field_static_get_value`, `il2cpp_field_static_set_value`, `il2cpp_field_get_value_object` | `il2cpp_field_has_attribute`, `il2cpp_field_set_value_object`, `il2cpp_field_is_literal` |
| **Method** | `il2cpp_method_get_name`, `il2cpp_method_get_return_type`, `il2cpp_method_get_declaring_type`, `il2cpp_method_get_param_count`, `il2cpp_method_get_param`, `il2cpp_method_get_flags`, `il2cpp_method_is_generic`, `il2cpp_method_is_inflated`, `il2cpp_method_is_instance` | `il2cpp_method_get_from_reflection`, `il2cpp_method_get_object`, `il2cpp_method_get_class`, `il2cpp_method_has_attribute`, `il2cpp_method_get_token`, `il2cpp_method_get_param_name` |
| **Property** | `il2cpp_property_get_name`, `il2cpp_property_get_get_method`, `il2cpp_property_get_set_method`, `il2cpp_property_get_flags`, `il2cpp_property_get_parent` | — |
| **Object & Invoke** | `il2cpp_object_new`, `il2cpp_object_get_class`, `il2cpp_object_unbox`, `il2cpp_value_box`, `il2cpp_runtime_invoke` | `il2cpp_object_get_size`, `il2cpp_object_get_virtual_method`, `il2cpp_runtime_invoke_convert_args`, `il2cpp_runtime_class_init`, `il2cpp_runtime_object_init`, `il2cpp_runtime_object_init_exception` |
| **String** | `il2cpp_string_new`, `il2cpp_string_new_len`, `il2cpp_string_new_utf16`, `il2cpp_string_length`, `il2cpp_string_chars` | `il2cpp_string_new_wrapper`, `il2cpp_string_intern`, `il2cpp_string_is_interned` |
| **Array** | `il2cpp_array_new`, `il2cpp_array_length`, `il2cpp_array_class_get` | `il2cpp_array_get_byte_length`, `il2cpp_array_new_specific`, `il2cpp_array_element_size` |
| **Thread** | `il2cpp_thread_current`, `il2cpp_thread_attach`, `il2cpp_thread_detach` | `il2cpp_thread_get_all_attached_threads`, `il2cpp_is_vm_thread`, `il2cpp_current_thread_walk_frame_stack` |
| **GC & GCHandle** | `il2cpp_gchandle_new`, `il2cpp_gchandle_free`, `il2cpp_gchandle_get_target` | `il2cpp_gchandle_new_weakref`, `il2cpp_gchandle_foreach_get_target`, `il2cpp_gc_wbarrier_set_field`, `il2cpp_gc_collect`, `il2cpp_gc_disable`, `il2cpp_gc_enable`, `il2cpp_gc_is_disabled`, `il2cpp_gc_get_used_size`, `il2cpp_gc_get_heap_size`, `il2cpp_gc_foreach_heap`, `il2cpp_stop_gc_world`, `il2cpp_start_gc_world` |
| **VM Header Helpers** | — | `il2cpp_object_header_size`, `il2cpp_array_object_header_size`, `il2cpp_offset_of_array_length_in_array_object_header`, `il2cpp_offset_of_array_bounds_in_array_object_header`, `il2cpp_allocation_granularity` |
| **Custom Attributes** | — | `il2cpp_custom_attrs_from_class`, `il2cpp_custom_attrs_from_method`, `il2cpp_custom_attrs_get_attr`, `il2cpp_custom_attrs_has_attr`, `il2cpp_custom_attrs_construct`, `il2cpp_custom_attrs_free` |
| **Exceptions** | — | `il2cpp_format_exception`, `il2cpp_format_stack_trace`, `il2cpp_exception_from_name_msg`, `il2cpp_raise_exception` |
| **ICall & Allocator** | — | `il2cpp_resolve_icall`, `il2cpp_add_internal_call`, `il2cpp_alloc`, `il2cpp_free` |
| **Memory Snapshot** | — | `il2cpp_capture_memory_snapshot`, `il2cpp_free_captured_memory_snapshot` |

### 2. Types & Functions (`namespace Sx`)

```cpp
using CustomExportResolver = std::function<void*(std::string_view symbolName)>;

struct Exports {
    // Function pointer member for every REQ and OPT entry in SX_IL2CPP_EXPORTS,
    // all default-initialized to nullptr.
};

[[nodiscard]] const Exports& GetExports() noexcept;

[[nodiscard]] bool ResolveExports(const Platform::ModuleHandle& mod,
                                  const CustomExportResolver& customResolver,
                                  bool allowObfuscatedFallback) noexcept;
void ResetExports() noexcept;
```

- **`GetExports()`**: Returns a `const Exports&` to the global table populated by `Sx::Init()`.
- **`ResolveExports(...)`**: Internal lifecycle routine invoked by `Sx::Init()`; returns `true` only when every `REQ` export is non-null (resets the table on failure).
- **`ResetExports()`**: Zeroes every function pointer in the global export table (invoked on `Sx::Shutdown()`).

---

## Real-World Game RE/Modding Examples

### Example 1: Feeding Recovered Stripped Exports via `CustomExportResolver`

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <unordered_map>

bool InitWithCustomOffsets(const std::unordered_map<std::string, uintptr_t>& rvaMap) {
    auto mod = Sx::Platform::WaitForModule(SX_GAME_ASSEMBLY_NAME);
    if (!mod) return false;

    Sx::InitOptions opts{};
    opts.customExportResolver = [base = mod.base, &rvaMap](std::string_view name) -> void* {
        if (auto it = rvaMap.find(std::string(name)); it != rvaMap.end()) {
            return reinterpret_cast<void*>(base + it->second);
        }
        return nullptr; // Fall back to DynLib::GetSymbol / affix recovery
    };
    return Sx::Init(opts) == Sx::InitResult::Ok;
}
```

### Example 2: Inspecting GC Heap Usage Directly via `GetExports()`

```cpp
#include "./SxIL2CPP_v2/core.h"

void LogManagedHeapStats() {
    const Sx::Exports& ex = Sx::GetExports();
    if (ex.il2cpp_gc_get_used_size && ex.il2cpp_gc_get_heap_size) {
        SX_LOG_INFO("GC", "Used=%lld KiB / Heap=%lld KiB",
                    static_cast<long long>(ex.il2cpp_gc_get_used_size() / 1024),
                    static_cast<long long>(ex.il2cpp_gc_get_heap_size() / 1024));
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Always Null-Check `OPT` Exports Before Calling**
> Required exports (`REQ`) are guaranteed non-null while `Sx::IsInitialized()` is `true`, whereas optional exports (`OPT`) — such as `il2cpp_gc_wbarrier_set_field`, `il2cpp_class_for_each`, or `il2cpp_add_internal_call` — may be `nullptr` on older Unity versions or stripped builds. Always check `if (ex.il2cpp_...)` first!

> [!TIP]
> **Free Strings Allocated by `il2cpp_type_get_name` via `il2cpp_free`**
> `il2cpp_type_get_name` and `il2cpp_type_get_assembly_qualified_name` return heap buffers allocated by IL2CPP's internal allocator. Prefer higher-level wrappers like [Sx::Type::Name()](../03%20-%20API%20&%20Reflection/Type.md) which free them automatically via `ex.il2cpp_free`.

---

## Cross-References (XRefs)

- **Built On:** [Types & Handles](Types%20&%20Handles.md) · [DynLib](DynLib.md) · [Log](Log.md)
- **Consumers:** [Initializer](Initializer.md) · [RuntimeLayout](RuntimeLayout.md) · [GcHandle & WriteBarrier](GcHandle%20&%20WriteBarrier.md) · [Marshal](Marshal.md) · [ICall](ICall.md) · [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [ThreadGuard](ThreadGuard.md)
- **Binary Recovery Companion:** [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md)
- **Concepts:** [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
