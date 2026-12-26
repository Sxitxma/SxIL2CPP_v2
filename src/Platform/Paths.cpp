#include "../../include/SxIL2CPP/Platform/Paths.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <cerrno>
    #include <cstdlib>
    #include <mach-o/dyld.h>
    #include <sys/stat.h>
    #include <unistd.h>
#elif SX_PLATFORM_ANDROID
    #include <cerrno>
    #include <fcntl.h>
    #include <sys/stat.h>
    #include <unistd.h>
#elif SX_PLATFORM_LINUX
    #include <cerrno>
    #include <cstdlib>
    #include <sys/stat.h>
    #include <unistd.h>
#endif

namespace Sx::Platform::Paths {

namespace {

constexpr bool IsSep(char c) noexcept {
    return c == '/' || c == '\\';
}

#if SX_PLATFORM_WINDOWS
constexpr char kNativeSep = '\\';
#else
constexpr char kNativeSep = '/';
#endif

std::string ParentDirOf(std::string_view filePath) {
    if (filePath.empty()) {
        return {};
    }
    const size_t pos = filePath.find_last_of("/\\");
    if (pos == std::string_view::npos) {
        return {};
    }
    if (pos == 0u) {
        return std::string(1u, filePath[0]);
    }
#if SX_PLATFORM_WINDOWS
    if (pos == 2u && filePath[1] == ':') {
        return std::string(filePath.substr(0u, 3u));
    }
#endif
    return std::string(filePath.substr(0u, pos));
}

#if SX_PLATFORM_WINDOWS

std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    const int written = ::WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    out.resize(static_cast<size_t>(written));
    return out;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = ::MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    if (written <= 0) {
        return {};
    }
    out.resize(static_cast<size_t>(written));
    return out;
}

std::string GetEnvUtf8(const wchar_t* name) {
    if (name == nullptr) {
        return {};
    }
    const DWORD needed = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0u) {
        return {};
    }
    std::wstring buf(static_cast<size_t>(needed), L'\0');
    const DWORD written = ::GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0u || written >= needed) {
        return {};
    }
    buf.resize(static_cast<size_t>(written));
    return WideToUtf8(buf);
}

std::string GetTempDirUtf8() {
    wchar_t buf[MAX_PATH + 2]{};
    const DWORD len = ::GetTempPathW(static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])), buf);
    if (len > 0u && len < static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]))) {
        std::wstring_view ws(buf, static_cast<size_t>(len));
        while (ws.size() > 1u && (ws.back() == L'\\' || ws.back() == L'/')) {
            if (ws.size() == 3u && ws[1] == L':') {
                break;
            }
            ws.remove_suffix(1u);
        }
        return WideToUtf8(ws);
    }
    if (std::string envTemp = GetEnvUtf8(L"TEMP"); !envTemp.empty()) {
        return envTemp;
    }
    return GetEnvUtf8(L"TMP");
}

bool IsExistingDirWin(const wchar_t* wpath) noexcept {
    const DWORD attrs = ::GetFileAttributesW(wpath);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u;
}

#elif SX_PLATFORM_ANDROID

std::string ReadAndroidPackageName() {
    const int fd = ::open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return {};
    }

    char buf[256]{};
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1u);
    ::close(fd);
    if (n <= 0) {
        return {};
    }

    buf[static_cast<size_t>(n)] = '\0';
    std::string_view cmd(buf);
    if (cmd.empty()) {
        return {};
    }

    // Strip Android process suffix (e.g. "com.studio.game:remote" -> "com.studio.game").
    if (const size_t colon = cmd.find(':'); colon != std::string_view::npos) {
        cmd = cmd.substr(0u, colon);
    }
    if (cmd.empty() || cmd.find('/') != std::string_view::npos || cmd.find("..") != std::string_view::npos) {
        return {};
    }
    return std::string(cmd);
}

bool PathExistsDirPosix(const std::string& p) noexcept {
    struct stat st{};
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string ResolveAndroidAppDataRoot(const std::string& pkg) {
    if (pkg.empty()) {
        return {};
    }
    const std::string legacyRoot = "/data/data/" + pkg;
    if (PathExistsDirPosix(legacyRoot)) {
        return legacyRoot;
    }
    const unsigned int userId = static_cast<unsigned int>(::getuid()) / 100000u;
    const std::string  userRoot = "/data/user/" + std::to_string(userId) + "/" + pkg;
    if (PathExistsDirPosix(userRoot)) {
        return userRoot;
    }
    return {};
}

#elif SX_PLATFORM_LINUX || SX_PLATFORM_IOS

std::string GetEnvString(const char* name) {
    if (name == nullptr) {
        return {};
    }
    const char* val = std::getenv(name);
    return (val != nullptr && val[0] != '\0') ? std::string(val) : std::string{};
}

#endif

#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
std::string ReadProcSelfExeDir() {
    char buf[4096]{};
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1u);
    if (n <= 0) {
        return {};
    }
    buf[static_cast<size_t>(n)] = '\0';
    return ParentDirOf(std::string_view(buf, static_cast<size_t>(n)));
}
#endif

} // namespace

std::string Join(std::string_view a, std::string_view b) {
    if (a.empty()) {
        return std::string(b);
    }
    if (b.empty()) {
        return std::string(a);
    }

    // Strip redundant trailing separators from `a`, preserving root ("/", "\\", "C:\\").
    while (a.size() > 1u && IsSep(a.back())) {
#if SX_PLATFORM_WINDOWS
        if (a.size() == 3u && a[1] == ':') {
            break;
        }
#endif
        a.remove_suffix(1u);
    }

    // Strip leading separators from `b` so we never emit duplicate separators.
    while (!b.empty() && IsSep(b.front())) {
        b.remove_prefix(1u);
    }
    if (b.empty()) {
        return std::string(a);
    }

    std::string out;
    out.reserve(a.size() + 1u + b.size());
    out.append(a);
    if (!IsSep(out.back())) {
        out.push_back(kNativeSep);
    }
    out.append(b);
    return out;
}

std::string BinaryDir() {
#if SX_PLATFORM_WINDOWS
    std::wstring buf(512u, L'\0');
    for (;;) {
        const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0u) {
            return {};
        }
        if (len < static_cast<DWORD>(buf.size())) {
            buf.resize(static_cast<size_t>(len));
            return ParentDirOf(WideToUtf8(buf));
        }
        if (buf.size() >= 32768u) {
            return {};
        }
        buf.resize(buf.size() * 2u);
    }

#elif SX_PLATFORM_IOS
    const char* img0 = _dyld_get_image_name(0);
    if (img0 != nullptr && img0[0] != '\0') {
        if (std::string dir = ParentDirOf(img0); !dir.empty()) {
            return dir;
        }
    }
    if (std::string home = GetEnvString("HOME"); !home.empty()) {
        return home;
    }
    return "/tmp";

#elif SX_PLATFORM_ANDROID
    if (std::string dir = ReadProcSelfExeDir(); !dir.empty()) {
        return dir;
    }
    return "/data/local/tmp";

#elif SX_PLATFORM_LINUX
    if (std::string dir = ReadProcSelfExeDir(); !dir.empty()) {
        return dir;
    }
    return "/tmp";
#endif
}

std::string WritableDir() {
#if SX_PLATFORM_WINDOWS
    if (std::string localAppData = GetEnvUtf8(L"LOCALAPPDATA"); !localAppData.empty()) {
        return Join(localAppData, "SxIL2CPP");
    }
    if (std::string tempDir = GetTempDirUtf8(); !tempDir.empty()) {
        return Join(tempDir, "SxIL2CPP");
    }
    return BinaryDir();

#elif SX_PLATFORM_ANDROID
    if (const std::string pkg = ReadAndroidPackageName(); !pkg.empty()) {
        if (const std::string appRoot = ResolveAndroidAppDataRoot(pkg); !appRoot.empty()) {
            return appRoot + "/files";
        }
    }
    return "/data/local/tmp/SxIL2CPP";

#elif SX_PLATFORM_IOS
    if (std::string home = GetEnvString("HOME"); !home.empty()) {
        return Join(home, "Documents");
    }
    return "/tmp";

#elif SX_PLATFORM_LINUX
    if (std::string xdgData = GetEnvString("XDG_DATA_HOME"); !xdgData.empty()) {
        return Join(xdgData, "SxIL2CPP");
    }
    if (std::string home = GetEnvString("HOME"); !home.empty()) {
        return Join(home, ".local/share/SxIL2CPP");
    }
    return "/tmp/SxIL2CPP";
#endif
}

std::string CacheDir() {
#if SX_PLATFORM_WINDOWS
    if (std::string tempDir = GetTempDirUtf8(); !tempDir.empty()) {
        return Join(tempDir, "SxIL2CPP");
    }
    if (std::string localAppData = GetEnvUtf8(L"LOCALAPPDATA"); !localAppData.empty()) {
        return Join(Join(localAppData, "SxIL2CPP"), "Cache");
    }
    return BinaryDir();

#elif SX_PLATFORM_ANDROID
    if (const std::string pkg = ReadAndroidPackageName(); !pkg.empty()) {
        if (const std::string appRoot = ResolveAndroidAppDataRoot(pkg); !appRoot.empty()) {
            return appRoot + "/cache";
        }
    }
    return "/data/local/tmp/SxIL2CPP";

#elif SX_PLATFORM_IOS
    if (std::string home = GetEnvString("HOME"); !home.empty()) {
        const std::string caches = Join(home, "Library/Caches");
        struct stat       st{};
        if (::stat(Join(home, "Library").c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            return caches;
        }
        return Join(home, "tmp");
    }
    return "/tmp";

#elif SX_PLATFORM_LINUX
    if (std::string xdgCache = GetEnvString("XDG_CACHE_HOME"); !xdgCache.empty()) {
        return Join(xdgCache, "SxIL2CPP");
    }
    if (std::string home = GetEnvString("HOME"); !home.empty()) {
        return Join(home, ".cache/SxIL2CPP");
    }
    return "/tmp/SxIL2CPP";
#endif
}

bool EnsureDir(std::string_view path) {
    if (path.empty()) {
        return false;
    }

#if SX_PLATFORM_WINDOWS
    std::wstring wpath = Utf8ToWide(path);
    if (wpath.empty()) {
        return false;
    }
    for (wchar_t& ch : wpath) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    while (wpath.size() > 1u && wpath.back() == L'\\') {
        if (wpath.size() == 3u && wpath[1] == L':') {
            break;
        }
        wpath.pop_back();
    }

    if (IsExistingDirWin(wpath.c_str())) {
        return true;
    }

    // Determine where relative directory components begin (skip drive / UNC / \\?\ prefix).
    size_t startIdx = 0u;
    if (wpath.size() >= 4u && wpath.compare(0u, 4u, L"\\\\?\\") == 0) {
        startIdx = (wpath.size() >= 6u && wpath[5] == L':') ? 7u : 4u;
    } else if (wpath.size() >= 2u && wpath[0] == L'\\' && wpath[1] == L'\\') {
        // UNC path: \\server\share\...
        const size_t serverEnd = wpath.find(L'\\', 2u);
        if (serverEnd == std::wstring::npos) {
            return false;
        }
        const size_t shareEnd = wpath.find(L'\\', serverEnd + 1u);
        startIdx              = (shareEnd == std::wstring::npos) ? wpath.size() : (shareEnd + 1u);
    } else if (wpath.size() >= 2u && wpath[1] == L':') {
        startIdx = (wpath.size() >= 3u && wpath[2] == L'\\') ? 3u : 2u;
    } else if (!wpath.empty() && wpath[0] == L'\\') {
        startIdx = 1u;
    }

    for (size_t pos = startIdx; pos < wpath.size(); ) {
        const size_t nextSep = wpath.find(L'\\', pos);
        const size_t endPos  = (nextSep == std::wstring::npos) ? wpath.size() : nextSep;
        if (endPos > pos) {
            const std::wstring prefix = wpath.substr(0u, endPos);
            if (!::CreateDirectoryW(prefix.c_str(), nullptr)) {
                const DWORD err = ::GetLastError();
                if (err != ERROR_ALREADY_EXISTS || !IsExistingDirWin(prefix.c_str())) {
                    return false;
                }
            }
        }
        if (nextSep == std::wstring::npos) {
            break;
        }
        pos = nextSep + 1u;
    }

    return IsExistingDirWin(wpath.c_str());

#elif SX_PLATFORM_POSIX
    std::string p(path);
    while (p.size() > 1u && p.back() == '/') {
        p.pop_back();
    }

    struct stat st{};
    if (::stat(p.c_str(), &st) == 0) {
        return S_ISDIR(st.st_mode);
    }

    size_t pos = (!p.empty() && p[0] == '/') ? 1u : 0u;
    while (pos < p.size()) {
        const size_t nextSep = p.find('/', pos);
        const size_t endPos  = (nextSep == std::string::npos) ? p.size() : nextSep;
        if (endPos > pos) {
            const std::string prefix = p.substr(0u, endPos);
            if (::mkdir(prefix.c_str(), 0755) != 0) {
                if (errno != EEXIST) {
                    return false;
                }
                struct stat pst{};
                if (::stat(prefix.c_str(), &pst) != 0 || !S_ISDIR(pst.st_mode)) {
                    return false;
                }
            }
        }
        if (nextSep == std::string::npos) {
            break;
        }
        pos = nextSep + 1u;
    }

    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

} // namespace Sx::Platform::Paths
