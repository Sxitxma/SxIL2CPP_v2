# Live Object Inspector (`Sx::Inspector`)

`ObjectInspector` prints all fields of a live C# object or a class's static fields into readable text with hex offsets, values, and memory addresses. Use it during development to see what is inside unfamiliar or obfuscated game objects without writing manual field reads.

- **Include:** `#include "./SxIL2CPP_v2/inspector.h"` (or `#include "./SxIL2CPP_v2/include.h"`). Always enabled.
- **Header:** `include/SxIL2CPP/Inspector/ObjectInspector.hpp`

## Quick Examples

### 1. Dump a live object's instance fields

```cpp
#include "./SxIL2CPP_v2/inspector.h"

void PrintPlayer(Sx::Object player) {
    Sx::Inspector::InspectOptions opts{};
    opts.maxDepth            = 2;
    opts.maxArrayElements    = 8;
    opts.includeFieldOffsets = true;

    std::string text = Sx::Inspector::DumpObject(player.Raw(), opts);
    SX_LOG_INFO("Inspect", "\n%s", text.c_str());
}
```

### 2. Inspect a class's static fields safely

```cpp
#include "./SxIL2CPP_v2/inspector.h"

void PrintGameManagerStatics() {
    Sx::Class mgr = Sx::Image::AssemblyCSharp().Class("Game.GameManager");
    if (!mgr) return;

    Sx::Inspector::InspectOptions opts{};
    opts.includeAddresses = true;
    std::string text = Sx::Inspector::DumpStaticFields(mgr.Raw(), opts);
    SX_LOG_INFO("Statics", "\n%s", text.c_str());
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Sx::Inspector::DumpObject(Il2CppObject* obj, opts)` | Formats instance fields, nested structs, arrays, enums, and strings for a live object |
| `Sx::Inspector::DumpStaticFields(Il2CppClass* klass, opts)` | Formats static fields of `klass` via `il2cpp_class_get_static_field_data` |
| `InspectOptions::maxDepth` | Recursion depth for nested objects and structs (default `3`) |
| `InspectOptions::maxArrayElements` | Maximum number of array elements printed per array (default `16`) |
| `InspectOptions::maxStringLength` | Maximum character count printed for managed strings (default `256`) |
| `InspectOptions::includeInherited` | Include fields declared on parent classes (default `true`) |
| `InspectOptions::includeStatic` | Also print static fields during `DumpObject` (default `false`) |
| `InspectOptions::includeAddresses` / `includeFieldOffsets` | Toggle printing object pointer addresses (`true`) and hex field offsets (`true`) |

## Good to Know

- Guards live object, field, string, array, struct, and static reads with `SafeMem` (`ReadNoFault` / `IsReadable`), making it safe to inspect live objects from an ImGui or render thread even while Unity mutates memory concurrently.
- Makes zero managed heap allocations, tracks visited object pointers (`<cycle>`), and guards class parent-chain walks against cycles and runaway inheritance depth (capped at 64).
- `DumpStaticFields` never calls `il2cpp_runtime_class_init` (no `.cctor` side effects), skips RVA-backed fields (`<rva>`), and bounds-checks static offsets against `il2cpp_class_get_data_size` (`<out-of-bounds>`).
- Pass a lower `maxDepth` (like `1` or `2`) when printing large Unity component trees to keep log output short.

## See Also

- [ObjectScanner](ObjectScanner.md) — find live C# objects on the GC heap to pass into `DumpObject`
- [Watch](Watch.md) — snapshot and diff fields on an object before and after an in-game action
- [DevBridge](DevBridge.md) — inspect live objects remotely from a browser or terminal
- [Object](../api/Object.md) — dynamic C++ handle for reading and writing fields
- [Back to All Features](../../APIReference.md)
