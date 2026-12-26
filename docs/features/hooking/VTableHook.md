# VTableHook

`Sx::Hook::VTableHook` hooks IL2CPP methods by swapping writable function pointers inside `MethodInfo` and `Il2CppClass` vtables—without modifying executable `.text` code pages. Use it to hook virtual methods, interface methods, or Unity messages (`Update`, `Start`, `ExecuteTasks`) with **zero hardware breakpoint slots** on every platform.

```cpp
#include <SxIL2CPP/Hooking/VTableHook.hpp> // or #include "hooks.h"
```

Header: `include/SxIL2CPP/Hooking/VTableHook.hpp`

## Quick Examples

### 1. Hook a Unity message via `MethodInfo*` (zero code patching)

```cpp
#include <SxIL2CPP/API/Image.hpp>
#include <SxIL2CPP/Hooking/VTableHook.hpp>

Sx::Hook::VTableHook g_updateHook;

void OnPlayerUpdate(Il2CppObject* self, const MethodInfo* mi) {
    using OrigFn = void (*)(Il2CppObject*, const MethodInfo*);
    g_updateHook.Original<OrigFn>()(self, mi);
}

Sx::Method update = Sx::Image::AssemblyCSharp().Class("Player").Method("Update", 0);
g_updateHook.Install(update.Raw(), reinterpret_cast<void*>(&OnPlayerUpdate));
```

### 2. Hook a virtual method across a class and all subclasses

```cpp
Sx::Class baseEnemy = Sx::Image::AssemblyCSharp().Class("EnemyBase");
Sx::Method takeDamage = baseEnemy.Method("TakeDamage", 1);

Sx::Hook::VTableHook g_dmgHook;
// propagateSubclasses = true also patches inherited child vtable slots (leaving distinct overrides intact):
bool ok = g_dmgHook.Install(baseEnemy.Raw(), takeDamage.Raw(),
                            reinterpret_cast<void*>(&OnTakeDamage), true);
size_t slotsPatched = g_dmgHook.PatchedVTableSlotCount();
```

### 3. Hook a concrete virtual method from a live object instance

```cpp
Sx::Hook::VTableHook g_instHook;
if (g_instHook.Install(enemyObj.Raw(), baseVirtualMethod.Raw(),
                       reinterpret_cast<void*>(&OnVirtualCall))) {
    // Automatically restores all patched slots when g_instHook goes out of scope
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Install(const MethodInfo*, void* detour)` | Swaps `MethodInfo::methodPointer` (and Unity 2021.2+ `virtualMethodPointer`). |
| `Install(Il2CppClass*, const MethodInfo*, void* detour, bool propagateSubclasses)` | Swaps `MethodInfo` pointers and patches matching vtable slots on the class and its subclasses. |
| `Install(Il2CppObject* instance, const MethodInfo* virtualMethod, void* detour, bool propagateSubclasses)` | Resolves the concrete virtual method on `instance` and installs the vtable hook. |
| `Restore()` | Atomically restores every patched `MethodInfo` and vtable pointer (also runs in `~VTableHook()`). |
| `Original<FnPtr>()` / `OriginalPtr()` / `OriginalVirtualPtr()` | Returns the original function pointer to invoke inside your detour. |
| `IsInstalled()` / `operator bool()` | Returns `true` if the hook is currently active. |
| `HasVTablePatch()` / `PatchedVTableSlotCount()` | Reports whether class vtables were patched and how many slots were updated. |

## Good to Know

- Never touches executable code pages and needs no MinHook, Dobby, or Titanox—meaning it consumes **0 of the 6 hardware slots** on non-jailbroken iOS.
- Only intercepts calls dispatched through `MethodInfo::methodPointer` (such as Unity's `il2cpp_runtime_invoke` callbacks) or virtual/interface vtables; direct AOT calls to non-virtual C# methods bypass it.
- When `propagateSubclasses = true`, `VTableHook` only propagates into derived/implementer vtable slots that still inherit the same pre-hook `methodPtr`, so subclasses with their own distinct override are never misrouted into a single-original detour.
- Keep the `VTableHook` object alive while you want the hook active; destroying it restores all patched pointers automatically.

## See Also

- [SmartRouter](SmartRouter.md) — Automatically chooses `VTableHook` for virtual/interface methods
- [Hook](Hook.md) — Native inline and hardware-breakpoint hooking for non-virtual AOT methods
- [Lifecycle](../unity/Lifecycle.md) — Uses `VTableHook` internally for zero-slot per-frame callbacks
- [Back to All Features](../../APIReference.md)
