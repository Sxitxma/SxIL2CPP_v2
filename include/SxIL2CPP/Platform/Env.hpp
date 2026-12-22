#pragma once

#include "DynLib.hpp"
#include "Platform.hpp"

#include <string>

namespace Sx::Platform::Env {

// Returns true when running under Wine or Steam Proton:
//   Windows: checks ntdll!wine_get_version (and ntdll!wine_get_build_id)
//   Linux:   checks WINEPREFIX / SteamAppId environment variables
//   Other:   false
[[nodiscard]] bool IsWineOrProton() noexcept;

// Returns true when running on Steam Deck hardware / SteamOS Deck session:
//   Windows (Proton): SteamDeck=1 environment variable
//   Linux:            SteamDeck=1 or DMI product_name containing Jupiter/Galileo
//   Other:            false
[[nodiscard]] bool IsSteamDeck() noexcept;

// Returns true when running inside a known Android emulator (BlueStacks, MuMu,
// LDPlayer, Nox, AVD/QEMU, Genymotion, MEmu). Always false on non-Android targets.
[[nodiscard]] bool IsAndroidEmulator() noexcept;

// Returns true on Android when the current process has an ARM->x86 native bridge
// mapped in /proc/self/maps (libhoudini or libndk_translation). False elsewhere.
[[nodiscard]] bool IsAndroidNativeBridge() noexcept;

// Returns a non-empty actionable diagnostic warning on Android if an ARM binary
// is executing under native bridge translation on an x86/x86_64 host; empty otherwise.
[[nodiscard]] std::string DiagnoseAbiMismatch();

// Non-intrusive runtime check for jailbroken iOS environments (loaded tweak dylibs
// and read-only path checks; zero fork/write/ObjC). Always false outside iOS.
[[nodiscard]] bool IsIosJailbrokenRuntime() noexcept;

// Returns the current host process executable or Android package basename.
[[nodiscard]] std::string ProcessName();

// Returns a stable lowercase hex build identifier for a loaded module (for caching
// and Sx::Profile invalidation), or an empty string if unreadable:
//   Windows:       PE "<TimeDateStamp>-<SizeOfImage>" (+ "-<PDB70 GUID>-<Age>" if present)
//   Linux/Android: ELF PT_NOTE NT_GNU_BUILD_ID hex
//   iOS:           Mach-O LC_UUID hex
[[nodiscard]] std::string ModuleBuildId(ModuleHandle mod);

// Returns a concise single-line summary of OS, architecture, process name, and
// detected runtime environment flags.
[[nodiscard]] std::string Summary();

} // namespace Sx::Platform::Env
