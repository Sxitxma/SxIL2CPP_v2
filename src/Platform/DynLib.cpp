#include "../../include/SxIL2CPP/Platform/DynLib.hpp"

#include <atomic>
#include <chrono>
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

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x10000000L) return false;

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const uint32_t sizeOfImage = nt->OptionalHeader.SizeOfImage;
    if (sizeOfImage == 0u) return false;

    if (nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) return false;
    const IMAGE_DATA_DIRECTORY& exportDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (exportDir.VirtualAddress == 0u || exportDir.Size < sizeof(IMAGE_EXPORT_DIRECTORY)) return false;
    if (exportDir.VirtualAddress >= sizeOfImage ||
        exportDir.Size > sizeOfImage - exportDir.VirtualAddress) {
        return false;
    }

    const auto* exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + exportDir.VirtualAddress);
    if (exp->NumberOfNames == 0u || exp->NumberOfFunctions == 0u) return true;
    if (exp->AddressOfNames == 0u || exp->AddressOfNameOrdinals == 0u || exp->AddressOfFunctions == 0u) {
        return false;
    }

    const uint64_t namesBytes = static_cast<uint64_t>(exp->NumberOfNames) * sizeof(uint32_t);
    const uint64_t ordsBytes  = static_cast<uint64_t>(exp->NumberOfNames) * sizeof(uint16_t);
    const uint64_t funcsBytes = static_cast<uint64_t>(exp->NumberOfFunctions) * sizeof(uint32_t);

    if (exp->AddressOfNames >= sizeOfImage || namesBytes > sizeOfImage - exp->AddressOfNames) return false;
    if (exp->AddressOfNameOrdinals >= sizeOfImage || ordsBytes > sizeOfImage - exp->AddressOfNameOrdinals) return false;
    if (exp->AddressOfFunctions >= sizeOfImage || funcsBytes > sizeOfImage - exp->AddressOfFunctions) return false;

    const auto* names     = reinterpret_cast<const uint32_t*>(base + exp->AddressOfNames);
    const auto* ordinals  = reinterpret_cast<const uint16_t*>(base + exp->AddressOfNameOrdinals);
    const auto* functions = reinterpret_cast<const uint32_t*>(base + exp->AddressOfFunctions);

    const uint32_t expStart = exportDir.VirtualAddress;
    const uint32_t expEnd   = exportDir.VirtualAddress + exportDir.Size;

    for (uint32_t i = 0u; i < exp->NumberOfNames; ++i) {
        const uint32_t nameRva = names[i];
        if (nameRva == 0u || nameRva >= sizeOfImage) continue;

        const char*  exportName = reinterpret_cast<const char*>(base + nameRva);
        const size_t maxLen     = static_cast<size_t>(sizeOfImage - nameRva);
        const void*  nulPtr     = std::memchr(exportName, '\0', maxLen);
        if (!nulPtr) continue;

        const uint16_t ord = ordinals[i];
        if (ord >= exp->NumberOfFunctions) continue;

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
        if (base == 0u || path.empty()) return;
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
                entries[i].base = base;
                (void)CopyNullTerminated(path, entries[i].path, sizeof(entries[i].path));
                Release();
                return;
            }
        }
        const size_t slot = nextEvict % kSlots;
        nextEvict         = (nextEvict + 1u) % kSlots;
        entries[slot].base = base;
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
    if (!info || !info->dlpi_name || info->dlpi_name[0] == '\0') return 0;

    const std::string_view dlName(info->dlpi_name);
    if (MatchesModulePath(dlName, ctx->name)) {
        ctx->base  = static_cast<uintptr_t>(info->dlpi_addr);
        ctx->phdr  = info->dlpi_phdr;
        ctx->phnum = info->dlpi_phnum;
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
    if (!info || static_cast<uintptr_t>(info->dlpi_addr) != ctx->targetBase) return 0;
    if (info->dlpi_name && info->dlpi_name[0] != '\0') {
        ctx->found = CopyNullTerminated(info->dlpi_name, ctx->outPath, ctx->outCap);
    }
    return 1;
}

struct ElfEnumCtx {
    uintptr_t          targetBase = 0u;
    ExportEnumCallback cb         = nullptr;
    void*              userData   = nullptr;
    bool               walked     = false;
};

int EnumerateElfExportsCallback(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    auto* ctx = static_cast<ElfEnumCtx*>(data);
    if (!info || static_cast<uintptr_t>(info->dlpi_addr) != ctx->targetBase) return 0;

    const ElfW(Dyn)* dynamic = nullptr;
    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dynamic = reinterpret_cast<const ElfW(Dyn)*>(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (!dynamic) return 1;

    const ElfW(Sym)* symtab   = nullptr;
    const char*      strtab   = nullptr;
    size_t           strsz    = 0u;
    const uint32_t*  sysvHash = nullptr;
    const uint32_t*  gnuHash  = nullptr;

    for (const ElfW(Dyn)* d = dynamic; d->d_tag != DT_NULL; ++d) {
        switch (d->d_tag) {
            case DT_SYMTAB:
                symtab = reinterpret_cast<const ElfW(Sym)*>(d->d_un.d_ptr);
                break;
            case DT_STRTAB:
                strtab = reinterpret_cast<const char*>(d->d_un.d_ptr);
                break;
            case DT_STRSZ:
                strsz = static_cast<size_t>(d->d_un.d_val);
                break;
            case DT_HASH:
                sysvHash = reinterpret_cast<const uint32_t*>(d->d_un.d_ptr);
                break;
            case DT_GNU_HASH:
                gnuHash = reinterpret_cast<const uint32_t*>(d->d_un.d_ptr);
                break;
            default:
                break;
        }
    }

    if (!symtab || !strtab) return 1;

    const auto fixPtr = [base = static_cast<uintptr_t>(info->dlpi_addr)](const void* p) -> uintptr_t {
        const auto addr = reinterpret_cast<uintptr_t>(p);
        return (addr < base) ? (base + addr) : addr;
    };
    symtab = reinterpret_cast<const ElfW(Sym)*>(fixPtr(symtab));
    strtab = reinterpret_cast<const char*>(fixPtr(strtab));
    if (sysvHash) sysvHash = reinterpret_cast<const uint32_t*>(fixPtr(sysvHash));
    if (gnuHash)  gnuHash  = reinterpret_cast<const uint32_t*>(fixPtr(gnuHash));

    size_t symCount = 0u;
    if (sysvHash) {
        // SysV hash header: [nbucket, nchain, ...] where nchain == number of dynsym entries.
        symCount = sysvHash[1];
    } else if (gnuHash) {
        // GNU hash header: [nbuckets, symoffset, bloom_size, bloom_shift].
        const uint32_t nbuckets  = gnuHash[0];
        const uint32_t symoffset = gnuHash[1];
        const uint32_t bloomSize = gnuHash[2];
        if (nbuckets > 0u) {
            const auto* buckets = reinterpret_cast<const uint32_t*>(
                reinterpret_cast<const uint8_t*>(gnuHash + 4) +
                static_cast<size_t>(bloomSize) * sizeof(ElfW(Addr)));
            const uint32_t* chains = buckets + nbuckets;

            uint32_t maxSym   = 0u;
            bool     foundAny = false;
            for (uint32_t i = 0u; i < nbuckets; ++i) {
                if (buckets[i] >= symoffset && (!foundAny || buckets[i] > maxSym)) {
                    maxSym   = buckets[i];
                    foundAny = true;
                }
            }
            if (foundAny) {
                uint32_t idx = maxSym;
                constexpr uint32_t kMaxChainWalk = 1u << 20;
                uint32_t walked = 0u;
                while ((chains[idx - symoffset] & 1u) == 0u && walked < kMaxChainWalk) {
                    ++idx;
                    ++walked;
                }
                symCount = static_cast<size_t>(idx) + 1u;
            }
        }
    }

    ctx->walked = true;
    for (size_t i = 0u; i < symCount; ++i) {
        const ElfW(Sym)& sym = symtab[i];
        if (sym.st_value == 0 || sym.st_shndx == SHN_UNDEF || sym.st_name == 0) continue;

        const char* symName = strtab + sym.st_name;
        size_t      nameLen = 0u;
        if (strsz > 0u) {
            if (sym.st_name >= strsz) continue;
            const void* nulPtr = std::memchr(symName, '\0', strsz - sym.st_name);
            if (!nulPtr) continue;
            nameLen = static_cast<size_t>(static_cast<const char*>(nulPtr) - symName);
        } else {
            nameLen = std::strlen(symName);
        }

        const uintptr_t symAddr = (sym.st_shndx == SHN_ABS)
                                      ? static_cast<uintptr_t>(sym.st_value)
                                      : (static_cast<uintptr_t>(info->dlpi_addr) +
                                         static_cast<uintptr_t>(sym.st_value));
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

struct MachOExportViews {
    uintptr_t                        base        = 0u;
    intptr_t                         slide       = 0;
    const struct segment_command_64* linkeditSeg = nullptr;
    const struct symtab_command*     symtabCmd   = nullptr;
    uint32_t                         exportsOff  = 0u;
    uint32_t                         exportsSize = 0u;
};

bool ParseMachOExportViews(uintptr_t base, MachOExportViews& out) noexcept {
    out = MachOExportViews{};
    if (base == 0u) return false;

    const auto* header = reinterpret_cast<const struct mach_header_64*>(base);
    if (header->magic != MH_MAGIC_64) return false;
    if (header->sizeofcmds == 0u || header->sizeofcmds > (16u << 20)) return false;

    const uint8_t* cmdsStart = reinterpret_cast<const uint8_t*>(header + 1);
    const uint8_t* cmdsEnd   = cmdsStart + header->sizeofcmds;
    const uint8_t* cmdPtr    = cmdsStart;

    const struct segment_command_64* textSeg = nullptr;

    for (uint32_t i = 0u; i < header->ncmds; ++i) {
        if (cmdPtr + sizeof(struct load_command) > cmdsEnd) {
            return false;
        }
        const auto* lc = reinterpret_cast<const struct load_command*>(cmdPtr);
        if (lc->cmdsize < sizeof(struct load_command) || cmdPtr + lc->cmdsize > cmdsEnd) {
            return false;
        }

        if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(struct segment_command_64)) {
            const auto* seg = reinterpret_cast<const struct segment_command_64*>(cmdPtr);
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
    out.slide = static_cast<intptr_t>(base) - static_cast<intptr_t>(textSeg->vmaddr);
    return true;
}

const uint8_t* ResolveLinkeditSlice(const MachOExportViews& v, uint64_t fileOff, uint64_t byteSize) noexcept {
    if (!v.linkeditSeg || byteSize == 0u) return nullptr;
    if (fileOff < v.linkeditSeg->fileoff) return nullptr;

    const uint64_t relOff        = fileOff - v.linkeditSeg->fileoff;
    const uint64_t linkeditLimit = v.linkeditSeg->filesize > 0u ? v.linkeditSeg->filesize : v.linkeditSeg->vmsize;
    if (relOff > linkeditLimit || byteSize > linkeditLimit - relOff) {
        return nullptr;
    }

    const uintptr_t linkeditVm = static_cast<uintptr_t>(v.slide + static_cast<intptr_t>(v.linkeditSeg->vmaddr));
    return reinterpret_cast<const uint8_t*>(linkeditVm + static_cast<uintptr_t>(relOff));
}

bool ReadUleb128(const uint8_t*& p, const uint8_t* end, uint64_t& out) noexcept {
    uint64_t result = 0u;
    unsigned shift  = 0u;
    while (p < end) {
        const uint8_t byte = *p++;
        if (shift >= 64u) return false;
        result |= static_cast<uint64_t>(byte & 0x7Fu) << shift;
        if ((byte & 0x80u) == 0u) {
            out = result;
            return true;
        }
        shift += 7u;
    }
    return false;
}

void* DecodeExportTerminalAddress(uintptr_t base, const uint8_t* termStart, const uint8_t* termEnd) noexcept {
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
        return reinterpret_cast<void*>(base + static_cast<uintptr_t>(symbolOffset));
    }
    if (kind == kKindAbsolute) {
        return reinterpret_cast<void*>(static_cast<uintptr_t>(symbolOffset));
    }
    return nullptr;
}

void* FindInExportTrieExactImpl(uintptr_t        base,
                                const uint8_t*   trieStart,
                                size_t           trieSize,
                                std::string_view target) noexcept {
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
            return DecodeExportTerminalAddress(base, termStart, termEnd);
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
        if (void* p = FindInExportTrieExactImpl(v.base, trieStart, v.exportsSize,
                                                std::string_view(prefixed, symbolName.size() + 1u))) {
            return p;
        }
    }
    return FindInExportTrieExactImpl(v.base, trieStart, v.exportsSize, symbolName);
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
                if (void* addr = DecodeExportTerminalAddress(v.base, termStart, termEnd)) {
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

        void* addr = reinterpret_cast<void*>(static_cast<uintptr_t>(v.slide + static_cast<intptr_t>(sym.n_value)));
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
    if (!mod.native) return nullptr;
    return reinterpret_cast<void*>(
        ::GetProcAddress(static_cast<HMODULE>(mod.native), symBuf));

#elif SX_PLATFORM_IOS
    if (mod.native) {
        if (void* p = dlsym(mod.native, symBuf)) return p;
    }
    if (mod.base != 0u) {
        // Direct Mach-O export trie / symtab resolution (works on stripped IPAs & static IL2CPP, 0 refcount leak).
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
                        if (p) return p;
                    }
                }
                break;
            }
        }
    }
    return dlsym(RTLD_DEFAULT, symBuf);

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    if (mod.native) {
        if (void* p = dlsym(mod.native, symBuf)) return p;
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
                if (p) return p;
            }
        }

        // Direct ELF dynamic symbol lookup fallback (works across Android 7+ linker
        // namespaces and extractNativeLibs="false" split APKs even if dlopen is denied).
        ElfExactMatchCtx exactCtx{symbolName, nullptr};
        (void)EnumerateElfExports(mod.base, &MatchExactCallback, &exactCtx);
        if (exactCtx.result) {
            return exactCtx.result;
        }
    }
    return dlsym(RTLD_DEFAULT, symBuf);
#endif
}

bool EnumerateExports(ModuleHandle mod, ExportEnumCallback cb, void* userData) noexcept {
    if (!mod.Valid() || cb == nullptr) {
        return false;
    }

    const uintptr_t base = mod.base != 0u ? mod.base : reinterpret_cast<uintptr_t>(mod.native);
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
    return mod.base;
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
