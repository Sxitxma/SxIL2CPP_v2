# AI Guidelines for `SxIL2CPP_v2`

> **MANDATORY:** Every AI coding assistant or autonomous agent working in this repository MUST read and follow these rules before making changes.

---

## 1. Compile-Time Efficiency (Thin Headers, Fast Builds)

- **Keep public headers (`.hpp`) ultra-thin.** Use forward declarations (`struct RtClass;`, `class Class;`, etc.) instead of pulling in heavy headers.
- **Put non-trivial implementations in `.cpp` files** under `src/`. Only tiny, zero-overhead hot-path inline accessors and template bodies belong in public headers.
- **Never pull heavy platform or standard headers into public headers:**
  - NO `<windows.h>`, `<dlfcn.h>`, `<mach/mach.h>`, or OS SDK headers in `include/SxIL2CPP/`.
  - NO `<iostream>`, `<sstream>`, `<regex>`, `<fstream>`, or `<thread>` in public headers unless strictly unavoidable for a dedicated header.
  - NO third-party hooking headers (`MinHook.h`, `dobby.h`, `titanox.h`, `substrate.h`) in public headers — keep all backend headers strictly inside `src/Hook/`.
- **Use relative includes inside `include/SxIL2CPP/`** so drop-in `#include "./SxIL2CPP_v2/include.h"` works without requiring extra `-I` compiler include flags.

---

## 2. Performance & Memory Safety

- **Zero-overhead hot paths:** Provide and prefer bound handles (`BoundClass`, `BoundField<T>`, `BoundMethod<Ret(Args...)>`) that resolve metadata once and execute direct pointer/offset operations on hot paths.
- **GC safety is non-negotiable:**
  - Use RAII GC handles (`GcRoot<T>` / `GcWeakRef<T>`) for any managed object stored across frames or outside the stack.
  - Always go through GC write barriers (`il2cpp_gc_wbarrier_set_field` or equivalent wrapper) when storing managed references into heap fields or arrays.
- **Thread safety:** All runtime/metadata caches must be thread-safe (e.g., `std::shared_mutex` for read-heavy caches, atomic init state, per-dump context with zero global mutable state in dumpers).
- **No hacks or brittle layout assumptions:**
  - **NO `verify_sig` hacks** or undefined-behavior signature probing.
  - **NO hardcoded x64 struct offsets** — always discover or abstract Unity version / pointer-width differences through `RuntimeLayout`.
  - Validate null pointers, negative managed string/array lengths, and bounds before dereferencing or `memcpy`.

---

## 3. Clean, Natural Usage

- **Drop-in integration:** A consumer should be able to `#include "./SxIL2CPP_v2/include.h"` and link the library with minimal setup.
- **C#-like syntax:** Keep the public API intuitive and readable for Unity/C# developers (e.g., `Sx::Init()`, `Sx::Class::Find(...)`, `System::String`, `System::Array<T>`, `System::List<T>`, `System::Dictionary<K,V>`).
- **Obfuscation resilience:** Maintain first-class support for pattern matching, structural queries (by base class, interfaces, field/method signatures, attributes), and BeeByte/obfuscated metadata navigation.
- **Cross-platform parity:** Windows (x64/x86), Android (ARM64/ARM32/x64/x86), iOS (ARM64 — both non-jailbroken via Titanox and jailbroken via Dobby/Substrate), and Linux (x64/ARM64). Keep platform specifics isolated behind clean internal abstractions.

---

## 4. Mandatory Documentation & Worklog Policy

Every AI session that modifies code, build scripts, or architecture **MUST** update the `.ai/` knowledge base and `docs/` before finishing:

1. **`.ai/WORKLOG.md`** — Append a dated entry for every session with:
   - **When** (ISO date)
   - **Request** (what was asked)
   - **Why** (motivation / problem being solved)
   - **What** (files created, modified, or removed)
   - **How** (key design or implementation details)
   - **Verification** (builds, tests, or static checks run and their results)
   - **Open issues** (known gaps, follow-ups, or unverified targets)
2. **`.ai/ARCHITECTURE.md`** — Keep module boundaries, data flow, and hooking/runtime diagrams up to date when structure changes.
3. **`.ai/CONVENTIONS.md`** — Update whenever naming, formatting, error-handling, or build conventions evolve.
4. **`.ai/GOTCHAS.md`** — Record every subtle Unity version quirk, IL2CPP ABI trap, platform restriction (e.g., iOS 6-hook hardware breakpoint limit), or compiler edge case discovered.
5. **`docs/` (MANDATORY Per-Feature Doc Maintenance Rule)** — Every time a feature is **added**, **changed/edited**, or **removed**, the AI session **MUST**:
   1. **Create, update, or delete** that feature's dedicated standalone documentation file under `docs/features/<subsystem>/<Feature>.md` (where `<subsystem>` is one of `platform`, `core`, `api`, `system`, `unity`, `hooking`, or `tooling`). Keep each feature page short, written in plain everyday English with low text, lead with **"what it is & main use"**, and include **2–4 quick multi-situation code examples**.
   2. **Add, update, or remove** its row and direct link in the master feature index `docs/APIReference.md` (and keep subsystem overview guides under `docs/*.md` and `README.md` in sync whenever top-level sections, toggles, or counts change).
   3. **Never link `README.md` or any file under `docs/` to `obsidian_vault/`** (`obsidian_vault/` is strictly for AI agents).

### Documentation Audience Boundary (Human vs. AI)

- **`obsidian_vault/` is strictly for AI agents.** It holds the deep internal reference, full header/implementation graph, and edge-case catalog. AI sessions may read and update `obsidian_vault/` as an internal knowledge base, but it is **not** meant for human users.
- **`README.md` and `docs/` are strictly for human users.** Keep them standalone, concise, written in plain everyday English, and example-first, with one dedicated page per feature under `docs/features/` indexed from `docs/APIReference.md`. **NEVER link or point `README.md` or any file under `docs/` to `obsidian_vault/`.**

---

## 5. Security & Hygiene

- **NEVER commit secrets, tokens, private keys, or git credentials** into any file in this repository (including `.ai/`, scripts, CMake files, or tests).
- **Keep vendored third-party code clean:** Strip `.git` directories and unnecessary build artifacts/binaries from `third_party/`, and preserve upstream `LICENSE` files.
- **Respect file ownership and scope:** Do not leave temporary files, scratch dumps, or untracked build outputs in the repository.
