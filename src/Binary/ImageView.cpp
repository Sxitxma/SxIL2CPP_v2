#include "../../include/SxIL2CPP/Binary/ImageView.hpp"

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/Binary/XRefEngine.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <elf.h>
    #include <link.h>
#elif SX_PLATFORM_IOS
    #include <mach-o/loader.h>
#endif

namespace Sx::Binary {

namespace {

constexpr BinaryArch HostBinaryArch() noexcept {
#if SX_ARCH_X64
    return BinaryArch::X64;
#elif SX_ARCH_X86
    return BinaryArch::X86;
#elif SX_ARCH_ARM64
    return BinaryArch::Arm64;
#elif SX_ARCH_ARM32
    return BinaryArch::Arm32;
#else
    return BinaryArch::Unknown;
#endif
}

bool SafeReadByteProbe(uintptr_t va) noexcept {
    if (va == 0u) return false;
    uint8_t probe = 0u;
    return Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), &probe, 1u);
}

constexpr bool IsValidSpan(uintptr_t base, size_t size) noexcept {
    return base != 0u && size > 0u && size <= (std::numeric_limits<uintptr_t>::max)() - base;
}

const SegmentView* FindExecSegmentForVa(const std::vector<SegmentView>& segments, uintptr_t va) noexcept {
    for (const SegmentView& sv : segments) {
        if (sv.executable && sv.Contains(va)) {
            return &sv;
        }
    }
    return nullptr;
}

[[maybe_unused]] void EmitClampedFunctionsFromStarts(const std::vector<uintptr_t>&   starts,
                                                     const std::vector<SegmentView>& segments,
                                                     uintptr_t                       fallbackEnd,
                                                     std::vector<FunctionRange>&     outFuncs) {
    outFuncs.reserve(outFuncs.size() + starts.size());
    for (size_t i = 0u; i < starts.size(); ++i) {
        const uintptr_t    s   = starts[i];
        const SegmentView* seg = FindExecSegmentForVa(segments, s);
        if (!seg && !segments.empty()) {
            continue;
        }
        const uintptr_t segEnd = seg ? seg->End() : fallbackEnd;
        uintptr_t       e      = (i + 1u < starts.size()) ? starts[i + 1u] : segEnd;
        if (e > segEnd) {
            e = segEnd;
        }
        if (e > s) {
            outFuncs.push_back(FunctionRange{s, e});
        }
    }
}

void SortAndNormalizeRanges(std::vector<FunctionRange>& ranges) {
    ranges.erase(
        std::remove_if(ranges.begin(), ranges.end(),
                       [](const FunctionRange& r) noexcept { return !r.Valid(); }),
        ranges.end());

    std::sort(ranges.begin(), ranges.end(),
              [](const FunctionRange& a, const FunctionRange& b) noexcept {
                  if (a.start != b.start) return a.start < b.start;
                  return a.end > b.end; // Prefer wider outer range on identical start
              });

    std::vector<FunctionRange> deduped;
    deduped.reserve(ranges.size());
    for (const FunctionRange& r : ranges) {
        if (!deduped.empty() && deduped.back().start == r.start) {
            continue;
        }
        deduped.push_back(r);
    }
    ranges = std::move(deduped);
}

#if SX_PLATFORM_WINDOWS

struct PeRuntimeFunctionX64 {
    uint32_t beginRva  = 0;
    uint32_t endRva    = 0;
    uint32_t unwindRva = 0;
};

struct PeRuntimeFunctionArm64 {
    uint32_t beginRva   = 0;
    uint32_t unwindData = 0;
};

void ParsePePdataX64(uintptr_t                   base,
                     uint32_t                    sizeOfImage,
                     uint32_t                    pdataRva,
                     uint32_t                    pdataSize,
                     std::vector<FunctionRange>& outFuncs) {
    if (pdataRva == 0u || pdataSize < sizeof(PeRuntimeFunctionX64)) return;
    if (pdataRva >= sizeOfImage) return;
    const uint32_t clampedSize = (std::min)(pdataSize, sizeOfImage - pdataRva);
    const size_t   totalCount  = clampedSize / sizeof(PeRuntimeFunctionX64);
    if (totalCount == 0u) return;

    constexpr size_t    kBatch = 256u;
    PeRuntimeFunctionX64 batch[kBatch];
    outFuncs.reserve(outFuncs.size() + totalCount);

    size_t idx = 0u;
    while (idx < totalCount) {
        const size_t n    = (std::min)(kBatch, totalCount - idx);
        const auto*  addr = reinterpret_cast<const void*>(
            base + static_cast<uintptr_t>(pdataRva) + idx * sizeof(PeRuntimeFunctionX64));
        if (!Platform::SafeMem::ReadNoFault(addr, batch, n * sizeof(PeRuntimeFunctionX64))) {
            break;
        }
        for (size_t i = 0u; i < n; ++i) {
            const uint32_t b = batch[i].beginRva;
            const uint32_t e = batch[i].endRva;
            if (b != 0u && e > b && e <= sizeOfImage) {
                outFuncs.push_back(FunctionRange{base + b, base + e});
            }
        }
        idx += n;
    }
}

void ParsePePdataArm64(uintptr_t                   base,
                       uint32_t                    sizeOfImage,
                       uint32_t                    pdataRva,
                       uint32_t                    pdataSize,
                       std::vector<FunctionRange>& outFuncs) {
    if (pdataRva == 0u || pdataSize < sizeof(PeRuntimeFunctionArm64)) return;
    if (pdataRva >= sizeOfImage) return;
    const uint32_t clampedSize = (std::min)(pdataSize, sizeOfImage - pdataRva);
    const size_t   totalCount  = clampedSize / sizeof(PeRuntimeFunctionArm64);
    if (totalCount == 0u) return;

    constexpr size_t      kBatch = 256u;
    PeRuntimeFunctionArm64 batch[kBatch];
    outFuncs.reserve(outFuncs.size() + totalCount);

    size_t idx = 0u;
    while (idx < totalCount) {
        const size_t n    = (std::min)(kBatch, totalCount - idx);
        const auto*  addr = reinterpret_cast<const void*>(
            base + static_cast<uintptr_t>(pdataRva) + idx * sizeof(PeRuntimeFunctionArm64));
        if (!Platform::SafeMem::ReadNoFault(addr, batch, n * sizeof(PeRuntimeFunctionArm64))) {
            break;
        }
        for (size_t i = 0u; i < n; ++i) {
            const uint32_t b    = batch[i].beginRva;
            const uint32_t data = batch[i].unwindData;
            if (b == 0u || b >= sizeOfImage) continue;

            uint32_t fnBytes = 0u;
            if ((data & 0x3u) != 0u) {
                // Packed unwind data: bits [12:2] = function length in 4-byte units
                fnBytes = ((data >> 2u) & 0x7FFu) * 4u;
            } else if (data != 0u && data + 4u <= sizeOfImage) {
                // Unpacked .xdata record: low 18 bits = function length in 4-byte units
                uint32_t xdataHdr = 0u;
                if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(base + data), xdataHdr)) {
                    fnBytes = (xdataHdr & 0x3FFFFu) * 4u;
                }
            }
            if (fnBytes > 0u && fnBytes <= sizeOfImage - b) {
                outFuncs.push_back(FunctionRange{base + b, base + b + fnBytes});
            }
        }
        idx += n;
    }
}

bool ParseWindowsPe(uintptr_t                   base,
                    size_t&                     outImageSize,
                    BinaryArch&                 outArch,
                    bool&                       outXom,
                    std::vector<SegmentView>&   outSegments,
                    std::vector<FunctionRange>& outFunctions) {
    IMAGE_DOS_HEADER dos{};
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), dos)) {
        return false;
    }
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 0x10000000L) {
        return false;
    }
    if (static_cast<uintptr_t>(dos.e_lfanew) > (std::numeric_limits<uintptr_t>::max)() - base - 256u) {
        return false;
    }

    const uintptr_t ntAddr = base + static_cast<uintptr_t>(dos.e_lfanew);
    uint32_t        peSig  = 0u;
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(ntAddr), peSig) ||
        peSig != IMAGE_NT_SIGNATURE) {
        return false;
    }

    IMAGE_FILE_HEADER fileHdr{};
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(ntAddr + sizeof(uint32_t)), fileHdr)) {
        return false;
    }

    switch (fileHdr.Machine) {
        case IMAGE_FILE_MACHINE_AMD64: outArch = BinaryArch::X64; break;
        case IMAGE_FILE_MACHINE_I386:  outArch = BinaryArch::X86; break;
#ifdef IMAGE_FILE_MACHINE_ARM64
        case IMAGE_FILE_MACHINE_ARM64: outArch = BinaryArch::Arm64; break;
#endif
        case IMAGE_FILE_MACHINE_ARM:
        case IMAGE_FILE_MACHINE_ARMNT: outArch = BinaryArch::Arm32; break;
        default:                       outArch = HostBinaryArch(); break;
    }

    const uintptr_t optAddr  = ntAddr + sizeof(uint32_t) + sizeof(IMAGE_FILE_HEADER);
    uint16_t        optMagic = 0u;
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), optMagic)) {
        return false;
    }

    uint32_t sizeOfImage = 0u;
    uint32_t excRva      = 0u;
    uint32_t excSize     = 0u;

    if (optMagic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        if (fileHdr.SizeOfOptionalHeader < offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory)) {
            return false;
        }
        IMAGE_OPTIONAL_HEADER64 opt64{};
        if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), opt64)) {
            return false;
        }
        sizeOfImage = opt64.SizeOfImage;
        const size_t minExcOpt =
            offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory) +
            (IMAGE_DIRECTORY_ENTRY_EXCEPTION + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
        if (fileHdr.SizeOfOptionalHeader >= minExcOpt &&
            opt64.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_EXCEPTION) {
            excRva  = opt64.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].VirtualAddress;
            excSize = opt64.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].Size;
        }
    } else if (optMagic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        if (fileHdr.SizeOfOptionalHeader < offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory)) {
            return false;
        }
        IMAGE_OPTIONAL_HEADER32 opt32{};
        if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(optAddr), opt32)) {
            return false;
        }
        sizeOfImage = opt32.SizeOfImage;
        const size_t minExcOpt =
            offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory) +
            (IMAGE_DIRECTORY_ENTRY_EXCEPTION + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
        if (fileHdr.SizeOfOptionalHeader >= minExcOpt &&
            opt32.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_EXCEPTION) {
            excRva  = opt32.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].VirtualAddress;
            excSize = opt32.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION].Size;
        }
    } else {
        return false;
    }

    if (sizeOfImage == 0u || static_cast<size_t>(sizeOfImage) > (std::numeric_limits<uintptr_t>::max)() - base) {
        return false;
    }
    outImageSize = static_cast<size_t>(sizeOfImage);

    const uint16_t  secCount     = (std::min<uint16_t>)(fileHdr.NumberOfSections, 256u);
    const uintptr_t secTableAddr = optAddr + static_cast<uintptr_t>(fileHdr.SizeOfOptionalHeader);

    uint32_t fallbackPdataRva  = 0u;
    uint32_t fallbackPdataSize = 0u;

    outSegments.reserve(secCount);
    for (uint16_t i = 0u; i < secCount; ++i) {
        IMAGE_SECTION_HEADER sec{};
        if (!Platform::SafeMem::ReadNoFault(
                reinterpret_cast<const void*>(secTableAddr + static_cast<uintptr_t>(i) * sizeof(IMAGE_SECTION_HEADER)),
                sec)) {
            break;
        }

        if (sec.VirtualAddress >= sizeOfImage) continue;

        uint32_t rawSize = sec.Misc.VirtualSize != 0u ? sec.Misc.VirtualSize : sec.SizeOfRawData;
        if (rawSize == 0u) continue;
        const uint32_t maxAvail = sizeOfImage - sec.VirtualAddress;
        if (rawSize > maxAvail) rawSize = maxAvail;

        char nameBuf[9]{};
        std::memcpy(nameBuf, sec.Name, 8u);
        nameBuf[8] = '\0';

        SegmentView sv{};
        sv.name       = nameBuf;
        sv.base       = base + static_cast<uintptr_t>(sec.VirtualAddress);
        sv.size       = static_cast<size_t>(rawSize);
        sv.readable   = (sec.Characteristics & IMAGE_SCN_MEM_READ) != 0u;
        sv.writable   = (sec.Characteristics & IMAGE_SCN_MEM_WRITE) != 0u;
        sv.executable = (sec.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0u;

        // XOM-safe readability validation via kernel non-signaling probe
        if (sv.readable || sv.executable) {
            if (!SafeReadByteProbe(sv.base)) {
                sv.readable = false;
                if (sv.executable) {
                    outXom = true;
                }
            }
        }

        if (sv.name == ".pdata" && fallbackPdataSize == 0u) {
            fallbackPdataRva  = sec.VirtualAddress;
            fallbackPdataSize = rawSize;
        }

        outSegments.push_back(std::move(sv));
    }

    if (excRva == 0u && fallbackPdataRva != 0u) {
        excRva  = fallbackPdataRva;
        excSize = fallbackPdataSize;
    }

    if (excRva != 0u && excSize != 0u) {
        if (outArch == BinaryArch::X64) {
            ParsePePdataX64(base, sizeOfImage, excRva, excSize, outFunctions);
        } else if (outArch == BinaryArch::Arm64) {
            ParsePePdataArm64(base, sizeOfImage, excRva, excSize, outFunctions);
        }
    }

    SortAndNormalizeRanges(outFunctions);
    return !outSegments.empty();
}

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

constexpr uint32_t kPtArmExidx = 0x70000001u;

// DWARF EH pointer encoding constants (LSB Core Spec)
constexpr uint8_t kDwEhPeOmit     = 0xFFu;
constexpr uint8_t kDwEhPeAbsPtr   = 0x00u;
constexpr uint8_t kDwEhPeUleb128  = 0x01u;
constexpr uint8_t kDwEhPeUdata2   = 0x02u;
constexpr uint8_t kDwEhPeUdata4   = 0x03u;
constexpr uint8_t kDwEhPeUdata8   = 0x04u;
constexpr uint8_t kDwEhPeSleb128  = 0x09u;
constexpr uint8_t kDwEhPeSdata2   = 0x0Au;
constexpr uint8_t kDwEhPeSdata4   = 0x0Bu;
constexpr uint8_t kDwEhPeSdata8   = 0x0Cu;
constexpr uint8_t kDwEhPePcrel    = 0x10u;
constexpr uint8_t kDwEhPeDatarel  = 0x30u;
constexpr uint8_t kDwEhPeIndirect = 0x80u;

bool ReadEncodedEhPtr(uintptr_t& cursor,
                      uint8_t    enc,
                      uintptr_t  dataRelBase,
                      uintptr_t& outVal) noexcept {
    if (enc == kDwEhPeOmit) {
        outVal = 0u;
        return true;
    }

    const uintptr_t fieldAddr = cursor;
    const uint8_t   fmt       = enc & 0x0Fu;
    const uint8_t   rel       = enc & 0x70u;

    int64_t  sval     = 0;
    uint64_t uval     = 0;
    bool     isSigned = false;

    switch (fmt) {
        case kDwEhPeAbsPtr: {
            uintptr_t v = 0u;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(uintptr_t);
            uval = static_cast<uint64_t>(v);
            break;
        }
        case kDwEhPeUdata2: {
            uint16_t v = 0u;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(uint16_t);
            uval = v;
            break;
        }
        case kDwEhPeUdata4: {
            uint32_t v = 0u;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(uint32_t);
            uval = v;
            break;
        }
        case kDwEhPeUdata8: {
            uint64_t v = 0u;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(uint64_t);
            uval = v;
            break;
        }
        case kDwEhPeSdata2: {
            int16_t v = 0;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(int16_t);
            sval     = v;
            isSigned = true;
            break;
        }
        case kDwEhPeSdata4: {
            int32_t v = 0;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(int32_t);
            sval     = v;
            isSigned = true;
            break;
        }
        case kDwEhPeSdata8: {
            int64_t v = 0;
            if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor), v)) return false;
            cursor += sizeof(int64_t);
            sval     = v;
            isSigned = true;
            break;
        }
        case kDwEhPeUleb128:
        case kDwEhPeSleb128: {
            uint64_t result = 0u;
            unsigned shift  = 0u;
            uint8_t  byte   = 0u;
            do {
                if (shift >= 64u ||
                    !Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cursor++), byte)) {
                    return false;
                }
                result |= static_cast<uint64_t>(byte & 0x7Fu) << shift;
                shift += 7u;
            } while ((byte & 0x80u) != 0u);
            if (fmt == kDwEhPeSleb128) {
                if (shift < 64u && (byte & 0x40u) != 0u) {
                    result |= (~uint64_t{0} << shift);
                }
                sval     = static_cast<int64_t>(result);
                isSigned = true;
            } else {
                uval = result;
            }
            break;
        }
        default:
            return false;
    }

    uint64_t baseAddr = 0u;
    if (rel == kDwEhPePcrel) {
        baseAddr = static_cast<uint64_t>(fieldAddr);
    } else if (rel == kDwEhPeDatarel) {
        baseAddr = static_cast<uint64_t>(dataRelBase);
    }

    uint64_t resolved = isSigned
                            ? static_cast<uint64_t>(static_cast<int64_t>(baseAddr) + sval)
                            : (baseAddr + uval);

    if ((enc & kDwEhPeIndirect) != 0u && resolved != 0u) {
        uintptr_t indir = 0u;
        if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(static_cast<uintptr_t>(resolved)), indir)) {
            return false;
        }
        resolved = static_cast<uint64_t>(indir);
    }

    outVal = static_cast<uintptr_t>(resolved);
    return true;
}

void ParseElfEhFrameHdr(uintptr_t                       hdrAddr,
                        const std::vector<SegmentView>& segments,
                        uintptr_t                       execEndFallback,
                        std::vector<FunctionRange>&     outFuncs) {
    struct EhFrameHdr {
        uint8_t version;
        uint8_t ehFramePtrEnc;
        uint8_t fdeCountEnc;
        uint8_t tableEnc;
    } hdr{};

    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(hdrAddr), hdr)) return;
    if (hdr.version != 1u || hdr.fdeCountEnc == kDwEhPeOmit || hdr.tableEnc == kDwEhPeOmit) return;

    uintptr_t cursor     = hdrAddr + sizeof(EhFrameHdr);
    uintptr_t ehFramePtr = 0u;
    uintptr_t fdeCount   = 0u;
    if (!ReadEncodedEhPtr(cursor, hdr.ehFramePtrEnc, hdrAddr, ehFramePtr)) return;
    if (!ReadEncodedEhPtr(cursor, hdr.fdeCountEnc, hdrAddr, fdeCount)) return;
    if (fdeCount == 0u || fdeCount > 2000000u) return;

    std::vector<uintptr_t> starts;
    starts.reserve(static_cast<size_t>(fdeCount));

    for (uintptr_t i = 0u; i < fdeCount; ++i) {
        uintptr_t initLoc = 0u;
        uintptr_t fdeAddr = 0u;
        if (!ReadEncodedEhPtr(cursor, hdr.tableEnc, hdrAddr, initLoc) ||
            !ReadEncodedEhPtr(cursor, hdr.tableEnc, hdrAddr, fdeAddr)) {
            break;
        }
        if (initLoc != 0u) {
            starts.push_back(initLoc);
        }
    }

    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    EmitClampedFunctionsFromStarts(starts, segments, execEndFallback, outFuncs);
}

void ParseArmExidx(uintptr_t                       exidxAddr,
                   size_t                          exidxSize,
                   const std::vector<SegmentView>& segments,
                   uintptr_t                       execEndFallback,
                   std::vector<FunctionRange>&     outFuncs) {
    struct ArmExidxEntry {
        uint32_t prel31Offset;
        uint32_t unwindWord;
    };
    const size_t count = exidxSize / sizeof(ArmExidxEntry);
    if (count == 0u || count > 2000000u) return;

    std::vector<uintptr_t> starts;
    starts.reserve(count);

    for (size_t i = 0u; i < count; ++i) {
        const uintptr_t entryVa = exidxAddr + i * sizeof(ArmExidxEntry);
        ArmExidxEntry   entry{};
        if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(entryVa), entry)) break;
        // Sign-extend 31-bit relative offset
        int32_t rel = static_cast<int32_t>(entry.prel31Offset & 0x7FFFFFFFu);
        if ((rel & 0x40000000) != 0) {
            rel |= static_cast<int32_t>(0x80000000u);
        }
        const uintptr_t fnVa = static_cast<uintptr_t>(
            static_cast<uint64_t>(entryVa) + static_cast<uint64_t>(static_cast<int64_t>(rel)));
        if (fnVa != 0u) {
            starts.push_back(Platform::StripThumbBit(fnVa));
        }
    }

    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    EmitClampedFunctionsFromStarts(starts, segments, execEndFallback, outFuncs);
}

struct ElfScanCtx {
    uintptr_t                   targetBase = 0u;
    bool                        matched    = false;
    size_t                      imageSize  = 0u;
    bool                        xom        = false;
    uintptr_t                   ehFrameVa  = 0u;
    uintptr_t                   exidxVa    = 0u;
    size_t                      exidxSize  = 0u;
    std::vector<SegmentView>*   segments   = nullptr;
};

int ElfPhdrInspectCallback(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    auto* ctx = static_cast<ElfScanCtx*>(data);
    if (!info || !info->dlpi_phdr || info->dlpi_phnum == 0u) return 0;

    const uintptr_t bias = static_cast<uintptr_t>(info->dlpi_addr);
    bool            baseMatches = (bias == ctx->targetBase);
    if (!baseMatches) {
        // Handle fixed-base ET_EXEC or prelinked ELF where targetBase == bias + min_PT_LOAD_vaddr.
        uintptr_t minLoadVa = (std::numeric_limits<uintptr_t>::max)();
        for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
            ElfW(Phdr) ph{};
            if (!Platform::SafeMem::ReadNoFault(info->dlpi_phdr + i, ph)) break;
            if (ph.p_type == PT_LOAD) {
                const uintptr_t alignedVaddr = static_cast<uintptr_t>(ph.p_vaddr) & ~uintptr_t{0xFFFu};
                if (alignedVaddr <= (std::numeric_limits<uintptr_t>::max)() - bias) {
                    const uintptr_t cand = bias + alignedVaddr;
                    if (cand < minLoadVa) minLoadVa = cand;
                }
            }
        }
        if (minLoadVa == ctx->targetBase) {
            baseMatches = true;
        }
    }
    if (!baseMatches) return 0;

    ctx->matched = true;
    uintptr_t minAddr = (std::numeric_limits<uintptr_t>::max)();
    uintptr_t maxAddr = 0u;

    size_t textCount = 0u;
    size_t roCount   = 0u;
    size_t rwCount   = 0u;

    for (ElfW(Half) i = 0; i < info->dlpi_phnum; ++i) {
        ElfW(Phdr) ph{};
        if (!Platform::SafeMem::ReadNoFault(info->dlpi_phdr + i, ph)) break;

        if (ph.p_type == PT_LOAD && ph.p_memsz > 0u) {
            const uint64_t vaddr64 = static_cast<uint64_t>(ph.p_vaddr);
            const uint64_t memsz64 = static_cast<uint64_t>(ph.p_memsz);
            if (vaddr64 > static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)() - bias)) continue;
            const uintptr_t segBase = bias + static_cast<uintptr_t>(vaddr64);
            if (memsz64 > static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)() - segBase)) continue;
            const size_t segSize = static_cast<size_t>(memsz64);
            if (!IsValidSpan(segBase, segSize)) continue;

            SegmentView sv{};
            sv.base       = segBase;
            sv.size       = segSize;
            sv.readable   = (ph.p_flags & PF_R) != 0u;
            sv.writable   = (ph.p_flags & PF_W) != 0u;
            sv.executable = (ph.p_flags & PF_X) != 0u;

            if (sv.executable) {
                sv.name = (textCount++ == 0u) ? ".text" : (".text." + std::to_string(textCount - 1u));
            } else if (sv.writable) {
                sv.name = (rwCount++ == 0u) ? ".data" : (".data." + std::to_string(rwCount - 1u));
            } else {
                sv.name = (roCount++ == 0u) ? ".rodata" : (".rodata." + std::to_string(roCount - 1u));
            }

            if (sv.readable || sv.executable) {
                if (!SafeReadByteProbe(sv.base)) {
                    sv.readable = false;
                    if (sv.executable) {
                        ctx->xom = true;
                    }
                }
            }

            if (segBase < minAddr) minAddr = segBase;
            if (sv.End() > maxAddr) maxAddr = sv.End();
            ctx->segments->push_back(std::move(sv));
        } else if (ph.p_type == PT_GNU_EH_FRAME && ph.p_memsz > 0u) {
            if (static_cast<uint64_t>(ph.p_vaddr) <=
                static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)() - bias)) {
                ctx->ehFrameVa = bias + static_cast<uintptr_t>(ph.p_vaddr);
            }
        } else if (ph.p_type == kPtArmExidx && ph.p_memsz > 0u) {
            if (static_cast<uint64_t>(ph.p_vaddr) <=
                static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)() - bias)) {
                ctx->exidxVa   = bias + static_cast<uintptr_t>(ph.p_vaddr);
                ctx->exidxSize = static_cast<size_t>(ph.p_memsz);
            }
        }
    }

    if (maxAddr > minAddr) {
        ctx->imageSize = static_cast<size_t>(maxAddr - minAddr);
    }
    return 1;
}

bool ParseLinuxElf(uintptr_t                   base,
                   size_t&                     outImageSize,
                   BinaryArch&                 outArch,
                   bool&                       outXom,
                   std::vector<SegmentView>&   outSegments,
                   std::vector<FunctionRange>& outFunctions) {
    outArch = HostBinaryArch();

    ElfW(Ehdr) ehdr{};
    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), ehdr) &&
        std::memcmp(ehdr.e_ident, ELFMAG, SELFMAG) == 0) {
        switch (ehdr.e_machine) {
            case EM_X86_64:  outArch = BinaryArch::X64; break;
            case EM_386:     outArch = BinaryArch::X86; break;
            case EM_AARCH64: outArch = BinaryArch::Arm64; break;
            case EM_ARM:     outArch = BinaryArch::Arm32; break;
            default:         break;
        }
    }

    ElfScanCtx ctx{};
    ctx.targetBase = base;
    ctx.segments   = &outSegments;
    dl_iterate_phdr(ElfPhdrInspectCallback, &ctx);

    if (!ctx.matched || outSegments.empty()) return false;
    outImageSize = ctx.imageSize;
    outXom       = ctx.xom;

    uintptr_t execEndFallback = (outImageSize <= (std::numeric_limits<uintptr_t>::max)() - base)
                                    ? (base + outImageSize)
                                    : (std::numeric_limits<uintptr_t>::max)();
    for (const SegmentView& sv : outSegments) {
        if (sv.executable && sv.End() > execEndFallback) {
            execEndFallback = sv.End();
        }
    }

    if (ctx.ehFrameVa != 0u) {
        ParseElfEhFrameHdr(ctx.ehFrameVa, outSegments, execEndFallback, outFunctions);
    } else if (ctx.exidxVa != 0u && ctx.exidxSize > 0u) {
        ParseArmExidx(ctx.exidxVa, ctx.exidxSize, outSegments, execEndFallback, outFunctions);
    }

    SortAndNormalizeRanges(outFunctions);
    return true;
}

#elif SX_PLATFORM_IOS

bool ParseIosMachO(uintptr_t                   base,
                   size_t&                     outImageSize,
                   BinaryArch&                 outArch,
                   bool&                       outXom,
                   std::vector<SegmentView>&   outSegments,
                   std::vector<FunctionRange>& outFunctions) {
    struct mach_header_64 hdr{};
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(base), hdr)) return false;
    if (hdr.magic != MH_MAGIC_64 || hdr.sizeofcmds == 0u || hdr.sizeofcmds > (16u << 20)) return false;

    if (hdr.cputype == CPU_TYPE_ARM64) {
        outArch = BinaryArch::Arm64;
    } else if (hdr.cputype == CPU_TYPE_X86_64) {
        outArch = BinaryArch::X64;
    } else {
        outArch = HostBinaryArch();
    }

    std::vector<uint8_t> cmdBuf(hdr.sizeofcmds);
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(base + sizeof(hdr)),
                                        cmdBuf.data(),
                                        cmdBuf.size())) {
        return false;
    }

    bool                       haveText      = false;
    bool                       haveLinkedit  = false;
    uintptr_t                  slide         = 0u;
    struct segment_command_64  linkeditSeg{};
    uint32_t                   fnStartsOff   = 0u;
    uint32_t                   fnStartsSize  = 0u;

    size_t off = 0u;
    for (uint32_t i = 0u; i < hdr.ncmds && off + sizeof(struct load_command) <= cmdBuf.size(); ++i) {
        struct load_command lc{};
        std::memcpy(&lc, cmdBuf.data() + off, sizeof(lc));
        if (lc.cmdsize < sizeof(lc) || lc.cmdsize > cmdBuf.size() - off) break;

        if (lc.cmd == LC_SEGMENT_64 && lc.cmdsize >= sizeof(struct segment_command_64)) {
            struct segment_command_64 seg{};
            std::memcpy(&seg, cmdBuf.data() + off, sizeof(seg));
            if (std::strncmp(seg.segname, "__TEXT", 16) == 0) {
                slide    = base - static_cast<uintptr_t>(seg.vmaddr);
                haveText = true;
            } else if (std::strncmp(seg.segname, "__LINKEDIT", 16) == 0) {
                linkeditSeg  = seg;
                haveLinkedit = true;
            }
        } else if (lc.cmd == LC_FUNCTION_STARTS && lc.cmdsize >= sizeof(struct linkedit_data_command)) {
            struct linkedit_data_command ldc{};
            std::memcpy(&ldc, cmdBuf.data() + off, sizeof(ldc));
            fnStartsOff  = ldc.dataoff;
            fnStartsSize = ldc.datasize;
        }
        off += lc.cmdsize;
    }

    if (!haveText) return false;

    uintptr_t maxEnd     = base;
    uintptr_t textSecEnd = base;

    off = 0u;
    for (uint32_t i = 0u; i < hdr.ncmds && off + sizeof(struct load_command) <= cmdBuf.size(); ++i) {
        struct load_command lc{};
        std::memcpy(&lc, cmdBuf.data() + off, sizeof(lc));
        if (lc.cmdsize < sizeof(lc) || lc.cmdsize > cmdBuf.size() - off) break;

        if (lc.cmd == LC_SEGMENT_64 && lc.cmdsize >= sizeof(struct segment_command_64)) {
            struct segment_command_64 seg{};
            std::memcpy(&seg, cmdBuf.data() + off, sizeof(seg));

            const bool segRead  = (seg.initprot & VM_PROT_READ) != 0;
            const bool segWrite = (seg.initprot & VM_PROT_WRITE) != 0;
            const bool segExec  = (seg.initprot & VM_PROT_EXECUTE) != 0;

            char segNameBuf[17]{};
            std::memcpy(segNameBuf, seg.segname, 16u);

            if (seg.nsects > 0u) {
                size_t secOff = off + sizeof(struct segment_command_64);
                const size_t cmdEnd = off + lc.cmdsize;
                for (uint32_t s = 0u; s < seg.nsects && sizeof(struct section_64) <= cmdEnd - secOff; ++s) {
                    struct section_64 sec{};
                    std::memcpy(&sec, cmdBuf.data() + secOff, sizeof(sec));
                    secOff += sizeof(struct section_64);
                    if (sec.size == 0u || sec.size > static_cast<uint64_t>((std::numeric_limits<size_t>::max)())) {
                        continue;
                    }

                    const uintptr_t secBase = static_cast<uintptr_t>(sec.addr) + slide;
                    const size_t    secSize = static_cast<size_t>(sec.size);
                    if (!IsValidSpan(secBase, secSize)) continue;

                    char secNameBuf[17]{};
                    std::memcpy(secNameBuf, sec.sectname, 16u);

                    SegmentView sv{};
                    sv.name       = std::string(segNameBuf) + "," + std::string(secNameBuf);
                    sv.base       = secBase;
                    sv.size       = secSize;
                    sv.readable   = segRead;
                    sv.writable   = segWrite;
                    sv.executable = segExec &&
                                    ((sec.flags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS)) != 0u ||
                                     std::strcmp(secNameBuf, "__text") == 0);

                    if (sv.readable || sv.executable) {
                        if (!SafeReadByteProbe(sv.base)) {
                            sv.readable = false;
                            if (sv.executable) outXom = true;
                        }
                    }

                    if (std::strcmp(segNameBuf, "__TEXT") == 0 && std::strcmp(secNameBuf, "__text") == 0) {
                        textSecEnd = sv.End();
                    }
                    if (sv.End() > maxEnd) maxEnd = sv.End();
                    outSegments.push_back(std::move(sv));
                }
            } else if (seg.vmsize > 0u &&
                       seg.vmsize <= static_cast<uint64_t>((std::numeric_limits<size_t>::max)()) &&
                       std::strcmp(segNameBuf, "__PAGEZERO") != 0) {
                const uintptr_t segBase = static_cast<uintptr_t>(seg.vmaddr) + slide;
                const size_t    segSize = static_cast<size_t>(seg.vmsize);
                if (IsValidSpan(segBase, segSize)) {
                    SegmentView sv{};
                    sv.name       = segNameBuf;
                    sv.base       = segBase;
                    sv.size       = segSize;
                    sv.readable   = segRead && SafeReadByteProbe(sv.base);
                    sv.writable   = segWrite;
                    sv.executable = segExec;
                    if (sv.executable && !sv.readable) outXom = true;
                    if (sv.End() > maxEnd) maxEnd = sv.End();
                    outSegments.push_back(std::move(sv));
                }
            }
        }
        off += lc.cmdsize;
    }

    outImageSize = (maxEnd > base) ? static_cast<size_t>(maxEnd - base) : 0u;

    if (haveLinkedit && fnStartsSize > 0u && fnStartsOff >= linkeditSeg.fileoff) {
        const uint64_t relOff        = fnStartsOff - linkeditSeg.fileoff;
        const uint64_t linkeditLimit = linkeditSeg.filesize > 0u ? linkeditSeg.filesize : linkeditSeg.vmsize;
        if (relOff <= linkeditLimit && fnStartsSize <= linkeditLimit - relOff && fnStartsSize <= (32u << 20)) {
            const uintptr_t linkeditVm = static_cast<uintptr_t>(linkeditSeg.vmaddr) + slide;
            if (relOff <= static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)() - linkeditVm)) {
                std::vector<uint8_t> fsData(fnStartsSize);
                if (Platform::SafeMem::ReadNoFault(
                        reinterpret_cast<const void*>(linkeditVm + static_cast<uintptr_t>(relOff)),
                        fsData.data(),
                        fsData.size())) {
                    std::vector<uintptr_t> starts;
                    uintptr_t              curVa = base;
                    size_t                 p     = 0u;
                    while (p < fsData.size()) {
                        uint64_t delta = 0u;
                        unsigned shift = 0u;
                        bool     ok    = false;
                        while (p < fsData.size()) {
                            const uint8_t b = fsData[p++];
                            if (shift >= 64u || (shift == 63u && (b & 0x7Eu) != 0u)) break;
                            delta |= static_cast<uint64_t>(b & 0x7Fu) << shift;
                            if ((b & 0x80u) == 0u) {
                                ok = true;
                                break;
                            }
                            shift += 7u;
                        }
                        if (!ok || delta == 0u) break;
                        if (delta > static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)() - curVa)) break;
                        curVa += static_cast<uintptr_t>(delta);
                        starts.push_back(curVa);
                    }

                    const uintptr_t endBound = (textSecEnd > base) ? textSecEnd : maxEnd;
                    std::sort(starts.begin(), starts.end());
                    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
                    EmitClampedFunctionsFromStarts(starts, outSegments, endBound, outFunctions);
                }
            }
        }
    }

    SortAndNormalizeRanges(outFunctions);
    return !outSegments.empty();
}

#endif

bool MatchesX86Thunk(const uint8_t* bytes, size_t len, bool is64) noexcept {
    if (!bytes || len < 2u) return false;
    size_t p = 0u;

    // Optional Intel CET endbr64 / endbr32 prefix (F3 0F 1E FA/FB)
    if (len >= 6u && bytes[0] == 0xF3u && bytes[1] == 0x0Fu && bytes[2] == 0x1Eu &&
        (bytes[3] == 0xFAu || bytes[3] == 0xFBu)) {
        p = 4u;
    }

    const size_t rem = len - p;
    if (rem < 2u) return false;

    const uint8_t b0 = bytes[p];
    const uint8_t b1 = bytes[p + 1u];

    // EB rel8 (short unconditional jump)
    if (b0 == 0xEBu) return true;
    // E9 rel32 (near unconditional jump)
    if (b0 == 0xE9u && rem >= 5u) return true;
    // FF 25 disp32 (indirect jump via IAT / GOT / RIP-relative)
    if (b0 == 0xFFu && b1 == 0x25u && rem >= 6u) return true;
    // 48 FF 25 disp32 (REX.W prefixed indirect jump)
    if (is64 && rem >= 7u && b0 == 0x48u && b1 == 0xFFu && bytes[p + 2u] == 0x25u) return true;

    // 48 B8 imm64; FF E0  (mov rax, imm64; jmp rax)
    if (is64 && rem >= 12u && (b0 == 0x48u || b0 == 0x49u) && (b1 >= 0xB8u && b1 <= 0xBFu)) {
        if (bytes[p + 10u] == 0xFFu && (bytes[p + 11u] & 0xF8u) == 0xE0u) return true;
        if (rem >= 13u && bytes[p + 10u] == 0x41u && bytes[p + 11u] == 0xFFu &&
            (bytes[p + 12u] & 0xF8u) == 0xE0u) {
            return true;
        }
    }

    // 32-bit x86: B8 imm32; FF E0 (mov eax, imm32; jmp eax)
    if (!is64 && rem >= 7u && (b0 >= 0xB8u && b0 <= 0xBFu) &&
        bytes[p + 5u] == 0xFFu && (bytes[p + 6u] & 0xF8u) == 0xE0u) {
        return true;
    }

    return false;
}

bool MatchesArm64Thunk(const uint8_t* bytes, size_t len) noexcept {
    if (!bytes || len < 4u) return false;
    size_t p = 0u;

    uint32_t i0 = 0u;
    std::memcpy(&i0, bytes + p, 4u);

    // Optional BTI landing pad (D50324xx)
    if ((i0 & 0xFFFFFF00u) == 0xD5032400u && len >= 8u) {
        p = 4u;
        std::memcpy(&i0, bytes + p, 4u);
    }

    // B imm26: 0001 01xx xxxx ...
    if ((i0 & 0xFC000000u) == 0x14000000u) return true;

    // LDR Xt, #lit; BR Xt (8 bytes + literal)
    if (len - p >= 8u && (i0 & 0xFF000000u) == 0x58000000u) {
        uint32_t i1 = 0u;
        std::memcpy(&i1, bytes + p + 4u, 4u);
        if ((i1 & 0xFFFFFC1Fu) == 0xD61F0000u) return true;
    }

    // ADRP Xn, #page; ADD/LDR Xn, ...; BR Xn (12-byte PLT/veneer thunk)
    if (len - p >= 12u && (i0 & 0x9F000000u) == 0x90000000u) {
        uint32_t i1 = 0u;
        uint32_t i2 = 0u;
        std::memcpy(&i1, bytes + p + 4u, 4u);
        std::memcpy(&i2, bytes + p + 8u, 4u);
        const bool isAddOrLdr = ((i1 & 0xFF800000u) == 0x91000000u) ||
                                ((i1 & 0xFFC00000u) == 0xF9400000u);
        const bool isBr       = ((i2 & 0xFFFFFC1Fu) == 0xD61F0000u);
        if (isAddOrLdr && isBr) return true;
    }

    return false;
}

bool MatchesArm32Thunk(const uint8_t* bytes, size_t len) noexcept {
    if (!bytes || len < 4u) return false;
    uint32_t i0 = 0u;
    std::memcpy(&i0, bytes, 4u);
    // Unconditional ARM B imm24: 1110 1010 ...
    if ((i0 & 0xFF000000u) == 0xEA000000u) return true;
    // LDR PC, [PC, #-4] (0xE51FF004)
    if (i0 == 0xE51FF004u) return true;
    return false;
}

} // namespace

// =============================================================================
// ImageView Implementation
// =============================================================================

ImageView ImageView::FromModule(Platform::ModuleHandle mod) {
    ImageView view{};
    if (!mod.Valid()) return view;

    const uintptr_t base = Platform::GetModuleBase(mod);
    if (base == 0u) return view;

    bool ok = false;
#if SX_PLATFORM_WINDOWS
    ok = ParseWindowsPe(base, view.imageSize_, view.arch_, view.xomProtected_,
                        view.segments_, view.discoveredFunctions_);
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    ok = ParseLinuxElf(base, view.imageSize_, view.arch_, view.xomProtected_,
                       view.segments_, view.discoveredFunctions_);
#elif SX_PLATFORM_IOS
    ok = ParseIosMachO(base, view.imageSize_, view.arch_, view.xomProtected_,
                       view.segments_, view.discoveredFunctions_);
#endif

    if (ok) {
        view.base_ = base;
    } else {
        view = ImageView{};
    }
    return view;
}

ImageView ImageView::FromSegments(uintptr_t                  base,
                                  std::vector<SegmentView>   segments,
                                  BinaryArch                 arch,
                                  std::vector<FunctionRange> functions) {
    ImageView view{};
    if (base == 0u || segments.empty()) return view;

    view.base_ = base;
    view.arch_ = (arch == BinaryArch::Unknown) ? HostBinaryArch() : arch;

    segments.erase(
        std::remove_if(segments.begin(), segments.end(),
                       [](const SegmentView& sv) noexcept { return !IsValidSpan(sv.base, sv.size); }),
        segments.end());
    if (segments.empty()) return ImageView{};

    uintptr_t maxEnd = base;
    for (const SegmentView& sv : segments) {
        if (sv.End() > maxEnd) maxEnd = sv.End();
        if (sv.executable && !sv.readable) {
            view.xomProtected_ = true;
        }
    }
    view.imageSize_           = (maxEnd > base) ? static_cast<size_t>(maxEnd - base) : 0u;
    view.segments_            = std::move(segments);
    view.discoveredFunctions_ = std::move(functions);
    SortAndNormalizeRanges(view.discoveredFunctions_);
    return view;
}

const SegmentView* ImageView::FindSegment(std::string_view name) const noexcept {
    for (const SegmentView& sv : segments_) {
        if (sv.name == name) return &sv;
    }
    // Convenience prefix match for Mach-O ("__TEXT" -> "__TEXT,__text")
    for (const SegmentView& sv : segments_) {
        if (sv.name.size() > name.size() &&
            sv.name.compare(0u, name.size(), name.data(), name.size()) == 0 &&
            sv.name[name.size()] == ',') {
            return &sv;
        }
    }
    return nullptr;
}

const SegmentView* ImageView::FindSegmentContaining(uintptr_t va) const noexcept {
    for (const SegmentView& sv : segments_) {
        if (sv.Contains(va)) return &sv;
    }
    return nullptr;
}

std::vector<SegmentView> ImageView::ExecutableSegments() const {
    std::vector<SegmentView> result;
    for (const SegmentView& sv : segments_) {
        if (sv.executable) result.push_back(sv);
    }
    return result;
}

std::vector<SegmentView> ImageView::ReadableDataSegments() const {
    std::vector<SegmentView> result;
    for (const SegmentView& sv : segments_) {
        if (sv.readable && !sv.executable) result.push_back(sv);
    }
    return result;
}

bool ImageView::Contains(uintptr_t va) const noexcept {
    return FindSegmentContaining(va) != nullptr;
}

bool ImageView::ReadBytes(uintptr_t va, void* out, size_t size) const noexcept {
    if (!Valid() || out == nullptr || size == 0u) return false;
    const SegmentView* seg = FindSegmentContaining(va);
    if (!seg || !seg->readable) return false;
    if (size > static_cast<size_t>(seg->End() - va)) return false;
    return Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), out, size);
}

// =============================================================================
// FunctionIndex Implementation
// =============================================================================

FunctionIndex FunctionIndex::Build(const ImageView& view, bool indexIl2CppMethods) {
    FunctionIndex idx{};
    if (!view.Valid()) return idx;

    idx.arch_   = (view.Arch() == BinaryArch::Unknown) ? HostBinaryArch() : view.Arch();
    idx.ranges_ = view.DiscoveredFunctions();
    SortAndNormalizeRanges(idx.ranges_);

    if (indexIl2CppMethods && Sx::IsInitialized()) {
        idx.IndexLoadedMethods();
    }

    // If platform metadata yielded no unwind ranges (e.g. Win32 PE without .pdata),
    // synthesize sorted non-overlapping ranges from indexed IL2CPP method start VAs.
    if (idx.ranges_.empty() && !idx.methods_.empty()) {
        std::vector<uintptr_t> starts;
        starts.reserve(idx.methods_.size());
        for (const MethodEntry& me : idx.methods_) {
            const SegmentView* seg = view.FindSegmentContaining(me.va);
            if (seg && seg->executable) {
                starts.push_back(me.va);
            }
        }
        std::sort(starts.begin(), starts.end());
        starts.erase(std::unique(starts.begin(), starts.end()), starts.end());

        idx.ranges_.reserve(starts.size());
        for (size_t i = 0u; i < starts.size(); ++i) {
            const uintptr_t    s   = starts[i];
            const SegmentView* seg = view.FindSegmentContaining(s);
            if (!seg) continue;
            uintptr_t e = seg->End();
            if (i + 1u < starts.size() && starts[i + 1u] <= seg->End()) {
                e = starts[i + 1u];
            } else if (e - s > 4096u) {
                e = s + 4096u;
            }
            if (e > s) {
                idx.ranges_.push_back(FunctionRange{s, e});
            }
        }
        SortAndNormalizeRanges(idx.ranges_);
    }

    return idx;
}

FunctionIndex FunctionIndex::FromRanges(std::vector<FunctionRange> ranges, BinaryArch arch) {
    FunctionIndex idx{};
    idx.arch_   = (arch == BinaryArch::Unknown) ? HostBinaryArch() : arch;
    idx.ranges_ = std::move(ranges);
    SortAndNormalizeRanges(idx.ranges_);
    return idx;
}

void FunctionIndex::IndexLoadedMethods() {
    if (!Sx::IsInitialized()) return;

    const std::vector<Sx::Image> images = Sx::Image::All();
    for (const Sx::Image& img : images) {
        const size_t clsCount = img.ClassCount();
        for (size_t ci = 0u; ci < clsCount; ++ci) {
            const Sx::Class cls = img.ClassAt(ci);
            if (!cls.Valid()) continue;

            const auto span = cls.MethodsSpan();
            for (const MethodInfo* mi : span) {
                if (!mi) continue;
                const uintptr_t va = Platform::StripThumbBit(Sx::Method(mi).VA());
                if (va != 0u) {
                    methods_.push_back(MethodEntry{va, mi});
                }
            }
        }
    }

    std::sort(methods_.begin(), methods_.end(),
              [](const MethodEntry& a, const MethodEntry& b) noexcept {
                  if (a.va != b.va) return a.va < b.va;
                  return reinterpret_cast<uintptr_t>(a.method) < reinterpret_cast<uintptr_t>(b.method);
              });
    methods_.erase(
        std::unique(methods_.begin(), methods_.end(),
                    [](const MethodEntry& a, const MethodEntry& b) noexcept {
                        return a.va == b.va;
                    }),
        methods_.end());
}

void FunctionIndex::AddMethodMapping(uintptr_t va, const MethodInfo* method) {
    if (va == 0u || method == nullptr) return;
    const uintptr_t cleanVa = Platform::StripThumbBit(SX_STRIP_PAC(va));
    const auto      it      = std::lower_bound(
        methods_.begin(), methods_.end(), cleanVa,
        [](const MethodEntry& e, uintptr_t key) noexcept { return e.va < key; });
    if (it != methods_.end() && it->va == cleanVa) {
        it->method = method;
    } else {
        methods_.insert(it, MethodEntry{cleanVa, method});
    }
}

void FunctionIndex::SetXRefEngine(const XRefEngine* xrefs) noexcept {
    xrefs_ = xrefs;
}

FunctionRange FunctionIndex::FindContaining(uintptr_t va) const noexcept {
    if (va == 0u || ranges_.empty()) return {};
    const uintptr_t cleanVa = Platform::StripThumbBit(SX_STRIP_PAC(va));

    // O(log N): first entry with start > cleanVa, then step back one slot.
    const auto it = std::upper_bound(
        ranges_.begin(), ranges_.end(), cleanVa,
        [](uintptr_t key, const FunctionRange& r) noexcept { return key < r.start; });
    if (it == ranges_.begin()) return {};

    const FunctionRange& cand = *(it - 1);
    return cand.Contains(cleanVa) ? cand : FunctionRange{};
}

Sx::Method FunctionIndex::FindMethodContaining(uintptr_t va) const noexcept {
    if (va == 0u || methods_.empty()) return {};
    const uintptr_t cleanVa = Platform::StripThumbBit(SX_STRIP_PAC(va));

    // 1. Direct exact VA lookup O(log M)
    auto it = std::lower_bound(
        methods_.begin(), methods_.end(), cleanVa,
        [](const MethodEntry& e, uintptr_t key) noexcept { return e.va < key; });
    if (it != methods_.end() && it->va == cleanVa) {
        return Sx::Method(it->method);
    }

    // 2. Nearest preceding method VA <= cleanVa bounded by containing FunctionRange
    const auto upperIt = std::upper_bound(
        methods_.begin(), methods_.end(), cleanVa,
        [](uintptr_t key, const MethodEntry& e) noexcept { return key < e.va; });
    if (upperIt == methods_.begin()) return {};

    const MethodEntry&  prev = *(upperIt - 1);
    const FunctionRange fn   = FindContaining(cleanVa);
    if (fn.Valid()) {
        if (prev.va >= fn.start && prev.va < fn.end) {
            return Sx::Method(prev.method);
        }
        return {};
    }

    if (ranges_.empty() && (cleanVa - prev.va) <= 4096u) {
        return Sx::Method(prev.method);
    }
    return {};
}

bool FunctionIndex::IsLikelyThunk(uintptr_t va) const noexcept {
    if (va == 0u) return false;
    const uintptr_t cleanVa = Platform::StripThumbBit(SX_STRIP_PAC(va));

    const FunctionRange fn = FindContaining(cleanVa);
    if (fn.Valid() && fn.Size() > 16u) {
        return false;
    }

    const size_t maxBytes = fn.Valid()
                                ? (std::min<size_t>)(16u, static_cast<size_t>(fn.end - cleanVa))
                                : 16u;
    uint8_t buf[16]{};
    size_t  readLen = maxBytes;
    bool    readOk  = Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cleanVa), buf, readLen);
    if (!readOk && readLen > 8u) {
        readLen = 8u;
        readOk  = Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cleanVa), buf, readLen);
    }
    if (!readOk && readLen > 4u) {
        readLen = 4u;
        readOk  = Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(cleanVa), buf, readLen);
    }
    if (!readOk) return false;

    const BinaryArch effArch = (arch_ == BinaryArch::Unknown) ? HostBinaryArch() : arch_;
    switch (effArch) {
        case BinaryArch::X64:   return MatchesX86Thunk(buf, readLen, true);
        case BinaryArch::X86:   return MatchesX86Thunk(buf, readLen, false);
        case BinaryArch::Arm64: return MatchesArm64Thunk(buf, readLen);
        case BinaryArch::Arm32: return MatchesArm32Thunk(buf, readLen);
        default:                return false;
    }
}

bool FunctionIndex::IsLikelyInlined(Sx::Method method, const XRefEngine* xrefs) const noexcept {
    if (!method.Valid()) return false;
    if (method.IsAbstract()) return false;

    const uintptr_t va = Platform::StripThumbBit(method.VA());
    if (va == 0u || method.MethodPointer() == nullptr) {
        return true;
    }

    const XRefEngine* engine = (xrefs != nullptr) ? xrefs : xrefs_;
    if (engine != nullptr && engine->Valid() && !method.IsVirtual()) {
        return engine->FindCallersOf(va).empty();
    }
    return false;
}

} // namespace Sx::Binary

#else // !(defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS)

namespace Sx::Binary::Detail {
void DisabledBinaryAnchor() noexcept {}
} // namespace Sx::Binary::Detail

#endif
