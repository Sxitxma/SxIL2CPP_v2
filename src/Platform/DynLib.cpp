#include "../../include/SxIL2CPP/Platform/DynLib.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <thread>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <dlfcn.h>
    #include <mach/vm_prot.h>
    #include <mach-o/dyld.h>
    #include <mach-o/loader.h>
    #include <mach-o/nlist.h>
    #include <pthread.h>
    #ifndef LC_DYLD_EXPORTS_TRIE
        #define LC_DYLD_EXPORTS_TRIE (0x33u | LC_REQ_DYLD)
    #endif
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <dlfcn.h>
    #include <elf.h>
    #include <link.h>
    #include <pthread.h>
    #include <sys/syscall.h>
    #include <unistd.h>
#endif

namespace Sx::Platform {

namespace {

bool CopyNullTerminated(std::string_view sv, char* buf, size_t cap) noexcept {
    if (buf == nullptr || cap == 0u || sv.size() >= cap) {
        return false;
    }
    if (!sv.empty()) {
        std::memcpy(buf, sv.data(), sv.size());
    }
    buf[sv.size()] = '\0';
    return true;
}

#if !SX_PLATFORM_WINDOWS
bool EqualsInsensitive(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0u; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + ('a' - 'A'));
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

// Requires either an exact path match, a path-separator suffix match (when query
// contains '/'), or an exact basename match after the last '/' (so "libil2cpp.so"
// matches "...apk!/lib/arm64-v8a/libil2cpp.so" but NOT ".../mylibil2cpp.so").
bool MatchesModulePath(std::string_view loadedPath, std::string_view query) noexcept {
    if (loadedPath.empty() || query.empty()) {
        return false;
    }
    if (EqualsInsensitive(loadedPath, query)) {
        return true;
    }

    const bool queryHasSep = (query.find('/') != std::string_view::npos) ||
                             (query.find('\\') != std::string_view::npos);
    if (queryHasSep) {
        if (query.size() < loadedPath.size()) {
            const size_t offset = loadedPath.size() - query.size();
            const char   prev   = loadedPath[offset - 1u];
            if (prev == '/' || prev == '\\') {
                return EqualsInsensitive(loadedPath.substr(offset), query);
            }
        }
        return false;
    }

    const size_t           sep      = loadedPath.find_last_of("/\\");
    const std::string_view baseName = (sep == std::string_view::npos) ? loadedPath : loadedPath.substr(sep + 1u);
    return EqualsInsensitive(baseName, query);
}
#endif

#if SX_PLATFORM_WINDOWS

bool EnumeratePeExports(uintptr_t base, ExportEnumCallback cb, void* userData) noexcept {
    if (!base || !cb) return false;

    IMAGE_DOS_HEADER dos{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), dos)) return false;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos.e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) || dos.e_lfanew > 0x10000000L) {
        return false;
    }

    const uintptr_t lfanew = static_cast<uintptr_t>(dos.e_lfanew);
    if (lfanew > (~uintptr_t(0) - base)) return false;
    const uintptr_t ntAddr = base + lfanew;

    DWORD ntSig = 0u;
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(ntAddr), ntSig) ||
        ntSig != IMAGE_NT_SIGNATURE) {
        return false;
    }

    if (sizeof(DWORD) > (~uintptr_t(0) - ntAddr)) return false;
    IMAGE_FILE_HEADER fileHdr{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(ntAddr + sizeof(DWORD)), fileHdr)) {
        return false;
    }
    if (fileHdr.SizeOfOptionalHeader < sizeof(WORD)) return false;

    const uintptr_t optOffset = sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
    if (optOffset > (~uintptr_t(0) - ntAddr)) return false;
    const uintptr_t optAddr = ntAddr + optOffset;
    if (static_cast<uintptr_t>(fileHdr.SizeOfOptionalHeader) > (~uintptr_t(0) - optAddr)) {
        return false;
    }

    WORD optMagic = 0u;
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), optMagic)) {
        return false;
    }

    uint32_t             sizeOfImage = 0u;
    uint32_t             numRvaSizes = 0u;
    IMAGE_DATA_DIRECTORY exportDir{};

    if (optMagic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        constexpr size_t kMinOpt64 =
            offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory) +
            (IMAGE_DIRECTORY_ENTRY_EXPORT + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
        if (fileHdr.SizeOfOptionalHeader < kMinOpt64) return false;

        IMAGE_OPTIONAL_HEADER64 opt64{};
        if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), &opt64, kMinOpt64)) {
            return false;
        }
        sizeOfImage = opt64.SizeOfImage;
        numRvaSizes = opt64.NumberOfRvaAndSizes;
        exportDir   = opt64.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    } else if (optMagic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        constexpr size_t kMinOpt32 =
            offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory) +
            (IMAGE_DIRECTORY_ENTRY_EXPORT + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
        if (fileHdr.SizeOfOptionalHeader < kMinOpt32) return false;

        IMAGE_OPTIONAL_HEADER32 opt32{};
        if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), &opt32, kMinOpt32)) {
            return false;
        }
        sizeOfImage = opt32.SizeOfImage;
        numRvaSizes = opt32.NumberOfRvaAndSizes;
        exportDir   = opt32.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    } else {
        return false;
    }

    if (sizeOfImage == 0u || static_cast<uintptr_t>(sizeOfImage) > (~uintptr_t(0) - base)) {
        return false;
    }
    const uint64_t ntHeaderEnd = static_cast<uint64_t>(dos.e_lfanew) +
                                 sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) +
                                 static_cast<uint64_t>(fileHdr.SizeOfOptionalHeader);
    if (ntHeaderEnd > sizeOfImage) return false;

    if (numRvaSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) return false;
    if (exportDir.VirtualAddress == 0u || exportDir.Size < sizeof(IMAGE_EXPORT_DIRECTORY)) return false;
    if (exportDir.VirtualAddress >= sizeOfImage ||
        exportDir.Size > sizeOfImage - exportDir.VirtualAddress) {
        return false;
    }

    IMAGE_EXPORT_DIRECTORY exp{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(base + exportDir.VirtualAddress), exp)) {
        return false;
    }
    if (exp.NumberOfNames == 0u || exp.NumberOfFunctions == 0u) return true;
    if (exp.AddressOfNames == 0u || exp.AddressOfNameOrdinals == 0u || exp.AddressOfFunctions == 0u) {
        return false;
    }

    const uint64_t namesBytes = static_cast<uint64_t>(exp.NumberOfNames) * sizeof(uint32_t);
    const uint64_t ordsBytes  = static_cast<uint64_t>(exp.NumberOfNames) * sizeof(uint16_t);
    const uint64_t funcsBytes = static_cast<uint64_t>(exp.NumberOfFunctions) * sizeof(uint32_t);

    if (exp.AddressOfNames >= sizeOfImage || namesBytes > sizeOfImage - exp.AddressOfNames) return false;
    if (exp.AddressOfNameOrdinals >= sizeOfImage || ordsBytes > sizeOfImage - exp.AddressOfNameOrdinals) return false;
    if (exp.AddressOfFunctions >= sizeOfImage || funcsBytes > sizeOfImage - exp.AddressOfFunctions) return false;

    const auto* names     = reinterpret_cast<const uint32_t*>(base + exp.AddressOfNames);
    const auto* ordinals  = reinterpret_cast<const uint16_t*>(base + exp.AddressOfNameOrdinals);
    const auto* functions = reinterpret_cast<const uint32_t*>(base + exp.AddressOfFunctions);

    if (!SafeMem::IsReadable(names, static_cast<size_t>(namesBytes)) ||
        !SafeMem::IsReadable(ordinals, static_cast<size_t>(ordsBytes)) ||
        !SafeMem::IsReadable(functions, static_cast<size_t>(funcsBytes))) {
        return false;
    }

    const uintptr_t imageEnd      = base + static_cast<uintptr_t>(sizeOfImage);
    uintptr_t       readableStart = 0u;
    uintptr_t       readableEnd   = 0u;

    auto queryReadableEnd = [&](uintptr_t addr) noexcept -> uintptr_t {
        if (addr >= readableStart && addr < readableEnd) {
            return readableEnd;
        }
        constexpr DWORD kReadMask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        MEMORY_BASIC_INFORMATION mbi{};
        if (::VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) {
            return 0u;
        }
        if (mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 ||
            (mbi.Protect & kReadMask) == 0) {
            return 0u;
        }
        uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        uintptr_t regEnd   = (mbi.RegionSize > (~uintptr_t(0) - regStart))
                                 ? ~uintptr_t(0)
                                 : (regStart + mbi.RegionSize);
        if (regEnd > imageEnd) regEnd = imageEnd;
        if (addr < regStart || addr >= regEnd) return 0u;

        readableStart = regStart;
        readableEnd   = regEnd;
        return readableEnd;
    };

    const uint32_t expStart = exportDir.VirtualAddress;
    const uint32_t expEnd   = exportDir.VirtualAddress + exportDir.Size;

    for (uint32_t i = 0u; i < exp.NumberOfNames; ++i) {
        const uint32_t nameRva = names[i];
        if (nameRva == 0u || nameRva >= sizeOfImage) continue;

        const uintptr_t nameAddr = base + nameRva;
        uintptr_t       spanEnd  = queryReadableEnd(nameAddr);
        if (spanEnd <= nameAddr) continue;

        const char* exportName = reinterpret_cast<const char*>(nameAddr);
        const void* nulPtr     = std::memchr(exportName, '\0', spanEnd - nameAddr);
        while (!nulPtr && spanEnd < imageEnd) {
            const uintptr_t prevEnd = spanEnd;
            const uintptr_t nextEnd = queryReadableEnd(prevEnd);
            if (nextEnd <= prevEnd) break;
            readableStart = nameAddr;
            readableEnd   = nextEnd;
            nulPtr        = std::memchr(reinterpret_cast<const char*>(prevEnd), '\0', nextEnd - prevEnd);
            spanEnd       = nextEnd;
        }
        if (!nulPtr) continue;

        const uint16_t ord = ordinals[i];
        if (ord >= exp.NumberOfFunctions) continue;

        const uint32_t funcRva = functions[ord];
        if (funcRva == 0u || funcRva >= sizeOfImage) continue;

        // Skip forwarded exports (RVA pointing inside the export directory itself).
        if (funcRva >= expStart && funcRva < expEnd) continue;

        const size_t nameLen = static_cast<size_t>(static_cast<const char*>(nulPtr) - exportName);
        if (!cb(std::string_view(exportName, nameLen),
                reinterpret_cast<void*>(base + funcRva),
                userData)) {
            return true;
        }
    }

    return true;
}

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

// Fixed-capacity, allocation-free cache mapping ELF module base -> full dlpi_name path
// (preserves Android split-APK paths like ".../split_config.arm64_v8a.apk!/lib/arm64-v8a/libil2cpp.so").
struct ElfPathCache {
    static constexpr size_t kSlots = 16u;
    struct Entry {
        uintptr_t base = 0u;
        char      path[1024]{};
    };

    std::atomic_flag lock{};
    Entry            entries[kSlots]{};
    size_t           nextEvict = 0u;

    void Acquire() noexcept {
        while (lock.test_and_set(std::memory_order_acquire)) {}
    }
    void Release() noexcept {
        lock.clear(std::memory_order_release);
    }

    void Store(uintptr_t base, std::string_view path) noexcept {
        if (base == 0u || path.empty() || path.size() >= sizeof(Entry::path)) return;
        Acquire();
        for (size_t i = 0u; i < kSlots; ++i) {
            if (entries[i].base == base) {
                (void)CopyNullTerminated(path, entries[i].path, sizeof(entries[i].path));
                Release();
                return;
            }
        }
        for (size_t i = 0u; i < kSlots; ++i) {
            if (entries[i].base == 0u) {
                entries[i].base    = base;
                entries[i].path[0] = '\0';
                (void)CopyNullTerminated(path, entries[i].path, sizeof(entries[i].path));
                Release();
                return;
            }
        }
        const size_t slot     = nextEvict % kSlots;
        nextEvict             = (nextEvict + 1u) % kSlots;
        entries[slot].base    = base;
        entries[slot].path[0] = '\0';
        (void)CopyNullTerminated(path, entries[slot].path, sizeof(entries[slot].path));
        Release();
    }

    bool Lookup(uintptr_t base, char* outPath, size_t outCap) noexcept {
        if (base == 0u || outPath == nullptr || outCap == 0u) return false;
        Acquire();
        for (size_t i = 0u; i < kSlots; ++i) {
            if (entries[i].base == base && entries[i].path[0] != '\0') {
                const bool ok = CopyNullTerminated(entries[i].path, outPath, outCap);
                Release();
                return ok;
            }
        }
        Release();
        return false;
    }
};

ElfPathCache& GetElfPathCache() noexcept {
    static ElfPathCache cache;
    return cache;
}

uintptr_t ComputeElfImageBase(const struct dl_phdr_info* info) noexcept {
    if (!info) return 0u;
    const uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    if (info->dlpi_phdr && info->dlpi_phnum > 0) {
        for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
            const ElfW(Phdr)& ph = info->dlpi_phdr[i];
            if (ph.p_type == PT_LOAD && ph.p_offset == 0) {
                const uintptr_t vaddr = static_cast<uintptr_t>(ph.p_vaddr);
                if (vaddr <= (~uintptr_t(0) - loadBias)) {
                    return loadBias + vaddr;
                }
            }
        }
    }
    return loadBias;
}

bool ReadSelfExePath(char* outBuf, size_t cap) noexcept {
    if (!outBuf || cap < 2u) return false;
    const ssize_t len = ::readlink("/proc/self/exe", outBuf, cap - 1u);
    if (len <= 0 || static_cast<size_t>(len) >= cap) {
        return false;
    }
    outBuf[len] = '\0';
    return true;
}

struct ElfFindCtx {
    std::string_view  name;
    uintptr_t         base  = 0u;
    const ElfW(Phdr)* phdr  = nullptr;
    ElfW(Half)        phnum = 0u;
    char              fullPath[1024]{};
    bool              found = false;
};

int FindElfModuleCallback(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    auto* ctx = static_cast<ElfFindCtx*>(data);
    if (!info) return 0;

    char             exeBuf[1024]{};
    std::string_view dlName{};
    if (info->dlpi_name && info->dlpi_name[0] != '\0') {
        dlName = std::string_view(info->dlpi_name);
    } else if (ComputeElfImageBase(info) != 0u && ReadSelfExePath(exeBuf, sizeof(exeBuf))) {
        dlName = std::string_view(exeBuf);
    }
    if (dlName.empty()) return 0;

    if (MatchesModulePath(dlName, ctx->name)) {
        ctx->base  = ComputeElfImageBase(info);
        ctx->phdr  = info->dlpi_phdr;
        ctx->phnum = info->dlpi_phnum;
        if (ctx->base == 0u) return 0;
        (void)CopyNullTerminated(dlName, ctx->fullPath, sizeof(ctx->fullPath));
        ctx->found = true;
        return 1;
    }
    return 0;
}

struct ElfPathByBaseCtx {
    uintptr_t targetBase = 0u;
    char*     outPath    = nullptr;
    size_t    outCap     = 0u;
    bool      found      = false;
};

int FindElfPathByBaseCallback(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    auto* ctx = static_cast<ElfPathByBaseCtx*>(data);
    if (!info) return 0;
    const uintptr_t imgBase  = ComputeElfImageBase(info);
    const uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    if (imgBase != ctx->targetBase && (loadBias == 0u || loadBias != ctx->targetBase)) {
        return 0;
    }
    if (info->dlpi_name && info->dlpi_name[0] != '\0') {
        ctx->found = CopyNullTerminated(info->dlpi_name, ctx->outPath, ctx->outCap);
    } else {
        ctx->found = ReadSelfExePath(ctx->outPath, ctx->outCap);
    }
    return 1;
}

struct ElfLoadSeg {
    uintptr_t start = 0u;
    uintptr_t end   = 0u;
};

struct ElfLoadMap {
    static constexpr size_t kMaxSegs = 32u;
    ElfLoadSeg segs[kMaxSegs]{};
    size_t     count = 0u;

    void Add(uintptr_t start, uintptr_t size) noexcept {
        if (size == 0u || count >= kMaxSegs) return;
        if (size > (~uintptr_t(0) - start)) return;
        segs[count++] = ElfLoadSeg{start, start + size};
    }

    [[nodiscard]] size_t RemainingBytes(uintptr_t addr) const noexcept {
        for (size_t i = 0u; i < count; ++i) {
            if (addr >= segs[i].start && addr < segs[i].end) {
                return segs[i].end - addr;
            }
        }
        return 0u;
    }

    [[nodiscard]] uintptr_t ResolveDynPtr(uintptr_t rawVal,
                                          uintptr_t loadBias,
                                          bool      dynIsWritable) const noexcept {
        if (rawVal == 0u) return 0u;
        const bool directValid = (RemainingBytes(rawVal) > 0u);
        const bool biasedValid = (loadBias != 0u) &&
                                 (rawVal <= (~uintptr_t(0) - loadBias)) &&
                                 (RemainingBytes(loadBias + rawVal) > 0u);
        if (directValid && !biasedValid) return rawVal;
        if (biasedValid && !directValid) return loadBias + rawVal;
        if (directValid && biasedValid) {
#if SX_PLATFORM_ANDROID
            (void)dynIsWritable;
            return loadBias + rawVal;
#else
            return dynIsWritable ? rawVal : (loadBias + rawVal);
#endif
        }
        return 0u;
    }
};

struct ElfEnumCtx {
    uintptr_t          targetBase = 0u;
    ExportEnumCallback cb         = nullptr;
    void*              userData   = nullptr;
    bool               walked     = false;
};

int EnumerateElfExportsCallback(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    auto* ctx = static_cast<ElfEnumCtx*>(data);
    if (!info || !info->dlpi_phdr || info->dlpi_phnum == 0) return 0;

    const uintptr_t imgBase  = ComputeElfImageBase(info);
    const uintptr_t loadBias = static_cast<uintptr_t>(info->dlpi_addr);
    if (imgBase != ctx->targetBase && (loadBias == 0u || loadBias != ctx->targetBase)) {
        return 0;
    }

    ElfLoadMap       loadMap{};
    const ElfW(Dyn)* dynamic       = nullptr;
    size_t           dynamicMaxLen = 0u;
    bool             dynIsWritable = false;

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr)& ph = info->dlpi_phdr[i];
        const uintptr_t vaddr = static_cast<uintptr_t>(ph.p_vaddr);
        if (vaddr > (~uintptr_t(0) - loadBias)) continue;
        const uintptr_t segStart = loadBias + vaddr;

        if (ph.p_type == PT_LOAD) {
            loadMap.Add(segStart, static_cast<uintptr_t>(ph.p_memsz));
        } else if (ph.p_type == PT_DYNAMIC && !dynamic) {
            dynamic       = reinterpret_cast<const ElfW(Dyn)*>(segStart);
            dynamicMaxLen = static_cast<size_t>(ph.p_memsz);
            dynIsWritable = ((ph.p_flags & PF_W) != 0);
        }
    }
    if (!dynamic || loadMap.count == 0u) return 1;

    const size_t dynLoadRemain = loadMap.RemainingBytes(reinterpret_cast<uintptr_t>(dynamic));
    const size_t dynBudget     = (dynamicMaxLen > 0u && (dynLoadRemain == 0u || dynamicMaxLen < dynLoadRemain))
                                     ? dynamicMaxLen
                                     : dynLoadRemain;
    const size_t maxDynEntries = dynBudget / sizeof(ElfW(Dyn));
    if (maxDynEntries == 0u || !SafeMem::IsReadable(dynamic, sizeof(ElfW(Dyn)))) {
        return 1;
    }

    uintptr_t rawSymtab   = 0u;
    uintptr_t rawStrtab   = 0u;
    size_t    strsz       = 0u;
    size_t    syment      = sizeof(ElfW(Sym));
    uintptr_t rawSysvHash = 0u;
    uintptr_t rawGnuHash  = 0u;

    for (size_t i = 0u; i < maxDynEntries; ++i) {
        ElfW(Dyn) d{};
        if (!SafeMem::ReadNoFault(dynamic + i, d) || d.d_tag == DT_NULL) {
            break;
        }
        switch (d.d_tag) {
            case DT_SYMTAB:
                rawSymtab = static_cast<uintptr_t>(d.d_un.d_ptr);
                break;
            case DT_STRTAB:
                rawStrtab = static_cast<uintptr_t>(d.d_un.d_ptr);
                break;
            case DT_STRSZ:
                strsz = static_cast<size_t>(d.d_un.d_val);
                break;
            case DT_SYMENT:
                syment = static_cast<size_t>(d.d_un.d_val);
                break;
            case DT_HASH:
                rawSysvHash = static_cast<uintptr_t>(d.d_un.d_ptr);
                break;
            case DT_GNU_HASH:
                rawGnuHash = static_cast<uintptr_t>(d.d_un.d_ptr);
                break;
            default:
                break;
        }
    }

    if (syment != sizeof(ElfW(Sym))) return 1;

    const uintptr_t symtabAddr = loadMap.ResolveDynPtr(rawSymtab, loadBias, dynIsWritable);
    const uintptr_t strtabAddr = loadMap.ResolveDynPtr(rawStrtab, loadBias, dynIsWritable);
    if (symtabAddr == 0u || strtabAddr == 0u) return 1;

    const size_t symtabRemain = loadMap.RemainingBytes(symtabAddr);
    const size_t strtabRemain = loadMap.RemainingBytes(strtabAddr);
    const size_t maxLoadSyms  = symtabRemain / sizeof(ElfW(Sym));
    if (maxLoadSyms == 0u || strtabRemain == 0u) return 1;

    const size_t effectiveStrSz = (strsz > 0u && strsz < strtabRemain) ? strsz : strtabRemain;

    const uintptr_t sysvAddr = loadMap.ResolveDynPtr(rawSysvHash, loadBias, dynIsWritable);
    const uintptr_t gnuAddr  = loadMap.ResolveDynPtr(rawGnuHash, loadBias, dynIsWritable);

    size_t symCount = 0u;
    if (sysvAddr != 0u) {
        const size_t sysvRemain = loadMap.RemainingBytes(sysvAddr);
        uint32_t     hdr[2]{};
        if (sysvRemain >= sizeof(hdr) && SafeMem::ReadNoFault(reinterpret_cast<const void*>(sysvAddr), hdr)) {
            symCount = static_cast<size_t>(hdr[1]);
        }
    }
    if (symCount == 0u && gnuAddr != 0u) {
        // GNU hash header: [nbuckets, symoffset, bloom_size, bloom_shift].
        const size_t gnuRemain = loadMap.RemainingBytes(gnuAddr);
        uint32_t     ghdr[4]{};
        if (gnuRemain >= sizeof(ghdr) && SafeMem::ReadNoFault(reinterpret_cast<const void*>(gnuAddr), ghdr)) {
            const uint32_t nbuckets  = ghdr[0];
            const uint32_t symoffset = ghdr[1];
            const uint32_t bloomSize = ghdr[2];

            const uint64_t bloomBytes   = static_cast<uint64_t>(bloomSize) * sizeof(ElfW(Addr));
            const uint64_t bucketsBytes = static_cast<uint64_t>(nbuckets) * sizeof(uint32_t);
            const uint64_t chainsOff    = sizeof(ghdr) + bloomBytes + bucketsBytes;

            if (nbuckets > 0u && chainsOff <= gnuRemain &&
                SafeMem::IsReadable(reinterpret_cast<const void*>(gnuAddr), static_cast<size_t>(chainsOff))) {
                const auto* buckets = reinterpret_cast<const uint32_t*>(
                    gnuAddr + sizeof(ghdr) + static_cast<size_t>(bloomBytes));
                const auto*  chains       = buckets + nbuckets;
                const size_t maxChainSyms = (gnuRemain - static_cast<size_t>(chainsOff)) / sizeof(uint32_t);

                uint32_t maxSym   = 0u;
                bool     foundAny = false;
                for (uint32_t i = 0u; i < nbuckets; ++i) {
                    if (buckets[i] >= symoffset && (!foundAny || buckets[i] > maxSym)) {
                        maxSym   = buckets[i];
                        foundAny = true;
                    }
                }
                if (foundAny && static_cast<size_t>(maxSym) < maxLoadSyms) {
                    size_t           idx           = static_cast<size_t>(maxSym);
                    constexpr size_t kMaxChainWalk = size_t{1u} << 20u;
                    size_t           walked        = 0u;
                    bool             validEnd      = false;

                    while (walked < kMaxChainWalk &&
                           idx < maxLoadSyms &&
                           idx >= static_cast<size_t>(symoffset) &&
                           (idx - static_cast<size_t>(symoffset)) < maxChainSyms) {
                        uint32_t chainVal = 0u;
                        if (!SafeMem::ReadNoFault(chains + (idx - static_cast<size_t>(symoffset)), chainVal)) {
                            break;
                        }
                        if ((chainVal & 1u) != 0u) {
                            validEnd = true;
                            break;
                        }
                        ++idx;
                        ++walked;
                    }
                    symCount = validEnd ? (idx + 1u) : idx;
                }
            }
        }
    }

    if (symCount > maxLoadSyms) {
        symCount = maxLoadSyms;
    }

    const auto* symtab = reinterpret_cast<const ElfW(Sym)*>(symtabAddr);
    const auto* strtab = reinterpret_cast<const char*>(strtabAddr);
    if (symCount > 0u &&
        (!SafeMem::IsReadable(symtab, symCount * sizeof(ElfW(Sym))) ||
         !SafeMem::IsReadable(strtab, effectiveStrSz))) {
        return 1;
    }

    ctx->walked = true;
    for (size_t i = 0u; i < symCount; ++i) {
        const ElfW(Sym)& sym = symtab[i];
        if (sym.st_value == 0 || sym.st_shndx == SHN_UNDEF || sym.st_name == 0) continue;
        if (sym.st_name >= effectiveStrSz) continue;

        const char* symName = strtab + sym.st_name;
        const void* nulPtr  = std::memchr(symName, '\0', effectiveStrSz - sym.st_name);
        if (!nulPtr) continue;
        const size_t nameLen = static_cast<size_t>(static_cast<const char*>(nulPtr) - symName);
        if (nameLen == 0u) continue;

        const uintptr_t symVal = static_cast<uintptr_t>(sym.st_value);
        if (sym.st_shndx != SHN_ABS && symVal > (~uintptr_t(0) - loadBias)) continue;
        const uintptr_t symAddr = (sym.st_shndx == SHN_ABS) ? symVal : (loadBias + symVal);
        if (sym.st_shndx != SHN_ABS && loadMap.RemainingBytes(symAddr) == 0u) continue;

        if (!ctx->cb(std::string_view(symName, nameLen), reinterpret_cast<void*>(symAddr), ctx->userData)) {
            return 1;
        }
    }

    return 1;
}

bool EnumerateElfExports(uintptr_t base, ExportEnumCallback cb, void* userData) noexcept {
    if (!base || !cb) return false;
    ElfEnumCtx ctx{};
    ctx.targetBase = base;
    ctx.cb         = cb;
    ctx.userData   = userData;
    dl_iterate_phdr(EnumerateElfExportsCallback, &ctx);
    return ctx.walked;
}

struct ElfExactMatchCtx {
    std::string_view query;
    void*            result = nullptr;
};

bool MatchExactCallback(std::string_view name, void* addr, void* ud) noexcept {
    auto* ctx = static_cast<ElfExactMatchCtx*>(ud);
    if (name == ctx->query) {
        ctx->result = addr;
        return false;
    }
    return true;
}

#elif SX_PLATFORM_IOS

struct MachOSegRange {
    uintptr_t start    = 0u;
    uintptr_t end      = 0u;
    vm_prot_t initprot = 0;
};

struct MachOExportViews {
    static constexpr size_t kMaxSegs = 32u;

    uintptr_t                        base        = 0u;
    uintptr_t                        slide       = 0u;
    const struct segment_command_64* linkeditSeg = nullptr;
    const struct symtab_command*     symtabCmd   = nullptr;
    uint32_t                         exportsOff  = 0u;
    uint32_t                         exportsSize = 0u;
    MachOSegRange                    segs[kMaxSegs]{};
    size_t                           segCount    = 0u;
};

void* FinalizeMachOSymbolAddress(const MachOExportViews& v, uintptr_t rawAddr, bool allowAbsolute) noexcept {
    if (rawAddr == 0u) return nullptr;
    for (size_t i = 0u; i < v.segCount; ++i) {
        if (rawAddr >= v.segs[i].start && rawAddr < v.segs[i].end) {
            void* ptr = reinterpret_cast<void*>(rawAddr);
            return ((v.segs[i].initprot & VM_PROT_EXECUTE) != 0) ? SX_SIGN_PAC_FN(ptr) : ptr;
        }
    }
    return allowAbsolute ? reinterpret_cast<void*>(rawAddr) : nullptr;
}

bool ParseMachOExportViews(uintptr_t base, MachOExportViews& out) noexcept {
    out = MachOExportViews{};
    if (base == 0u) return false;

    struct mach_header_64 hdr{};
    if (!SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), hdr)) {
        return false;
    }
    if (hdr.magic != MH_MAGIC_64) return false;
    if (hdr.sizeofcmds == 0u || hdr.sizeofcmds > (16u << 20)) return false;
    if (sizeof(struct mach_header_64) > (~uintptr_t(0) - base)) return false;
    const uintptr_t cmdsAddr = base + sizeof(struct mach_header_64);
    if (static_cast<uintptr_t>(hdr.sizeofcmds) > (~uintptr_t(0) - cmdsAddr)) return false;
    if (!SafeMem::IsReadable(reinterpret_cast<const void*>(cmdsAddr), hdr.sizeofcmds)) {
        return false;
    }

    const uint8_t* cmdsStart = reinterpret_cast<const uint8_t*>(cmdsAddr);
    const uint8_t* cmdsEnd   = cmdsStart + hdr.sizeofcmds;
    const uint8_t* cmdPtr    = cmdsStart;

    const struct segment_command_64* rawSegs[MachOExportViews::kMaxSegs]{};
    size_t                           rawSegCount = 0u;
    const struct segment_command_64* textSeg     = nullptr;

    for (uint32_t i = 0u; i < hdr.ncmds; ++i) {
        if (static_cast<size_t>(cmdsEnd - cmdPtr) < sizeof(struct load_command)) {
            return false;
        }
        const auto* lc = reinterpret_cast<const struct load_command*>(cmdPtr);
        if (lc->cmdsize < sizeof(struct load_command) ||
            lc->cmdsize > static_cast<size_t>(cmdsEnd - cmdPtr)) {
            return false;
        }

        if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(struct segment_command_64)) {
            const auto* seg = reinterpret_cast<const struct segment_command_64*>(cmdPtr);
            if (rawSegCount < MachOExportViews::kMaxSegs && seg->vmsize > 0u) {
                rawSegs[rawSegCount++] = seg;
            }
            if (std::strncmp(seg->segname, "__LINKEDIT", 16) == 0) {
                out.linkeditSeg = seg;
            } else if (std::strncmp(seg->segname, "__TEXT", 16) == 0) {
                textSeg = seg;
            }
        } else if (lc->cmd == LC_DYLD_EXPORTS_TRIE && lc->cmdsize >= sizeof(struct linkedit_data_command)) {
            const auto* ldc = reinterpret_cast<const struct linkedit_data_command*>(cmdPtr);
            if (ldc->datasize > 0u) {
                out.exportsOff  = ldc->dataoff;
                out.exportsSize = ldc->datasize;
            }
        } else if ((lc->cmd == LC_DYLD_INFO || lc->cmd == LC_DYLD_INFO_ONLY) &&
                   lc->cmdsize >= sizeof(struct dyld_info_command)) {
            const auto* dic = reinterpret_cast<const struct dyld_info_command*>(cmdPtr);
            if (out.exportsSize == 0u && dic->export_size > 0u) {
                out.exportsOff  = dic->export_off;
                out.exportsSize = dic->export_size;
            }
        } else if (lc->cmd == LC_SYMTAB && lc->cmdsize >= sizeof(struct symtab_command)) {
            out.symtabCmd = reinterpret_cast<const struct symtab_command*>(cmdPtr);
        }

        cmdPtr += lc->cmdsize;
    }

    if (!textSeg || !out.linkeditSeg) {
        return false;
    }

    out.base  = base;
    out.slide = base - static_cast<uintptr_t>(textSeg->vmaddr);

    for (size_t i = 0u; i < rawSegCount; ++i) {
        const uintptr_t segStart = static_cast<uintptr_t>(rawSegs[i]->vmaddr) + out.slide;
        const uintptr_t segSize  = static_cast<uintptr_t>(rawSegs[i]->vmsize);
        if (segSize > 0u && segSize <= (~uintptr_t(0) - segStart)) {
            out.segs[out.segCount++] = MachOSegRange{segStart, segStart + segSize, rawSegs[i]->initprot};
        }
    }
    return true;
}

const uint8_t* ResolveLinkeditSlice(const MachOExportViews& v, uint64_t fileOff, uint64_t byteSize) noexcept {
    if (!v.linkeditSeg || byteSize == 0u || byteSize > static_cast<uint64_t>(~size_t(0))) return nullptr;
    if (fileOff < v.linkeditSeg->fileoff) return nullptr;

    const uint64_t relOff        = fileOff - v.linkeditSeg->fileoff;
    const uint64_t linkeditLimit = v.linkeditSeg->filesize > 0u
                                       ? ((v.linkeditSeg->vmsize > 0u && v.linkeditSeg->vmsize < v.linkeditSeg->filesize)
                                              ? v.linkeditSeg->vmsize
                                              : v.linkeditSeg->filesize)
                                       : v.linkeditSeg->vmsize;
    if (relOff > linkeditLimit || byteSize > linkeditLimit - relOff) {
        return nullptr;
    }

    const uintptr_t linkeditVm = static_cast<uintptr_t>(v.linkeditSeg->vmaddr) + v.slide;
    const uintptr_t relPtr     = static_cast<uintptr_t>(relOff);
    if (relPtr > (~uintptr_t(0) - linkeditVm)) return nullptr;

    const auto* slice = reinterpret_cast<const uint8_t*>(linkeditVm + relPtr);
    if (!SafeMem::IsReadable(slice, static_cast<size_t>(byteSize))) {
        return nullptr;
    }
    return slice;
}

bool ReadUleb128(const uint8_t*& p, const uint8_t* end, uint64_t& out) noexcept {
    uint64_t result = 0u;
    unsigned shift  = 0u;
    while (p < end) {
        const uint8_t byte = *p++;
        if (shift >= 64u || (shift == 63u && (byte & 0x7Eu) != 0u)) return false;
        result |= static_cast<uint64_t>(byte & 0x7Fu) << shift;
        if ((byte & 0x80u) == 0u) {
            out = result;
            return true;
        }
        shift += 7u;
    }
    return false;
}

void* DecodeExportTerminalAddress(const MachOExportViews& v,
                                  const uint8_t*          termStart,
                                  const uint8_t*          termEnd) noexcept {
    const uint8_t* p     = termStart;
    uint64_t       flags = 0u;
    if (!ReadUleb128(p, termEnd, flags)) return nullptr;

    // Skip re-exports and lazy stub resolvers (IL2CPP exports are regular symbols).
    constexpr uint64_t kFlagReexport        = 0x08u;
    constexpr uint64_t kFlagStubAndResolver = 0x10u;
    constexpr uint64_t kKindMask            = 0x03u;
    constexpr uint64_t kKindRegular         = 0x00u;
    constexpr uint64_t kKindAbsolute        = 0x02u;

    if ((flags & (kFlagReexport | kFlagStubAndResolver)) != 0u) {
        return nullptr;
    }

    uint64_t symbolOffset = 0u;
    if (!ReadUleb128(p, termEnd, symbolOffset)) return nullptr;

    const uint64_t kind = flags & kKindMask;
    if (kind == kKindRegular) {
        const uintptr_t off = static_cast<uintptr_t>(symbolOffset);
        if (off > (~uintptr_t(0) - v.base)) return nullptr;
        return FinalizeMachOSymbolAddress(v, v.base + off, false);
    }
    if (kind == kKindAbsolute) {
        return FinalizeMachOSymbolAddress(v, static_cast<uintptr_t>(symbolOffset), true);
    }
    return nullptr;
}

void* FindInExportTrieExactImpl(const MachOExportViews& v,
                                const uint8_t*          trieStart,
                                size_t                  trieSize,
                                std::string_view        target) noexcept {
    const uint8_t* trieEnd  = trieStart + trieSize;
    const uint8_t* node     = trieStart;
    size_t         matched  = 0u;

    for (unsigned step = 0u; step < 256u; ++step) {
        if (node < trieStart || node >= trieEnd) return nullptr;

        const uint8_t* p            = node;
        uint64_t       terminalSize = 0u;
        if (!ReadUleb128(p, trieEnd, terminalSize)) return nullptr;
        if (terminalSize > static_cast<size_t>(trieEnd - p)) return nullptr;

        const uint8_t* termStart = p;
        const uint8_t* termEnd   = p + static_cast<size_t>(terminalSize);

        if (matched == target.size()) {
            if (terminalSize == 0u) return nullptr;
            return DecodeExportTerminalAddress(v, termStart, termEnd);
        }

        p = termEnd;
        if (p >= trieEnd) return nullptr;
        const uint8_t childCount = *p++;

        bool foundChild = false;
        for (uint8_t c = 0u; c < childCount; ++c) {
            const uint8_t* labelStart = p;
            const void*    nulPtr     = std::memchr(labelStart, '\0', static_cast<size_t>(trieEnd - labelStart));
            if (!nulPtr) return nullptr;

            const auto*  labelEnd = static_cast<const uint8_t*>(nulPtr);
            const size_t labelLen = static_cast<size_t>(labelEnd - labelStart);
            p                     = labelEnd + 1;

            uint64_t childOff = 0u;
            if (!ReadUleb128(p, trieEnd, childOff)) return nullptr;
            if (childOff >= trieSize) return nullptr;

            if (labelLen > 0u &&
                matched + labelLen <= target.size() &&
                std::memcmp(target.data() + matched, labelStart, labelLen) == 0) {
                const uint8_t* nextNode = trieStart + static_cast<size_t>(childOff);
                if (nextNode == node) return nullptr; // cycle guard
                node = nextNode;
                matched += labelLen;
                foundChild = true;
                break;
            }
        }
        if (!foundChild) {
            return nullptr;
        }
    }
    return nullptr;
}

void* FindInExportTrieExact(const MachOExportViews& v, std::string_view symbolName) noexcept {
    if (v.exportsSize == 0u || symbolName.empty()) return nullptr;
    const uint8_t* trieStart = ResolveLinkeditSlice(v, v.exportsOff, v.exportsSize);
    if (!trieStart) return nullptr;

    // Mach-O C exports carry a leading '_' prefix.
    char prefixed[512];
    if (symbolName.size() + 2u <= sizeof(prefixed)) {
        prefixed[0] = '_';
        std::memcpy(prefixed + 1, symbolName.data(), symbolName.size());
        prefixed[symbolName.size() + 1u] = '\0';
        if (void* p = FindInExportTrieExactImpl(v, trieStart, v.exportsSize,
                                                std::string_view(prefixed, symbolName.size() + 1u))) {
            return p;
        }
    }
    return FindInExportTrieExactImpl(v, trieStart, v.exportsSize, symbolName);
}

bool EnumerateExportTrie(const MachOExportViews& v,
                         ExportEnumCallback      cb,
                         void*                   userData,
                         size_t&                 outEmitted,
                         bool&                   outStopped) noexcept {
    outEmitted = 0u;
    outStopped = false;
    if (v.exportsSize == 0u || !cb) return false;
    const uint8_t* trieStart = ResolveLinkeditSlice(v, v.exportsOff, v.exportsSize);
    if (!trieStart) return false;
    const uint8_t* trieEnd = trieStart + v.exportsSize;

    struct Frame {
        const uint8_t* cursor            = nullptr;
        uint8_t        remainingChildren = 0u;
        size_t         prefixLen         = 0u;
    };

    constexpr size_t kMaxDepth = 64u;
    constexpr size_t kMaxNodes = 500000u;

    Frame  stack[kMaxDepth]{};
    char   nameBuf[1024]{};
    size_t depth        = 0u;
    size_t nodesVisited = 0u;

    auto enterNode = [&](const uint8_t* node, size_t prefixLen) -> bool {
        if (node < trieStart || node >= trieEnd || nodesVisited >= kMaxNodes) {
            return true;
        }
        ++nodesVisited;

        const uint8_t* p            = node;
        uint64_t       terminalSize = 0u;
        if (!ReadUleb128(p, trieEnd, terminalSize)) return true;
        if (terminalSize > static_cast<size_t>(trieEnd - p)) return true;

        const uint8_t* termStart = p;
        const uint8_t* termEnd   = p + static_cast<size_t>(terminalSize);

        if (terminalSize > 0u) {
            nameBuf[prefixLen] = '\0';
            const size_t stripOff = (prefixLen > 0u && nameBuf[0] == '_') ? 1u : 0u;
            if (prefixLen > stripOff) {
                if (void* addr = DecodeExportTerminalAddress(v, termStart, termEnd)) {
                    ++outEmitted;
                    if (!cb(std::string_view(nameBuf + stripOff, prefixLen - stripOff), addr, userData)) {
                        outStopped = true;
                        return false;
                    }
                }
            }
        }

        p = termEnd;
        if (p < trieEnd && depth < kMaxDepth) {
            const uint8_t childCount = *p++;
            if (childCount > 0u) {
                stack[depth++] = Frame{p, childCount, prefixLen};
            }
        }
        return true;
    };

    if (!enterNode(trieStart, 0u)) {
        return true;
    }

    while (depth > 0u) {
        Frame& top = stack[depth - 1u];
        if (top.remainingChildren == 0u) {
            --depth;
            continue;
        }

        const uint8_t* p          = top.cursor;
        const uint8_t* labelStart = p;
        const void*    nulPtr     = std::memchr(labelStart, '\0', static_cast<size_t>(trieEnd - labelStart));
        if (!nulPtr) {
            --depth;
            continue;
        }
        const auto*  labelEnd = static_cast<const uint8_t*>(nulPtr);
        const size_t labelLen = static_cast<size_t>(labelEnd - labelStart);
        p                     = labelEnd + 1;

        uint64_t childOff = 0u;
        if (!ReadUleb128(p, trieEnd, childOff)) {
            --depth;
            continue;
        }

        top.cursor = p;
        --top.remainingChildren;

        if (childOff >= v.exportsSize) {
            continue;
        }
        if (top.prefixLen + labelLen >= sizeof(nameBuf)) {
            continue;
        }

        if (labelLen > 0u) {
            std::memcpy(nameBuf + top.prefixLen, labelStart, labelLen);
        }
        const size_t nextPrefixLen = top.prefixLen + labelLen;
        if (!enterNode(trieStart + static_cast<size_t>(childOff), nextPrefixLen)) {
            return true;
        }
    }

    return true;
}

bool EnumerateMachOSymtab(const MachOExportViews& v,
                          ExportEnumCallback      cb,
                          void*                   userData) noexcept {
    if (!v.symtabCmd || v.symtabCmd->nsyms == 0u || v.symtabCmd->strsize == 0u || !cb) {
        return false;
    }

    const uint64_t symBytes = static_cast<uint64_t>(v.symtabCmd->nsyms) * sizeof(struct nlist_64);
    const uint8_t* symRaw   = ResolveLinkeditSlice(v, v.symtabCmd->symoff, symBytes);
    const uint8_t* strRaw   = ResolveLinkeditSlice(v, v.symtabCmd->stroff, v.symtabCmd->strsize);
    if (!symRaw || !strRaw) {
        return false;
    }

    const auto* symtab = reinterpret_cast<const struct nlist_64*>(symRaw);
    const char* strtab = reinterpret_cast<const char*>(strRaw);

    for (uint32_t i = 0u; i < v.symtabCmd->nsyms; ++i) {
        const struct nlist_64& sym = symtab[i];
        if ((sym.n_type & N_STAB) != 0) continue;
        if ((sym.n_type & N_EXT) == 0) continue;
        if ((sym.n_type & N_TYPE) != N_SECT || sym.n_sect == NO_SECT) continue;
        if (sym.n_value == 0u) continue;
        if (sym.n_un.n_strx == 0u || sym.n_un.n_strx >= v.symtabCmd->strsize) continue;

        const char*  symName = strtab + sym.n_un.n_strx;
        const size_t maxLen  = static_cast<size_t>(v.symtabCmd->strsize - sym.n_un.n_strx);
        const void*  nulPtr  = std::memchr(symName, '\0', maxLen);
        if (!nulPtr) continue;

        const size_t fullLen  = static_cast<size_t>(static_cast<const char*>(nulPtr) - symName);
        const size_t stripOff = (fullLen > 0u && symName[0] == '_') ? 1u : 0u;
        if (fullLen <= stripOff) continue;

        const uintptr_t rawAddr = static_cast<uintptr_t>(sym.n_value) + v.slide;
        void*           addr    = FinalizeMachOSymbolAddress(v, rawAddr, false);
        if (!addr) continue;

        if (!cb(std::string_view(symName + stripOff, fullLen - stripOff), addr, userData)) {
            return true;
        }
    }

    return true;
}

bool EnumerateMachOExports(uintptr_t base, ExportEnumCallback cb, void* userData) noexcept {
    if (base == 0u || !cb) return false;
    MachOExportViews views{};
    if (!ParseMachOExportViews(base, views)) return false;

    size_t trieEmitted = 0u;
    bool   trieStopped = false;
    const bool walkedTrie = EnumerateExportTrie(views, cb, userData, trieEmitted, trieStopped);
    if (trieStopped || trieEmitted > 0u) {
        return true;
    }
    const bool walkedSymtab = EnumerateMachOSymtab(views, cb, userData);
    return walkedTrie || walkedSymtab;
}

void* WalkMachOExportTableExact(uintptr_t base, std::string_view symbolName) noexcept {
    if (base == 0u || symbolName.empty()) return nullptr;
    MachOExportViews views{};
    if (!ParseMachOExportViews(base, views)) return nullptr;

    // Prefer LC_DYLD_EXPORTS_TRIE / LC_DYLD_INFO_ONLY (works on stripped App Store IPAs).
    if (void* p = FindInExportTrieExact(views, symbolName)) {
        return p;
    }

    struct ExactCtx {
        std::string_view query;
        void*            result = nullptr;
    };
    ExactCtx ctx{symbolName, nullptr};
    (void)EnumerateMachOSymtab(
        views,
        [](std::string_view name, void* addr, void* ud) noexcept -> bool {
            auto* c = static_cast<ExactCtx*>(ud);
            if (name == c->query) {
                c->result = addr;
                return false;
            }
            return true;
        },
        &ctx);
    return ctx.result;
}

void* WalkMachOExportTableContaining(uintptr_t base, std::string_view substr) noexcept {
    if (base == 0u || substr.empty()) return nullptr;
    struct SubCtx {
        std::string_view substr;
        void*            result = nullptr;
    };
    SubCtx ctx{substr, nullptr};
    (void)EnumerateMachOExports(
        base,
        [](std::string_view name, void* addr, void* ud) noexcept -> bool {
            auto* c = static_cast<SubCtx*>(ud);
            if (name.find(c->substr) != std::string_view::npos) {
                c->result = addr;
                return false;
            }
            return true;
        },
        &ctx);
    return ctx.result;
}

#endif

} // namespace

ModuleHandle GetLoadedModule(std::string_view name) noexcept {
    if (name.empty()) return {};

#if SX_PLATFORM_WINDOWS
    char nameBuf[512];
    if (!CopyNullTerminated(name, nameBuf, sizeof(nameBuf))) {
        return {};
    }
    HMODULE hMod = ::GetModuleHandleA(nameBuf);
    if (!hMod) return {};
    return ModuleHandle{static_cast<void*>(hMod), reinterpret_cast<uintptr_t>(hMod)};

#elif SX_PLATFORM_IOS
    const uint32_t count = _dyld_image_count();
    for (uint32_t i = 0u; i < count; ++i) {
        const char* imgName = _dyld_get_image_name(i);
        if (!imgName) continue;
        if (MatchesModulePath(std::string_view(imgName), name)) {
            const auto* hdr = _dyld_get_image_header(i);
            if (!hdr) continue;
            // Do NOT call dlopen(..., RTLD_NOLOAD) here — avoids leaking dyld refcounts.
            return ModuleHandle{nullptr, reinterpret_cast<uintptr_t>(hdr)};
        }
    }

    // Auto-fallback to main app binary (image 0) when IL2CPP is statically linked
    // into the main executable instead of UnityFramework.
    if (count > 0u &&
        (EqualsInsensitive(name, "UnityFramework") || EqualsInsensitive(name, SX_GAME_ASSEMBLY_NAME))) {
        const auto* mainHdr = _dyld_get_image_header(0);
        if (mainHdr != nullptr) {
            const uintptr_t mainBase = reinterpret_cast<uintptr_t>(mainHdr);
            if (WalkMachOExportTableExact(mainBase, "il2cpp_domain_get") != nullptr ||
                WalkMachOExportTableContaining(mainBase, "_wasting_your_life") != nullptr ||
                dlsym(RTLD_MAIN_ONLY, "il2cpp_domain_get") != nullptr) {
                return ModuleHandle{nullptr, mainBase};
            }
        }
    }
    return {};

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    ElfFindCtx ctx{};
    ctx.name = name;
    dl_iterate_phdr(FindElfModuleCallback, &ctx);
    if (!ctx.found) return {};

    if (ctx.fullPath[0] != '\0') {
        GetElfPathCache().Store(ctx.base, ctx.fullPath);
    }
    // Do NOT leak a dlopen(..., RTLD_NOLOAD) refcount on lookup.
    return ModuleHandle{nullptr, ctx.base};
#endif
}

ModuleHandle WaitForModule(std::string_view name, uint32_t timeoutMs) noexcept {
    ModuleHandle mod = GetLoadedModule(name);
    if (mod.Valid() || timeoutMs == 0) return mod;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        mod = GetLoadedModule(name);
        if (mod.Valid()) return mod;
    }
    return {};
}

void* GetSymbol(const ModuleHandle& mod, std::string_view symbolName) noexcept {
    if (!mod.Valid() || symbolName.empty()) return nullptr;

    char symBuf[512];
    if (!CopyNullTerminated(symbolName, symBuf, sizeof(symBuf))) {
        return nullptr;
    }

#if SX_PLATFORM_WINDOWS
    HMODULE hMod = static_cast<HMODULE>(mod.native);
    if (!hMod && mod.base != 0u) {
        hMod = reinterpret_cast<HMODULE>(mod.base);
    }
    if (!hMod) return nullptr;
    return reinterpret_cast<void*>(::GetProcAddress(hMod, symBuf));

#elif SX_PLATFORM_IOS
    if (mod.native) {
        return dlsym(mod.native, symBuf);
    }
    if (mod.base != 0u) {
        // Direct Mach-O export trie / symtab resolution (PAC-signs executable symbols, 0 refcount leak).
        if (void* p = WalkMachOExportTableExact(mod.base, symbolName)) {
            return p;
        }
        const uint32_t count = _dyld_image_count();
        for (uint32_t i = 0u; i < count; ++i) {
            if (reinterpret_cast<uintptr_t>(_dyld_get_image_header(i)) == mod.base) {
                if (const char* imgName = _dyld_get_image_name(i)) {
                    if (void* h = dlopen(imgName, RTLD_NOLOAD | RTLD_LAZY)) {
                        void* p = dlsym(h, symBuf);
                        dlclose(h);
                        return p;
                    }
                }
                break;
            }
        }
    }
    return nullptr;

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    if (mod.native) {
        return dlsym(mod.native, symBuf);
    }
    if (mod.base != 0u) {
        char fullPath[1024]{};
        bool havePath = GetElfPathCache().Lookup(mod.base, fullPath, sizeof(fullPath));
        if (!havePath) {
            ElfPathByBaseCtx pctx{};
            pctx.targetBase = mod.base;
            pctx.outPath    = fullPath;
            pctx.outCap     = sizeof(fullPath);
            dl_iterate_phdr(FindElfPathByBaseCallback, &pctx);
            havePath = pctx.found;
            if (havePath) {
                GetElfPathCache().Store(mod.base, fullPath);
            }
        }
        if (havePath && fullPath[0] != '\0') {
            if (void* h = dlopen(fullPath, RTLD_NOLOAD | RTLD_LAZY)) {
                void* p = dlsym(h, symBuf);
                dlclose(h); // Balance refcount immediately — zero leak.
                return p;
            }
        }

        // Direct ELF dynamic symbol lookup fallback ONLY when dlopen(RTLD_NOLOAD) failed
        // (e.g. Android 7+ linker namespaces and extractNativeLibs="false" split APKs).
        ElfExactMatchCtx exactCtx{symbolName, nullptr};
        (void)EnumerateElfExports(mod.base, &MatchExactCallback, &exactCtx);
        return exactCtx.result;
    }
    return nullptr;
#endif
}

bool EnumerateExports(ModuleHandle mod, ExportEnumCallback cb, void* userData) noexcept {
    if (!mod.Valid() || cb == nullptr) {
        return false;
    }

    const uintptr_t base = GetModuleBase(mod);
    if (base == 0u) {
        return false;
    }

#if SX_PLATFORM_WINDOWS
    return EnumeratePeExports(base, cb, userData);
#elif SX_PLATFORM_IOS
    return EnumerateMachOExports(base, cb, userData);
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    return EnumerateElfExports(base, cb, userData);
#endif
}

void* FindExportContaining(const ModuleHandle& mod, std::string_view substr) noexcept {
    if (!mod.Valid() || substr.empty()) return nullptr;

    struct SubstringSearchCtx {
        std::string_view substr;
        void*            result = nullptr;
    };

    SubstringSearchCtx ctx{substr, nullptr};
    (void)EnumerateExports(
        mod,
        [](std::string_view name, void* addr, void* ud) noexcept -> bool {
            auto* c = static_cast<SubstringSearchCtx*>(ud);
            if (name.find(c->substr) != std::string_view::npos) {
                c->result = addr;
                return false;
            }
            return true;
        },
        &ctx);
    return ctx.result;
}

uintptr_t GetModuleBase(const ModuleHandle& mod) noexcept {
    if (mod.base != 0u) {
        return mod.base;
    }
#if SX_PLATFORM_WINDOWS
    return reinterpret_cast<uintptr_t>(mod.native) & ~uintptr_t(3u);
#else
    return 0u;
#endif
}

uint64_t CurrentThreadId() noexcept {
#if SX_PLATFORM_WINDOWS
    return static_cast<uint64_t>(::GetCurrentThreadId());
#elif SX_PLATFORM_IOS
    uint64_t tid = 0;
    pthread_threadid_np(nullptr, &tid);
    return tid;
#elif SX_PLATFORM_ANDROID
    return static_cast<uint64_t>(gettid());
#elif SX_PLATFORM_LINUX
    return static_cast<uint64_t>(syscall(SYS_gettid));
#endif
}

} // namespace Sx::Platform
