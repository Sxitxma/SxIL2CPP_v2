#pragma once

#include "Platform.hpp"

#include <string>
#include <string_view>

namespace Sx::Platform::Paths {

// Per-application writable data directory (zero ObjC, zero JNI):
//   Windows: %LOCALAPPDATA%\SxIL2CPP (fallback: %TEMP%\SxIL2CPP, then BinaryDir)
//   Linux:   $XDG_DATA_HOME/SxIL2CPP (fallback: $HOME/.local/share/SxIL2CPP, then /tmp/SxIL2CPP)
//   Android: /data/data/<pkg>/files (from /proc/self/cmdline; fallback: /data/local/tmp/SxIL2CPP)
//   iOS:     $HOME/Documents (fallback: /tmp)
[[nodiscard]] std::string WritableDir();

// Per-application cache / temporary directory (zero ObjC, zero JNI):
//   Windows: %TEMP%\SxIL2CPP (fallback: %LOCALAPPDATA%\SxIL2CPP\Cache)
//   Linux:   $XDG_CACHE_HOME/SxIL2CPP (fallback: $HOME/.cache/SxIL2CPP, then /tmp/SxIL2CPP)
//   Android: /data/data/<pkg>/cache (from /proc/self/cmdline; fallback: /data/local/tmp/SxIL2CPP)
//   iOS:     $HOME/Library/Caches (fallback: $HOME/tmp, then /tmp)
[[nodiscard]] std::string CacheDir();

// Directory containing the host executable / primary image:
//   Windows:       directory of GetModuleFileNameW(nullptr, ...)
//   Linux/Android: directory of readlink("/proc/self/exe", ...)
//   iOS:           directory of _dyld_get_image_name(0)
[[nodiscard]] std::string BinaryDir();

// Join two path segments using the platform separator ('\\' on Windows, '/' on POSIX),
// collapsing duplicate separators cleanly.
[[nodiscard]] std::string Join(std::string_view a, std::string_view b);

// Recursively create directories along `path` if they do not exist.
// Returns true if `path` exists as a directory upon return.
[[nodiscard]] bool EnsureDir(std::string_view path);

} // namespace Sx::Platform::Paths
