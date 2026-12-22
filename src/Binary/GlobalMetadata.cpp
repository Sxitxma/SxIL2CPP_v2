#include "../../include/SxIL2CPP/Binary/GlobalMetadata.hpp"

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS

#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <mach/mach.h>
    #if defined(__has_include)
        #if __has_include(<mach/mach_vm.h>)
            #include <mach/mach_vm.h>
            #define SX_META_HAS_MACH_VM 1
        #else
            #define SX_META_HAS_MACH_VM 0
        #endif
    #else
        #define SX_META_HAS_MACH_VM 0
    #endif
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <cstdlib>
#endif

namespace Sx::Binary {

namespace {

struct Il2CppStringLiteralEntry {
    uint32_t length    = 0;
    int32_t  dataIndex = 0;
};

static_assert(sizeof(Il2CppStringLiteralEntry) == 8u, "Il2CppStringLiteralEntry must be 8 bytes");

// Maximum plausible global-metadata.dat size (512 MiB sanity cap)
constexpr size_t kMaxMetadataBytes = 512u * 1024u * 1024u;
constexpr size_t kMinHeaderBytes   = sizeof(GlobalMetadataHeader); // 32 bytes

bool CheckTableRange(int32_t offset, int32_t size, size_t totalLimit, size_t& maxEnd) noexcept {
    if (offset < 0 || size < 0) return false;
    if (offset == 0 && size == 0) return true;
    if (static_cast<size_t>(offset) < kMinHeaderBytes) return false;

    const uint64_t end64 = static_cast<uint64_t>(static_cast<uint32_t>(offset)) +
                           static_cast<uint64_t>(static_cast<uint32_t>(size));
    if (end64 > static_cast<uint64_t>(kMaxMetadataBytes)) return false;
    if (totalLimit > 0u && end64 > static_cast<uint64_t>(totalLimit)) return false;

    if (static_cast<size_t>(end64) > maxEnd) {
        maxEnd = static_cast<size_t>(end64);
    }
    return true;
}

bool ValidateHeaderAndInferSize(const uint8_t*        ptr,
                                size_t                knownSize,
                                GlobalMetadataHeader& outHdr,
                                size_t&               outTotalSize) noexcept {
    if (ptr == nullptr) return false;
    if (knownSize != 0u && knownSize < kMinHeaderBytes) return false;

    GlobalMetadataHeader hdr{};
    if (!Platform::SafeMem::ReadNoFault(ptr, hdr)) return false;

    if (hdr.sanity != GlobalMetadataView::kMagic) return false;
    if (hdr.version < GlobalMetadataView::kMinVersion || hdr.version > GlobalMetadataView::kMaxVersion) {
        return false;
    }

    // String literal entry table must be a multiple of 8 bytes (v24..v31)
    if (hdr.stringLiteralSize < 0 || (hdr.stringLiteralSize % static_cast<int32_t>(sizeof(Il2CppStringLiteralEntry))) != 0) {
        return false;
    }

    size_t maxEnd = kMinHeaderBytes;
    if (!CheckTableRange(hdr.stringLiteralOffset, hdr.stringLiteralSize, knownSize, maxEnd)) return false;
    if (!CheckTableRange(hdr.stringLiteralDataOffset, hdr.stringLiteralDataSize, knownSize, maxEnd)) return false;
    if (!CheckTableRange(hdr.stringOffset, hdr.stringSize, knownSize, maxEnd)) return false;

    // Require at least one valid string or string-literal table in header
    if (hdr.stringLiteralOffset == 0 && hdr.stringOffset == 0) return false;

    // Inspect extended header (offset, size) pairs up to first table offset (clamped to 264 bytes)
    // to infer complete metadata file size when scanning live process memory.
    size_t headerLimit = 264u;
    if (hdr.stringLiteralOffset > 0 && static_cast<size_t>(hdr.stringLiteralOffset) < headerLimit) {
        headerLimit = static_cast<size_t>(hdr.stringLiteralOffset);
    }
    if (hdr.stringLiteralDataOffset > 0 && static_cast<size_t>(hdr.stringLiteralDataOffset) < headerLimit) {
        headerLimit = static_cast<size_t>(hdr.stringLiteralDataOffset);
    }
    if (hdr.stringOffset > 0 && static_cast<size_t>(hdr.stringOffset) < headerLimit) {
        headerLimit = static_cast<size_t>(hdr.stringOffset);
    }
    if (knownSize != 0u && knownSize < headerLimit) {
        headerLimit = knownSize;
    }

    if (headerLimit >= kMinHeaderBytes) {
        const size_t pairBytes = (headerLimit - 8u) & ~size_t{7u};
        const size_t pairCount = pairBytes / 8u;
        int32_t      rawPairs[64 * 2]{};
        const size_t clampedPairs = (std::min<size_t>)(pairCount, 64u);
        if (clampedPairs > 0u &&
            Platform::SafeMem::ReadNoFault(ptr + 8u, rawPairs, clampedPairs * 2u * sizeof(int32_t))) {
            for (size_t i = 0u; i < clampedPairs; ++i) {
                const int32_t off = rawPairs[i * 2u];
                const int32_t sz  = rawPairs[i * 2u + 1u];
                if (off < 0 || sz < 0) {
                    // Reject clearly corrupt tables in live memory scan
                    if (knownSize == 0u) return false;
                    break;
                }
                if (off > 0 && static_cast<size_t>(off) >= headerLimit) {
                    const uint64_t end64 = static_cast<uint64_t>(static_cast<uint32_t>(off)) +
                                           static_cast<uint64_t>(static_cast<uint32_t>(sz));
                    if (end64 <= static_cast<uint64_t>(kMaxMetadataBytes) &&
                        (knownSize == 0u || end64 <= static_cast<uint64_t>(knownSize))) {
                        if (static_cast<size_t>(end64) > maxEnd) {
                            maxEnd = static_cast<size_t>(end64);
                        }
                    }
                }
            }
        }
    }

    // Validate the first string literal descriptor if any exist
    if (hdr.stringLiteralSize >= static_cast<int32_t>(sizeof(Il2CppStringLiteralEntry))) {
        Il2CppStringLiteralEntry first{};
        if (!Platform::SafeMem::ReadNoFault(
                ptr + static_cast<size_t>(hdr.stringLiteralOffset), first)) {
            return false;
        }
        if (first.dataIndex < 0) return false;
        const uint64_t litEnd = static_cast<uint64_t>(static_cast<uint32_t>(first.dataIndex)) +
                                static_cast<uint64_t>(first.length);
        if (litEnd > static_cast<uint64_t>(static_cast<uint32_t>(hdr.stringLiteralDataSize))) {
            return false;
        }
    }

    const size_t finalSize = (knownSize != 0u) ? knownSize : maxEnd;
    if (finalSize < maxEnd || finalSize < kMinHeaderBytes) return false;

    // Verify last byte of inferred span is actually readable without faulting
    uint8_t tailProbe = 0u;
    if (!Platform::SafeMem::ReadNoFault(ptr + finalSize - 1u, &tailProbe, 1u)) {
        return false;
    }

    outHdr       = hdr;
    outTotalSize = finalSize;
    return true;
}

bool TryScanRegionForMetadata(uintptr_t           regionBase,
                              size_t              regionSize,
                              GlobalMetadataView& outView) {
    if (regionBase == 0u || regionSize < kMinHeaderBytes || regionSize > kMaxMetadataBytes) {
        return false;
    }

    // Fast path: Unity maps global-metadata.dat at the start of a memory region (offset 0)
    // or at a 4 KiB page boundary inside a larger heap/mmap region.
    constexpr size_t kPageStep = 4096u;
    for (size_t off = 0u; off + kMinHeaderBytes <= regionSize; off += kPageStep) {
        const auto* candidate = reinterpret_cast<const uint8_t*>(regionBase + off);
        uint32_t    magic     = 0u;
        if (!Platform::SafeMem::ReadNoFault(candidate, magic)) {
            continue;
        }
        if (magic != GlobalMetadataView::kMagic) {
            continue;
        }

        GlobalMetadataHeader hdr{};
        size_t               inferredSize = 0u;
        if (ValidateHeaderAndInferSize(candidate, 0u, hdr, inferredSize)) {
            const size_t boundedSize = (std::min)(inferredSize, regionSize - off);
            GlobalMetadataView v     = GlobalMetadataView::FromBuffer(candidate, boundedSize);
            if (v.Valid()) {
                outView = v;
                return true;
            }
        }
    }
    return false;
}

std::FILE* OpenBinaryWrite(const std::string& path) noexcept {
    std::FILE* fp = nullptr;
#if defined(_MSC_VER)
    if (fopen_s(&fp, path.c_str(), "wb") != 0) {
        return nullptr;
    }
#else
    fp = std::fopen(path.c_str(), "wb");
#endif
    return fp;
}

} // namespace

// =============================================================================
// GlobalMetadataView Implementation
// =============================================================================

GlobalMetadataView GlobalMetadataView::FromBuffer(const uint8_t* ptr, size_t size) {
    GlobalMetadataView view{};
    if (!ptr || size < kMinHeaderBytes) return view;

    GlobalMetadataHeader hdr{};
    size_t               validatedSize = 0u;
    if (!ValidateHeaderAndInferSize(ptr, size, hdr, validatedSize)) {
        return view;
    }

    view.data_   = ptr;
    view.size_   = validatedSize;
    view.header_ = hdr;
    return view;
}

GlobalMetadataView GlobalMetadataView::FindInMemory() {
    GlobalMetadataView found{};

#if SX_PLATFORM_WINDOWS
    constexpr DWORD kReadableMask =
        PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY;

    uintptr_t cur = 0x10000u;
    while (true) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (::VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
            break;
        }

        const uintptr_t regionBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    regionSize = static_cast<size_t>(mbi.RegionSize);

        if (mbi.State == MEM_COMMIT &&
            (mbi.Type == MEM_MAPPED || mbi.Type == MEM_PRIVATE) &&
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0u &&
            (mbi.Protect & kReadableMask) != 0u &&
            regionSize >= kMinHeaderBytes &&
            regionSize <= kMaxMetadataBytes) {
            if (TryScanRegionForMetadata(regionBase, regionSize, found)) {
                return found;
            }
        }

        if (regionSize == 0u || regionBase > (std::numeric_limits<uintptr_t>::max)() - regionSize) {
            break;
        }
        const uintptr_t next = regionBase + regionSize;
        if (next <= cur) break;
        cur = next;
    }

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    std::FILE* fp = std::fopen("/proc/self/maps", "r");
    if (!fp) return found;

    struct MapRegion {
        uintptr_t start = 0;
        size_t    size  = 0;
    };
    std::vector<MapRegion> deferredAnon;

    char line[1024]{};
    while (std::fgets(line, static_cast<int>(sizeof(line)), fp) != nullptr) {
        char* endPtr = nullptr;
        const unsigned long long start = std::strtoull(line, &endPtr, 16);
        if (!endPtr || *endPtr != '-') continue;
        const unsigned long long end = std::strtoull(endPtr + 1, &endPtr, 16);
        if (!endPtr || *endPtr != ' ' || end <= start) continue;

        const char* perms = endPtr + 1;
        if (perms[0] != 'r' || perms[2] == 'x') continue; // Readable non-executable regions only

        const size_t regSize = static_cast<size_t>(end - start);
        if (regSize < kMinHeaderBytes || regSize > kMaxMetadataBytes) continue;

        const std::string_view sv(line);
        if (sv.find("global-metadata") != std::string_view::npos) {
            if (TryScanRegionForMetadata(static_cast<uintptr_t>(start), regSize, found)) {
                std::fclose(fp);
                return found;
            }
        } else if (sv.find("[anon") != std::string_view::npos || sv.find('/') == std::string_view::npos) {
            deferredAnon.push_back(MapRegion{static_cast<uintptr_t>(start), regSize});
        }
    }
    std::fclose(fp);

    for (const MapRegion& reg : deferredAnon) {
        if (TryScanRegionForMetadata(reg.start, reg.size, found)) {
            return found;
        }
    }

#elif SX_PLATFORM_IOS
    #if SX_META_HAS_MACH_VM
    mach_vm_address_t addr = 0;
    while (true) {
        mach_vm_size_t             regSize = 0;
        vm_region_basic_info_data_64_t info{};
        mach_msg_type_number_t     infoCount = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t                objName   = MACH_PORT_NULL;

        const kern_return_t kr = mach_vm_region(
            mach_task_self(), &addr, &regSize, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &infoCount, &objName);
        if (kr != KERN_SUCCESS) break;
        if (objName != MACH_PORT_NULL) {
            mach_port_deallocate(mach_task_self(), objName);
        }

        if ((info.protection & VM_PROT_READ) != 0 &&
            (info.protection & VM_PROT_EXECUTE) == 0 &&
            regSize >= kMinHeaderBytes &&
            regSize <= kMaxMetadataBytes) {
            if (TryScanRegionForMetadata(static_cast<uintptr_t>(addr), static_cast<size_t>(regSize), found)) {
                return found;
            }
        }

        if (regSize == 0u || addr > (std::numeric_limits<mach_vm_address_t>::max)() - regSize) break;
        addr += regSize;
    }
    #endif
#endif

    return found;
}

size_t GlobalMetadataView::StringLiteralCount() const noexcept {
    if (!Valid() || header_.stringLiteralSize <= 0) return 0u;
    return static_cast<size_t>(header_.stringLiteralSize) / sizeof(Il2CppStringLiteralEntry);
}

std::string GlobalMetadataView::GetStringLiteral(size_t index) const {
    if (!Valid() || index >= StringLiteralCount()) return {};

    const size_t entryOff = static_cast<size_t>(header_.stringLiteralOffset) +
                            index * sizeof(Il2CppStringLiteralEntry);
    if (entryOff + sizeof(Il2CppStringLiteralEntry) > size_) return {};

    Il2CppStringLiteralEntry entry{};
    if (!Platform::SafeMem::ReadNoFault(data_ + entryOff, entry)) return {};
    if (entry.dataIndex < 0 || entry.length == 0u) return {};

    const uint64_t dataStart = static_cast<uint64_t>(static_cast<uint32_t>(header_.stringLiteralDataOffset)) +
                               static_cast<uint64_t>(static_cast<uint32_t>(entry.dataIndex));
    const uint64_t dataEnd   = dataStart + static_cast<uint64_t>(entry.length);
    const uint64_t tableEnd  = static_cast<uint64_t>(static_cast<uint32_t>(header_.stringLiteralDataOffset)) +
                               static_cast<uint64_t>(static_cast<uint32_t>(header_.stringLiteralDataSize));

    if (dataEnd > tableEnd || dataEnd > static_cast<uint64_t>(size_) || entry.length > (16u << 20)) {
        return {};
    }

    std::string out(static_cast<size_t>(entry.length), '\0');
    if (!Platform::SafeMem::ReadNoFault(data_ + static_cast<size_t>(dataStart), out.data(), out.size())) {
        return {};
    }
    return out;
}

std::vector<size_t> GlobalMetadataView::FindStringLiteralIndices(std::string_view substr) const {
    std::vector<size_t> matches;
    if (!Valid() || substr.empty()) return matches;

    const size_t count = StringLiteralCount();
    if (count == 0u) return matches;

    // Batch-read descriptor table and string-literal data table for fast O(N) scanning
    const size_t tableOff = static_cast<size_t>(header_.stringLiteralOffset);
    const size_t dataOff  = static_cast<size_t>(header_.stringLiteralDataOffset);
    const size_t dataSize = static_cast<size_t>(header_.stringLiteralDataSize);
    if (dataOff + dataSize > size_ || dataSize == 0u) return matches;

    constexpr size_t         kEntryBatch = 512u;
    Il2CppStringLiteralEntry batch[kEntryBatch];
    std::string              scratch;

    size_t idx = 0u;
    while (idx < count) {
        const size_t n = (std::min)(kEntryBatch, count - idx);
        if (!Platform::SafeMem::ReadNoFault(
                data_ + tableOff + idx * sizeof(Il2CppStringLiteralEntry),
                batch,
                n * sizeof(Il2CppStringLiteralEntry))) {
            break;
        }
        for (size_t i = 0u; i < n; ++i) {
            const Il2CppStringLiteralEntry& e = batch[i];
            if (e.dataIndex < 0 || e.length < substr.size()) continue;
            const uint64_t relEnd = static_cast<uint64_t>(static_cast<uint32_t>(e.dataIndex)) +
                                    static_cast<uint64_t>(e.length);
            if (relEnd > static_cast<uint64_t>(dataSize) || e.length > (16u << 20)) continue;

            scratch.resize(static_cast<size_t>(e.length));
            if (!Platform::SafeMem::ReadNoFault(data_ + dataOff + static_cast<size_t>(e.dataIndex),
                                                scratch.data(),
                                                scratch.size())) {
                continue;
            }
            if (std::string_view(scratch).find(substr) != std::string_view::npos) {
                matches.push_back(idx + i);
            }
        }
        idx += n;
    }

    return matches;
}

std::string GlobalMetadataView::GetMetadataStringAtOffset(uint32_t offset) const {
    if (!Valid() || header_.stringOffset <= 0 || header_.stringSize <= 0) return {};
    if (offset >= static_cast<uint32_t>(header_.stringSize)) return {};

    const size_t absOff = static_cast<size_t>(header_.stringOffset) + static_cast<size_t>(offset);
    const size_t maxLen = (std::min<size_t>)(
        4096u,
        (std::min<size_t>)(static_cast<size_t>(header_.stringSize) - offset, size_ - absOff));
    if (maxLen == 0u) return {};

    std::string buf(maxLen, '\0');
    if (!Platform::SafeMem::ReadNoFault(data_ + absOff, buf.data(), maxLen)) {
        // Fallback byte-by-byte up to NUL if string sits near end of page
        std::string out;
        for (size_t i = 0u; i < maxLen; ++i) {
            char c = '\0';
            if (!Platform::SafeMem::ReadNoFault(data_ + absOff + i, c) || c == '\0') break;
            out.push_back(c);
        }
        return out;
    }

    const void* nul = std::memchr(buf.data(), '\0', maxLen);
    if (nul) {
        buf.resize(static_cast<size_t>(static_cast<const char*>(nul) - buf.data()));
    }
    return buf;
}

bool GlobalMetadataView::DumpToFile(std::string_view outputPath) const {
    if (!Valid() || outputPath.empty()) return false;

    const std::string pathStr(outputPath);
    std::FILE*        fp = OpenBinaryWrite(pathStr);
    if (!fp) return false;

    constexpr size_t     kChunk = 65536u;
    std::vector<uint8_t> buf(kChunk);
    size_t               written = 0u;
    bool                 ok      = true;

    while (written < size_) {
        const size_t n = (std::min)(kChunk, size_ - written);
        if (!Platform::SafeMem::ReadNoFault(data_ + written, buf.data(), n)) {
            ok = false;
            break;
        }
        if (std::fwrite(buf.data(), 1u, n, fp) != n) {
            ok = false;
            break;
        }
        written += n;
    }

    if (std::fclose(fp) != 0) {
        ok = false;
    }
    return ok;
}

} // namespace Sx::Binary

#else // !(defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS)

namespace Sx::Binary::Detail {
void DisabledBinaryGlobalMetadataAnchor() noexcept {}
} // namespace Sx::Binary::Detail

#endif
