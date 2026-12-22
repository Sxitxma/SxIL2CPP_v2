# Sx::HashSet, Queue & Stack

`Collections.hpp` provides pointer-sized handles for C#'s `HashSet<T>`, `Queue<T>`, and `Stack<T>` across all Unity 2018–Unity 6+ assemblies. They are mainly used to inspect or build unique-item sets, FIFO job queues, and LIFO stacks with C#-style brace literals.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Collections.hpp`

## Quick Examples

### 1. Create and iterate a `HashSet<T>`

```cpp
Sx::HashSet<Sx::String> seen = { "spawn", "boss" };      // C#-style brace initialization
seen.Add("loot");                                        // Returns true if newly added
seen.Remove("spawn");

if (seen.Contains("boss")) {
    // Works on both Mono 4.x and CoreFX/Unity 6; return false to stop early
    seen.ForEach([](Sx::String tag) {
        SX_LOG_DEBUG("Tag", "%s", tag.ToSmallUtf8().c_str());
    });
}
```

### 2. Work with FIFO `Queue<T>` and LIFO `Stack<T>`

```cpp
Sx::Queue<int32_t> q = { 10, 20, 30 };                   // First in, first out
q.Enqueue(40);
int32_t front = 0;
if (q.TryPeek(front) && q.TryDequeue(front)) {           // Safe even if queue is empty
    SX_LOG_DEBUG("Queue", "Dequeued %d (left=%d)", front, q.Count());
}

Sx::Stack<Sx::String> history = { "Home", "Shop" };      // Last in, first out
history.Push("Inventory");
Sx::String top{};
if (history.TryPop(top)) {
    SX_LOG_DEBUG("Stack", "Popped %s", top.ToSmallUtf8().c_str());
}
```

### 3. Nest inside other collections (`TypeMap` + `ManagedArg`)

```cpp
// Seamless nesting works with Dictionary, List, and Array
Sx::Dictionary<Sx::String, Sx::HashSet<int32_t>> groups = {
    { "admins", { 1, 2, 3 } },
    { "guests", { 10, 11 } }
};
```

### 4. Get raw pointers, root across frames, and pass to C# methods

```cpp
Sx::HashSet<int32_t> unlocked = { 101, 102 };
Il2CppObject* rawSet = unlocked.Raw();                   // Raw pointer for hooks or C-API
Sx::GcRoot<Il2CppObject> root(unlocked.Raw());           // Keep alive across frames
Sx::HashSet<int32_t> fromRoot(root.Get());               // Re-wrap raw Il2CppObject*

applySetMethod.Invoke<void>(profileObj, unlocked);       // Auto-unwraps HashSet / Queue / Stack
applySetMethod.Invoke<void>(profileObj, root);           // Auto-unwraps GcRoot too
```

## Key APIs

| API | What it does |
|---|---|
| `HashSet<T>::New(cap = 0)` / `{ ... }` | Allocates a managed `HashSet<T>` and optionally fills it. |
| `HashSet`: `Count()`, `Empty()`, `Contains(v)`, `Add(v)`, `Remove(v)`, `Clear()` | Standard set queries and mutations via cached managed methods. |
| `HashSet::ForEach(callback)` | Layout-safe iteration (`CopyTo` fast path with `GetEnumerator` fallback); return `false` to stop early. |
| `Queue<T>::New(cap = 0)` / `{ ... }` | Allocates a managed `Queue<T>`. |
| `Queue`: `Enqueue(v)`, `Dequeue()`, `TryDequeue(out)`, `Peek()`, `TryPeek(out)`, `Contains(v)`, `Clear()`, `Count()`, `Empty()` | Safe FIFO queue operations (`Try*` works even on older runtimes without managed `TryDequeue`). |
| `Stack<T>::New(cap = 0)` / `{ ... }` | Allocates a managed `Stack<T>`. |
| `Stack`: `Push(v)`, `Pop()`, `TryPop(out)`, `Peek()`, `TryPeek(out)`, `Contains(v)`, `Clear()`, `Count()`, `Empty()` | Safe LIFO stack operations (`Try*` falls back cleanly on older runtimes). |
| `Raw()` / `Valid()` / `AsObject()` | Common handle methods on all three types (`Il2CppObject*` / `Sx::Object`). |

## Good to Know

- All three types automatically locate ``HashSet`1``, ``Queue`1``, and ``Stack`1`` whether Unity puts them in `mscorlib`, `System.Core.dll`, `System.dll`, or `System.Collections.dll`.
- Prefer `TryDequeue`/`TryPop`/`TryPeek` over `Dequeue`/`Pop`/`Peek` whenever a collection might be empty.
- All three handles are non-owning (`sizeof == void*`); store `.Raw()` in `Sx::GcRoot<Il2CppObject>` to keep them alive across frames.

## See Also

- [`Sx::Dictionary<K, V>`](Dictionary.md)
- [`Sx::List<T>`](List.md)
- [`ManagedArg<T>`](ManagedArg.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [Back to All Features](../../APIReference.md)
