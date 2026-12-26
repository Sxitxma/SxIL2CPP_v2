#include "../../include/SxIL2CPP/Platform/Env.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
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
#elif SX_PLATFORM_ANDROID
    #include <cstdlib>
    #include <elf.h>
    #include <fcntl.h>
    #include <link.h>
    #include <sys/system_properties.h>
    #include <sys/utsname.h>
    #include <unistd.h>
#elif SX_PLATFORM_LINUX
    #include <cstdlib>
    #include <elf.h>
    #include <fcntl.h>
    #include <link.h>
    #include <unistd.h>
#elif SX_PLATFORM_IOS
    #include <cstdlib>
    #include <dlfcn.h>
    #include <mach-o/dyld.h>
    #include <mach-o/loader.h>
    #include <unistd.h>
#endif

#if (SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID) && !defined(NT_GNU_BUILD_ID)
    #define NT_GNU_BUILD_ID 3
#endif

namespace Sx::Platform::Env {

namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

void AppendHexBytes(std::string& out, const uint8_t* data, size_t len) {
    if (!data || len == 0u) return;
    out.reserve(out.size() + len * 2u);
    for (size_t i = 0u; i < len; ++i) {
        const uint8_t b = data[i];
        out.push_back(kHexDigits[(b >> 4u) & 0x0Fu]);
        out.push_back(kHexDigits[b & 0x0Fu]);
    }
}

#if SX_PLATFORM_WINDOWS

void AppendHexU32(std::string& out, uint32_t v) {
    char buf[8];
    for (int i = 7; i >= 0; --i) {
        buf[i] = kHexDigits[v & 0x0Fu];
        v >>= 4u;
    }
    out.append(buf, sizeof(buf));
}

void AppendHexU16(std::string& out, uint16_t v) {
    char buf[4];
    for (int i = 3; i >= 0; --i) {
        buf[i] = kHexDigits[v & 0x0Fu];
        v >>= 4u;
    }
    out.append(buf, sizeof(buf));
}

void AppendHexMinimalU32(std::string& out, uint32_t v) {
    if (v == 0u) {
        out.push_back('0');
        return;
    }
    char buf[8];
    size_t pos = sizeof(buf);
    while (v != 0u) {
        buf[--pos] = kHexDigits[v & 0x0Fu];
        v >>= 4u;
    }
    out.append(buf + pos, sizeof(buf) - pos);
}

std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    const int written = ::WideCharToMultiByte(
        CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    if (written <= 0) return {};
    out.resize(static_cast<size_t>(written));
    return out;
}

bool EnvVarEqualsWin(const wchar_t* name, std::wstring_view expected) noexcept {
    if (!name) return false;
    wchar_t buf[64]{};
    const DWORD len = ::GetEnvironmentVariableW(
        name, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (len == 0u || len >= static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]))) {
        return false;
    }
    return std::wstring_view(buf, static_cast<size_t>(len)) == expected;
}

struct CvInfoPdb70 {
    uint32_t signature; // 'RSDS' == 0x53445352
    uint32_t data1;
    uint16_t data2;
    uint16_t data3;
    uint8_t  data4[8];
    uint32_t age;
};
static_assert(sizeof(CvInfoPdb70) == 24u, "CvInfoPdb70 must be 24 bytes");

#endif // SX_PLATFORM_WINDOWS

[[maybe_unused]] char AsciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

[[maybe_unused]] bool ContainsInsensitive(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0u; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0u; j < needle.size(); ++j) {
            if (AsciiLower(haystack[i + j]) != AsciiLower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

std::string_view BasenameOf(std::string_view path) noexcept {
    if (path.empty()) return {};
    const size_t pos = path.find_last_of("/\\");
    return (pos == std::string_view::npos) ? path : path.substr(pos + 1u);
}

#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

bool ReadSmallFile(const char* path, char* buf, size_t cap, size_t& outLen) noexcept {
    outLen = 0u;
    if (!path || !buf || cap < 2u) return false;
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const ssize_t n = ::read(fd, buf, cap - 1u);
    ::close(fd);
    if (n <= 0) return false;
    outLen      = static_cast<size_t>(n);
    buf[outLen] = '\0';
    return true;
}

size_t AlignUpSize(size_t value, size_t align) noexcept {
    return (value + align - 1u) & ~(align - 1u);
}

struct ElfBuildIdCtx {
    uintptr_t   targetBase = 0u;
    bool        foundMod   = false;
    std::string buildId;
};

int FindElfBuildIdCallback(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    auto* ctx = static_cast<ElfBuildIdCtx*>(data);
    if (!info || !info->dlpi_phdr || info->dlpi_phnum == 0u) return 0;

    bool matches = (static_cast<uintptr_t>(info->dlpi_addr) == ctx->targetBase);
    if (!matches) {
        for (ElfW(Half) i = 0u; i < info->dlpi_phnum; ++i) {
            const ElfW(Phdr)& ph = info->dlpi_phdr[i];
            if (ph.p_type == PT_LOAD && ph.p_offset == 0u &&
                static_cast<uintptr_t>(info->dlpi_addr + ph.p_vaddr) == ctx->targetBase) {
                matches = true;
                break;
            }
        }
    }
    if (!matches) return 0;

    ctx->foundMod = true;
    for (ElfW(Half) i = 0u; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr)& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_NOTE || ph.p_memsz == 0u) continue;

        const uintptr_t segStart  = static_cast<uintptr_t>(info->dlpi_addr + ph.p_vaddr);
        const size_t    segSize   = static_cast<size_t>(ph.p_memsz);
        const size_t    noteAlign = (ph.p_align == 8u) ? 8u : 4u;
        if (segSize > (1u << 20)) continue;

        size_t off = 0u;
        while (off + sizeof(ElfW(Nhdr)) <= segSize) {
            ElfW(Nhdr) nhdr{};
            if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(segStart + off), nhdr)) {
                break;
            }
            const size_t nameOff = off + sizeof(ElfW(Nhdr));
            if (static_cast<size_t>(nhdr.n_namesz) > segSize - nameOff) {
                break;
            }
            const size_t alignedName = AlignUpSize(static_cast<size_t>(nhdr.n_namesz), noteAlign);
            if (alignedName < static_cast<size_t>(nhdr.n_namesz) || alignedName > segSize - nameOff) {
                break;
            }
            const size_t descOff = nameOff + alignedName;
            if (static_cast<size_t>(nhdr.n_descsz) > segSize - descOff) {
                break;
            }
            const size_t alignedDesc = AlignUpSize(static_cast<size_t>(nhdr.n_descsz), noteAlign);
            if (alignedDesc < static_cast<size_t>(nhdr.n_descsz) || alignedDesc > segSize - descOff) {
                break;
            }
            const size_t nextOff = descOff + alignedDesc;

            if (nhdr.n_type == NT_GNU_BUILD_ID &&
                nhdr.n_namesz == 4u &&
                nhdr.n_descsz > 0u &&
                nhdr.n_descsz <= 64u) {
                char nameBuf[4]{};
                if (SafeMem::ReadNoFault(reinterpret_cast<const void*>(segStart + nameOff), nameBuf, 4u) &&
                    std::memcmp(nameBuf, "GNU\0", 4u) == 0) {
                    uint8_t descBuf[64]{};
                    if (SafeMem::ReadNoFault(reinterpret_cast<const void*>(segStart + descOff),
                                             descBuf,
                                             static_cast<size_t>(nhdr.n_descsz))) {
                        AppendHexBytes(ctx->buildId, descBuf, static_cast<size_t>(nhdr.n_descsz));
                        return 1;
                    }
                }
            }

            if (nextOff <= off) break;
            off = nextOff;
        }
    }

    return 1;
}

#endif // SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

#if SX_PLATFORM_LINUX

bool HasNonEmptyEnvPosix(const char* name) noexcept {
    if (!name) return false;
    const char* val = std::getenv(name);
    return val != nullptr && val[0] != '\0';
}

bool EnvEqualsPosix(const char* name, std::string_view expected) noexcept {
    if (!name) return false;
    const char* val = std::getenv(name);
    return val != nullptr && std::string_view(val) == expected;
}

#endif // SX_PLATFORM_LINUX

#if SX_PLATFORM_ANDROID

std::string ReadAndroidProp(const char* propName) {
    if (!propName) return {};
    char val[PROP_VALUE_MAX + 1]{};
    const int len = __system_property_get(propName, val);
    if (len <= 0) return {};
    return std::string(val, static_cast<size_t>(len));
}

bool FileContainsAnyToken(const char* path, const char* const* tokens, size_t tokenCount) noexcept {
    const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;

    constexpr size_t kChunk   = 4096u;
    constexpr size_t kOverlap = 64u;
    char buf[kOverlap + kChunk + 1u]{};
    size_t carry = 0u;
    bool   found = false;

    for (;;) {
        const ssize_t n = ::read(fd, buf + carry, kChunk);
        if (n <= 0) break;

        const size_t total = carry + static_cast<size_t>(n);
        buf[total] = '\0';
        const std::string_view window(buf, total);

        for (size_t t = 0u; t < tokenCount; ++t) {
            if (ContainsInsensitive(window, tokens[t])) {
                found = true;
                break;
            }
        }
        if (found) break;

        carry = (total > kOverlap) ? kOverlap : total;
        std::memmove(buf, buf + total - carry, carry);
    }

    ::close(fd);
    return found;
}

const char* DetectAndroidNativeBridgeName() noexcept {
    static constexpr const char* kHoudini[] = {"libhoudini"};
    static constexpr const char* kNdkTrans[] = {"libndk_translation"};
    if (FileContainsAnyToken("/proc/self/maps", kHoudini, 1u)) {
        return "libhoudini";
    }
    if (FileContainsAnyToken("/proc/self/maps", kNdkTrans, 1u)) {
        return "libndk_translation";
    }
    return nullptr;
}

#endif // SX_PLATFORM_ANDROID

constexpr const char* PlatformLabel() noexcept {
#if SX_PLATFORM_WINDOWS
    return "Windows";
#elif SX_PLATFORM_ANDROID
    return "Android";
#elif SX_PLATFORM_IOS
    return "iOS";
#elif SX_PLATFORM_LINUX
    return "Linux";
#else
    return "Unknown";
#endif
}

constexpr const char* ArchLabel() noexcept {
#if SX_ARCH_X64
    return "x64";
#elif SX_ARCH_ARM64
    return "arm64";
#elif SX_ARCH_ARM32
    return "arm32";
#elif SX_ARCH_X86
    return "x86";
#else
    return "unknown";
#endif
}

} // namespace

bool IsWineOrProton() noexcept {
#if SX_PLATFORM_WINDOWS
    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return false;
    return ::GetProcAddress(ntdll, "wine_get_version") != nullptr ||
           ::GetProcAddress(ntdll, "wine_get_build_id") != nullptr;
#elif SX_PLATFORM_LINUX
    return HasNonEmptyEnvPosix("WINEPREFIX") || HasNonEmptyEnvPosix("SteamAppId");
#else
    return false;
#endif
}

bool IsSteamDeck() noexcept {
#if SX_PLATFORM_WINDOWS
    return EnvVarEqualsWin(L"SteamDeck", L"1") || EnvVarEqualsWin(L"STEAM_DECK", L"1");
#elif SX_PLATFORM_LINUX
    if (EnvEqualsPosix("SteamDeck", "1") || EnvEqualsPosix("STEAM_DECK", "1")) {
        return true;
    }
    static constexpr const char* kDmiPaths[] = {
        "/sys/devices/virtual/dmi/id/product_name",
        "/sys/class/dmi/id/product_name",
    };
    char buf[128]{};
    for (const char* path : kDmiPaths) {
        size_t len = 0u;
        if (ReadSmallFile(path, buf, sizeof(buf), len)) {
            const std::string_view product(buf, len);
            if (ContainsInsensitive(product, "Jupiter") ||
                ContainsInsensitive(product, "Galileo")) {
                return true;
            }
        }
    }
    return false;
#else
    return false;
#endif
}

bool IsAndroidEmulator() noexcept {
#if SX_PLATFORM_ANDROID
    if (IsAndroidNativeBridge()) {
        return true;
    }

    if (ReadAndroidProp("ro.kernel.qemu") == "1" ||
        ReadAndroidProp("ro.boot.qemu") == "1") {
        return true;
    }

    static constexpr const char* kEmulatorFiles[] = {
        "/dev/qemu_pipe",
        "/dev/socket/qemud",
        "/dev/goldfish_pipe",
        "/sys/qemu_trace",
        "/system/lib/libc_malloc_debug_qemu.so",
        "/dev/bst_gps",
        "/dev/bst_ime",
        "/system/bin/bstfolderd",
        "/data/bluestacks.prop",
        "/system/bin/nox-prop",
        "/system/lib/libnoxd.so",
        "/fstab.nox",
        "/system/bin/ldinit",
        "/system/bin/ldmountsf",
        "/dev/ld_pipe",
        "/system/bin/nemud",
        "/dev/nemud",
        "/system/priv-app/MuMuLauncher",
    };
    for (const char* f : kEmulatorFiles) {
        if (::access(f, F_OK) == 0) {
            return true;
        }
    }

    static constexpr const char* kPropNames[] = {
        "ro.hardware",
        "ro.product.model",
        "ro.product.brand",
        "ro.product.manufacturer",
        "ro.product.device",
        "ro.product.board",
        "ro.build.fingerprint",
        "ro.build.characteristics",
    };
    static constexpr const char* kPropMarkers[] = {
        "goldfish",
        "ranchu",
        "vbox86",
        "emulator",
        "sdk_gphone",
        "google_sdk",
        "bluestacks",
        "mumu",
        "nemu",
        "ldplayer",
        "nox",
        "genymotion",
        "droid4x",
        "microvirt",
        "memu",
        "ttvm_x86",
        "android_x86",
    };
    for (const char* prop : kPropNames) {
        const std::string val = ReadAndroidProp(prop);
        if (val.empty()) continue;
        for (const char* marker : kPropMarkers) {
            if (ContainsInsensitive(val, marker)) {
                return true;
            }
        }
    }

    #if SX_ARCH_X64 || SX_ARCH_X86
    static constexpr const char* kCpuMarkers[] = {
        "hypervisor",
        "qemu",
        "virtualbox",
        "kvm",
        "vmware",
    };
    if (FileContainsAnyToken("/proc/cpuinfo", kCpuMarkers, sizeof(kCpuMarkers) / sizeof(kCpuMarkers[0]))) {
        return true;
    }
    #endif

    return false;
#else
    return false;
#endif
}

bool IsAndroidNativeBridge() noexcept {
#if SX_PLATFORM_ANDROID
    return DetectAndroidNativeBridgeName() != nullptr;
#else
    return false;
#endif
}

std::string DiagnoseAbiMismatch() {
#if SX_PLATFORM_ANDROID
    const char* bridgeName = DetectAndroidNativeBridgeName();

    std::string hostMachine;
    struct utsname uts{};
    if (::uname(&uts) == 0) {
        hostMachine = uts.machine;
    }

    const bool hostIsX86 = ContainsInsensitive(hostMachine, "x86") ||
                           ContainsInsensitive(hostMachine, "i386") ||
                           ContainsInsensitive(hostMachine, "i686");
    #if SX_ARCH_ARM64 || SX_ARCH_ARM32
    constexpr bool kBinaryIsArm = true;
    #else
    constexpr bool kBinaryIsArm = false;
    #endif

    if (bridgeName != nullptr || (kBinaryIsArm && hostIsX86)) {
        std::string msg = "ABI mismatch warning: ";
        msg.append(ArchLabel());
        msg.append(" binary running under Android native bridge");
        if (bridgeName != nullptr) {
            msg.append(" (");
            msg.append(bridgeName);
            msg.append(")");
        }
        if (!hostMachine.empty()) {
            msg.append(" on ");
            msg.append(hostMachine);
            msg.append(" host");
        }
        msg.append(". Ensure mod ABI matches target libil2cpp.so; inline hooking across translated code may be unstable.");
        return msg;
    }
    return {};
#else
    return {};
#endif
}

bool IsIosJailbrokenRuntime() noexcept {
#if SX_PLATFORM_IOS
    if (::dlsym(RTLD_DEFAULT, "MSHookFunction") != nullptr ||
        ::dlsym(RTLD_DEFAULT, "LHHookFunctions") != nullptr) {
        return true;
    }

    static constexpr const char* kJbDylibMarkers[] = {
        "MobileSubstrate",
        "SubstrateLoader",
        "CydiaSubstrate",
        "ElleKit",
        "libellekit",
        "libhooker",
        "Substitute",
        "TweakInject",
    };
    const uint32_t count = _dyld_image_count();
    for (uint32_t i = 0u; i < count; ++i) {
        const char* img = _dyld_get_image_name(i);
        if (!img || img[0] == '\0') continue;
        const std::string_view sv(img);
        for (const char* marker : kJbDylibMarkers) {
            if (ContainsInsensitive(sv, marker)) {
                return true;
            }
        }
    }

    static constexpr const char* kJbPaths[] = {
        "/var/jb",
        "/Applications/Cydia.app",
        "/Applications/Sileo.app",
        "/Library/MobileSubstrate/MobileSubstrate.dylib",
        "/usr/lib/libellekit.dylib",
        "/var/jb/usr/lib/libellekit.dylib",
    };
    for (const char* p : kJbPaths) {
        if (::access(p, F_OK) == 0) {
            return true;
        }
    }

    return false;
#else
    return false;
#endif
}

std::string ProcessName() {
#if SX_PLATFORM_WINDOWS
    std::wstring buf(512u, L'\0');
    for (;;) {
        const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0u) return {};
        if (len < static_cast<DWORD>(buf.size())) {
            buf.resize(static_cast<size_t>(len));
            const std::string full = WideToUtf8(buf);
            return std::string(BasenameOf(full));
        }
        if (buf.size() >= 32768u) return {};
        buf.resize(buf.size() * 2u);
    }

#elif SX_PLATFORM_ANDROID
    char buf[512]{};
    size_t len = 0u;
    if (ReadSmallFile("/proc/self/cmdline", buf, sizeof(buf), len) && buf[0] != '\0') {
        const std::string_view firstArg(buf);
        return std::string(BasenameOf(firstArg));
    }
    if (ReadSmallFile("/proc/self/comm", buf, sizeof(buf), len)) {
        std::string_view comm(buf, len);
        while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\r')) {
            comm.remove_suffix(1u);
        }
        if (!comm.empty()) return std::string(comm);
    }
    char exeBuf[4096]{};
    const ssize_t exeLen = ::readlink("/proc/self/exe", exeBuf, sizeof(exeBuf) - 1u);
    if (exeLen > 0) {
        return std::string(BasenameOf(std::string_view(exeBuf, static_cast<size_t>(exeLen))));
    }
    return {};

#elif SX_PLATFORM_LINUX
    char exeBuf[4096]{};
    const ssize_t exeLen = ::readlink("/proc/self/exe", exeBuf, sizeof(exeBuf) - 1u);
    if (exeLen > 0) {
        return std::string(BasenameOf(std::string_view(exeBuf, static_cast<size_t>(exeLen))));
    }
    char buf[256]{};
    size_t len = 0u;
    if (ReadSmallFile("/proc/self/comm", buf, sizeof(buf), len)) {
        std::string_view comm(buf, len);
        while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\r')) {
            comm.remove_suffix(1u);
        }
        return std::string(comm);
    }
    return {};

#elif SX_PLATFORM_IOS
    const char* img0 = _dyld_get_image_name(0);
    if (img0 && img0[0] != '\0') {
        return std::string(BasenameOf(img0));
    }
    const char* prog = ::getprogname();
    return (prog && prog[0] != '\0') ? std::string(prog) : std::string{};
#endif
}

std::string ModuleBuildId(ModuleHandle mod) {
    if (!mod.Valid()) return {};
    const uintptr_t base = GetModuleBase(mod);
    if (base == 0u) return {};

#if SX_PLATFORM_WINDOWS
    IMAGE_DOS_HEADER dos{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), dos)) return {};
    if (dos.e_magic != IMAGE_DOS_SIGNATURE) return {};
    if (dos.e_lfanew <= 0 || dos.e_lfanew > 0x10000000L) return {};
    if (static_cast<uintptr_t>(dos.e_lfanew) > (~static_cast<uintptr_t>(0u) - base)) return {};

    const uintptr_t ntAddr = base + static_cast<uintptr_t>(dos.e_lfanew);
    uint32_t ntSig = 0u;
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(ntAddr), ntSig)) return {};
    if (ntSig != IMAGE_NT_SIGNATURE) return {};

    IMAGE_FILE_HEADER fileHdr{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(ntAddr + sizeof(uint32_t)), fileHdr)) {
        return {};
    }

    const uintptr_t optAddr = ntAddr + sizeof(uint32_t) + sizeof(IMAGE_FILE_HEADER);
    uint16_t optMagic = 0u;
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), optMagic)) return {};

    uint32_t sizeOfImage = 0u;
    IMAGE_DATA_DIRECTORY debugDir{};
    bool hasDebugDir = false;

    if (optMagic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        IMAGE_OPTIONAL_HEADER64 opt64{};
        if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), opt64)) return {};
        sizeOfImage = opt64.SizeOfImage;
        if (opt64.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_DEBUG) {
            debugDir    = opt64.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
            hasDebugDir = true;
        }
    } else if (optMagic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        IMAGE_OPTIONAL_HEADER32 opt32{};
        if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), opt32)) return {};
        sizeOfImage = opt32.SizeOfImage;
        if (opt32.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_DEBUG) {
            debugDir    = opt32.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
            hasDebugDir = true;
        }
    } else {
        return {};
    }

    if (sizeOfImage == 0u) return {};

    std::string id;
    id.reserve(64u);
    AppendHexU32(id, static_cast<uint32_t>(fileHdr.TimeDateStamp));
    id.push_back('-');
    AppendHexU32(id, sizeOfImage);

    if (hasDebugDir &&
        debugDir.VirtualAddress != 0u &&
        debugDir.Size >= sizeof(IMAGE_DEBUG_DIRECTORY) &&
        debugDir.VirtualAddress < sizeOfImage &&
        debugDir.Size <= sizeOfImage - debugDir.VirtualAddress) {
        size_t entryCount = static_cast<size_t>(debugDir.Size) / sizeof(IMAGE_DEBUG_DIRECTORY);
        if (entryCount > 64u) entryCount = 64u;

        for (size_t i = 0u; i < entryCount; ++i) {
            IMAGE_DEBUG_DIRECTORY entry{};
            const uintptr_t entryAddr =
                base + static_cast<uintptr_t>(debugDir.VirtualAddress) + i * sizeof(IMAGE_DEBUG_DIRECTORY);
            if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(entryAddr), entry)) {
                break;
            }
            if (entry.Type != IMAGE_DEBUG_TYPE_CODEVIEW) continue;
            if (entry.AddressOfRawData == 0u || entry.SizeOfData < sizeof(CvInfoPdb70)) continue;
            if (entry.AddressOfRawData >= sizeOfImage ||
                entry.SizeOfData > sizeOfImage - entry.AddressOfRawData) {
                continue;
            }

            CvInfoPdb70 cv{};
            if (!SafeMem::ReadNoFault(
                    reinterpret_cast<const void*>(base + static_cast<uintptr_t>(entry.AddressOfRawData)),
                    cv)) {
                continue;
            }
            constexpr uint32_t kCvPdb70Signature = 0x53445352u; // "RSDS"
            if (cv.signature == kCvPdb70Signature) {
                id.push_back('-');
                AppendHexU32(id, cv.data1);
                AppendHexU16(id, cv.data2);
                AppendHexU16(id, cv.data3);
                AppendHexBytes(id, cv.data4, sizeof(cv.data4));
                id.push_back('-');
                AppendHexMinimalU32(id, cv.age);
                break;
            }
        }
    }

    return id;

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    ElfBuildIdCtx ctx{};
    ctx.targetBase = base;
    ::dl_iterate_phdr(&FindElfBuildIdCallback, &ctx);
    return ctx.buildId;

#elif SX_PLATFORM_IOS
    struct mach_header_64 hdr{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), hdr)) return {};
    if (hdr.magic != MH_MAGIC_64) return {};
    if (hdr.sizeofcmds == 0u || hdr.sizeofcmds > (16u << 20)) return {};

    const uintptr_t cmdsBase = base + sizeof(struct mach_header_64);
    size_t off = 0u;
    for (uint32_t i = 0u; i < hdr.ncmds; ++i) {
        if (off + sizeof(struct load_command) > hdr.sizeofcmds) break;

        struct load_command lc{};
        if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(cmdsBase + off), lc)) break;
        if (lc.cmdsize < sizeof(struct load_command) || off + lc.cmdsize > hdr.sizeofcmds) break;

        if (lc.cmd == LC_UUID && lc.cmdsize >= sizeof(struct uuid_command)) {
            struct uuid_command uc{};
            if (SafeMem::ReadNoFault(reinterpret_cast<const void*>(cmdsBase + off), uc)) {
                std::string id;
                AppendHexBytes(id, uc.uuid, sizeof(uc.uuid));
                return id;
            }
            break;
        }
        off += lc.cmdsize;
    }
    return {};
#endif
}

std::string Summary() {
    std::string out;
    out.reserve(160u);
    out.append(PlatformLabel());
    out.push_back('/');
    out.append(ArchLabel());

    if (const std::string proc = ProcessName(); !proc.empty()) {
        out.append(" proc=");
        out.append(proc);
    }

    if (IsWineOrProton()) {
        out.append(" [wine/proton]");
    }
    if (IsSteamDeck()) {
        out.append(" [steamdeck]");
    }
    if (IsAndroidEmulator()) {
        out.append(" [android-emulator]");
    }
    if (IsAndroidNativeBridge()) {
        out.append(" [android-native-bridge]");
    }
    if (IsIosJailbrokenRuntime()) {
        out.append(" [ios-jailbroken]");
    }

    if (const std::string abiWarn = DiagnoseAbiMismatch(); !abiWarn.empty()) {
        out.append(" | ");
        out.append(abiWarn);
    }

    return out;
}

} // namespace Sx::Platform::Env
