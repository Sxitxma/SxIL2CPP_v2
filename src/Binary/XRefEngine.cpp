#include "../../include/SxIL2CPP/Binary/XRefEngine.hpp"

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS

#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/Binary/GlobalMetadata.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Sx::Binary {

namespace {

constexpr int64_t SignExtend(uint64_t val, unsigned bits) noexcept {
    const uint64_t signBit = uint64_t{1} << (bits - 1u);
    const uint64_t mask    = (uint64_t{1} << bits) - 1u;
    val &= mask;
    return (val & signBit) ? static_cast<int64_t>(val | ~mask) : static_cast<int64_t>(val);
}

inline bool TryAddSignedOffset(uintptr_t base, int64_t delta, uintptr_t& out) noexcept {
    const uint64_t res64 = static_cast<uint64_t>(base) + static_cast<uint64_t>(delta);
    if (res64 == 0u || res64 > static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)())) {
        return false;
    }
    out = static_cast<uintptr_t>(res64);
    return true;
}

uintptr_t LookupFuncStart(const FunctionIndex* fnIdx, uintptr_t va) noexcept {
    if (!fnIdx) return 0u;
    const FunctionRange r = fnIdx->FindContaining(va);
    return r.Valid() ? r.start : 0u;
}

// =============================================================================
// Lightweight Zero-Capstone x86_64 / x86 Instruction & XRef Decoder (~200 LOC)
// =============================================================================

struct ModRmInfo {
    size_t  bytesConsumed = 0;
    uint8_t reg           = 0;
    bool    isRipRel      = false;
    bool    isAbsDisp32   = false;
    int32_t disp32        = 0;
};

bool DecodeModRm(const uint8_t* p,
                 size_t         avail,
                 bool           is64,
                 bool           addrOverride,
                 ModRmInfo&     out) noexcept {
    if (avail < 1u) return false;
    const uint8_t modrm = p[0];
    const uint8_t mod   = (modrm >> 6u) & 0x3u;
    const uint8_t reg   = (modrm >> 3u) & 0x7u;
    const uint8_t rm    = modrm & 0x7u;

    out = ModRmInfo{};
    out.reg = reg;
    size_t idx = 1u;

    if (mod == 3u) {
        out.bytesConsumed = 1u;
        return true;
    }

    // 16-bit addressing mode (rare in 32-bit, nonexistent in 64-bit)
    if (!is64 && addrOverride) {
        if (mod == 0u && rm == 6u) idx += 2u;
        else if (mod == 1u) idx += 1u;
        else if (mod == 2u) idx += 2u;
        if (idx > avail) return false;
        out.bytesConsumed = idx;
        return true;
    }

    uint8_t sibBase = rm;
    if (rm == 4u) {
        if (idx >= avail) return false;
        sibBase = p[idx++] & 0x7u;
    }

    if (mod == 0u) {
        if (rm == 5u) {
            if (idx + 4u > avail) return false;
            std::memcpy(&out.disp32, p + idx, 4u);
            idx += 4u;
            if (is64) out.isRipRel = true;
            else      out.isAbsDisp32 = true;
        } else if (rm == 4u && sibBase == 5u) {
            if (idx + 4u > avail) return false;
            std::memcpy(&out.disp32, p + idx, 4u);
            idx += 4u;
            if (!is64) out.isAbsDisp32 = true;
        }
    } else if (mod == 1u) {
        idx += 1u;
    } else if (mod == 2u) {
        idx += 4u;
    }

    if (idx > avail) return false;
    out.bytesConsumed = idx;
    return true;
}

size_t DecodeX86Region(const uint8_t*       buf,
                       size_t               len,
                       size_t               stopMargin,
                       uintptr_t            regionVa,
                       bool                 is64,
                       const ImageView&     view,
                       const FunctionIndex* fnIdx,
                       std::vector<XRef>&   outCode,
                       std::vector<XRef>&   outData) {
    const size_t decodeLimit = (len > stopMargin) ? (len - stopMargin) : 0u;
    size_t       off         = 0u;
    while (off < decodeLimit) {
        const size_t    insnStart = off;
        const uintptr_t insnVa    = regionVa + off;

        // 1. Parse legacy prefixes
        bool op66         = false;
        bool addrOverride = false;
        size_t pfxCount   = 0u;
        while (off < len && pfxCount < 4u) {
            const uint8_t b = buf[off];
            if (b == 0x66u) { op66 = true; ++off; ++pfxCount; }
            else if (b == 0x67u) { addrOverride = true; ++off; ++pfxCount; }
            else if (b == 0xF0u || b == 0xF2u || b == 0xF3u ||
                     b == 0x2Eu || b == 0x36u || b == 0x3Eu ||
                     b == 0x26u || b == 0x64u || b == 0x65u) {
                ++off;
                ++pfxCount;
            } else {
                break;
            }
        }
        if (off >= len) break;

        // 2. Parse optional REX prefix (x86_64 only)
        bool rexW = false;
        if (is64 && (buf[off] & 0xF0u) == 0x40u) {
            rexW = (buf[off] & 0x08u) != 0u;
            ++off;
            if (off >= len) break;
        }

        const uint8_t op = buf[off++];

        // 3. VEX2 (C5) / VEX3 (C4) prefixes (64-bit AVX/AVX2)
        if (is64 && (op == 0xC5u || op == 0xC4u)) {
            if (op == 0xC5u && off + 2u <= len) {
                off += 2u; // VEX2 byte + opcode
                ModRmInfo mr{};
                if (DecodeModRm(buf + off, len - off, true, addrOverride, mr)) {
                    off += mr.bytesConsumed;
                    continue;
                }
            } else if (op == 0xC4u && off + 3u <= len) {
                const uint8_t map = buf[off] & 0x1Fu;
                off += 3u; // VEX3[1..2] + opcode
                ModRmInfo mr{};
                if (DecodeModRm(buf + off, len - off, true, addrOverride, mr)) {
                    off += mr.bytesConsumed;
                    if (map == 3u && off < len) ++off; // 0F 3A map carries imm8
                    continue;
                }
            }
            off = insnStart + 1u;
            continue;
        }

        const size_t imm32Or16 = (op66 && !rexW) ? 2u : 4u;

        // 4. Direct CALL rel32 (E8) / JMP rel32 (E9)
        if (op == 0xE8u || op == 0xE9u) {
            if (off + 4u > len) break;
            int32_t rel = 0;
            std::memcpy(&rel, buf + off, 4u);
            off += 4u;

            const uintptr_t nextRip = regionVa + off;
            uintptr_t       target  = 0u;
            if (TryAddSignedOffset(nextRip, static_cast<int64_t>(rel), target) &&
                view.Contains(target)) {
                outCode.push_back(XRef{
                    insnVa,
                    LookupFuncStart(fnIdx, insnVa),
                    target,
                    (op == 0xE8u) ? XRefKind::Call : XRefKind::Jump,
                });
            }
            continue;
        }

        // 5. Two-byte opcode escape (0F ...)
        if (op == 0x0Fu) {
            if (off >= len) break;
            const uint8_t op2 = buf[off++];

            if (op2 == 0x38u || op2 == 0x3Au) {
                if (off >= len) break;
                ++off; // op3
                ModRmInfo mr{};
                if (!DecodeModRm(buf + off, len - off, is64, addrOverride, mr)) {
                    off = insnStart + 1u;
                    continue;
                }
                off += mr.bytesConsumed;
                if (op2 == 0x3Au) {
                    if (off >= len) break;
                    ++off; // imm8
                }
                continue;
            }

            // Long conditional jump Jcc rel32 (0F 80..8F)
            if (op2 >= 0x80u && op2 <= 0x8Fu) {
                if (off + imm32Or16 > len) break;
                off += imm32Or16;
                continue;
            }

            // No-ModRM 0F opcodes (SYSCALL, UD2, RDTSC, PUSH/POP FS/GS, BSWAP, CPUID, etc.)
            if (op2 == 0x05u || op2 == 0x07u || op2 == 0x08u || op2 == 0x09u || op2 == 0x0Bu ||
                (op2 >= 0x30u && op2 <= 0x35u) || op2 == 0x77u ||
                op2 == 0xA0u || op2 == 0xA1u || op2 == 0xA2u ||
                op2 == 0xA8u || op2 == 0xA9u || op2 == 0xAAu ||
                (op2 >= 0xC8u && op2 <= 0xCFu)) {
                continue;
            }

            ModRmInfo mr{};
            if (!DecodeModRm(buf + off, len - off, is64, addrOverride, mr)) {
                off = insnStart + 1u;
                continue;
            }
            off += mr.bytesConsumed;

            // 0F opcodes carrying trailing imm8
            if (op2 == 0x70u || op2 == 0x71u || op2 == 0x72u || op2 == 0x73u ||
                op2 == 0xA4u || op2 == 0xACu || op2 == 0xBAu || op2 == 0xC2u ||
                op2 == 0xC4u || op2 == 0xC5u || op2 == 0xC6u) {
                if (off >= len) break;
                ++off;
            }

            if (is64 && mr.isRipRel) {
                uintptr_t target = 0u;
                if (TryAddSignedOffset(regionVa + off, static_cast<int64_t>(mr.disp32), target) &&
                    view.Contains(target)) {
                    outData.push_back(XRef{insnVa, LookupFuncStart(fnIdx, insnVa), target, XRefKind::DataRef});
                }
            }
            continue;
        }

        // 6. Common 1-byte opcodes with ModRM (including 8D LEA, 8B/89 MOV, 00..3B ALU, FF, etc.)
        const bool hasModRm =
            (op <= 0x3Bu && (op & 0x07u) < 4u) ||
            op == 0x62u || op == 0x63u || op == 0x69u || op == 0x6Bu ||
            (op >= 0x80u && op <= 0x8Fu) ||
            op == 0xC0u || op == 0xC1u || op == 0xC6u || op == 0xC7u ||
            (op >= 0xD0u && op <= 0xD3u) ||
            (op >= 0xD8u && op <= 0xDFu) ||
            op == 0xF6u || op == 0xF7u || op == 0xFEu || op == 0xFFu;

        if (hasModRm) {
            ModRmInfo mr{};
            if (!DecodeModRm(buf + off, len - off, is64, addrOverride, mr)) {
                off = insnStart + 1u;
                continue;
            }
            off += mr.bytesConsumed;

            // Immediate bytes after ModRM
            size_t immBytes = 0u;
            if (op == 0x6Bu || op == 0x80u || op == 0x82u || op == 0x83u ||
                op == 0xC0u || op == 0xC1u || op == 0xC6u) {
                immBytes = 1u;
            } else if (op == 0x69u || op == 0x81u || op == 0xC7u) {
                immBytes = imm32Or16;
            } else if (op == 0xF6u && (mr.reg == 0u || mr.reg == 1u)) {
                immBytes = 1u;
            } else if (op == 0xF7u && (mr.reg == 0u || mr.reg == 1u)) {
                immBytes = imm32Or16;
            }
            if (off + immBytes > len) break;
            off += immBytes;

            if (is64 && mr.isRipRel) {
                const uintptr_t nextRip = regionVa + off;
                uintptr_t       target  = 0u;
                if (TryAddSignedOffset(nextRip, static_cast<int64_t>(mr.disp32), target) &&
                    view.Contains(target)) {
                    outData.push_back(XRef{insnVa, LookupFuncStart(fnIdx, insnVa), target, XRefKind::DataRef});
                }
            } else if (!is64 && mr.isAbsDisp32) {
                const uintptr_t target = static_cast<uintptr_t>(static_cast<uint32_t>(mr.disp32));
                if (const SegmentView* seg = view.FindSegmentContaining(target); seg && seg->readable) {
                    outData.push_back(XRef{insnVa, LookupFuncStart(fnIdx, insnVa), target, XRefKind::DataRef});
                }
            }
            continue;
        }

        // 7. MOV reg, imm32/imm64 (B8..BF) & PUSH imm32 (68)
        if (op >= 0xB8u && op <= 0xBFu) {
            const size_t immSz = rexW ? 8u : imm32Or16;
            if (off + immSz > len) break;
            if (!is64 && immSz == 4u) {
                uint32_t imm = 0u;
                std::memcpy(&imm, buf + off, 4u);
                const uintptr_t target = static_cast<uintptr_t>(imm);
                if (const SegmentView* seg = view.FindSegmentContaining(target);
                    seg && seg->readable && !seg->executable) {
                    outData.push_back(XRef{insnVa, LookupFuncStart(fnIdx, insnVa), target, XRefKind::DataRef});
                }
            }
            off += immSz;
            continue;
        }

        if (op == 0x68u) {
            if (off + imm32Or16 > len) break;
            if (!is64 && imm32Or16 == 4u) {
                uint32_t imm = 0u;
                std::memcpy(&imm, buf + off, 4u);
                const uintptr_t target = static_cast<uintptr_t>(imm);
                if (const SegmentView* seg = view.FindSegmentContaining(target);
                    seg && seg->readable && !seg->executable) {
                    outData.push_back(XRef{insnVa, LookupFuncStart(fnIdx, insnVa), target, XRefKind::DataRef});
                }
            }
            off += imm32Or16;
            continue;
        }

        // 8. Remaining 1-byte opcodes with fixed immediate sizes
        size_t trailImm = 0u;
        if ((op <= 0x3Cu && (op & 0x07u) == 4u) || op == 0x6Au ||
            (op >= 0x70u && op <= 0x7Fu) || op == 0xA8u ||
            (op >= 0xB0u && op <= 0xB7u) || op == 0xCDu ||
            op == 0xD4u || op == 0xD5u ||
            (op >= 0xE0u && op <= 0xE7u) || op == 0xEBu) {
            trailImm = 1u;
        } else if ((op <= 0x3Du && (op & 0x07u) == 5u) || op == 0xA9u) {
            trailImm = imm32Or16;
        } else if (op == 0xA0u || op == 0xA1u || op == 0xA2u || op == 0xA3u) {
            trailImm = is64 ? (addrOverride ? 4u : 8u) : (addrOverride ? 2u : 4u);
        } else if (op == 0xC2u || op == 0xCAu) {
            trailImm = 2u;
        } else if (op == 0xC8u) {
            trailImm = 3u;
        } else if (op == 0x9Au || op == 0xEAu) {
            trailImm = imm32Or16 + 2u;
        }
        if (off + trailImm > len) break;
        off += trailImm;
        // Single-byte opcodes (50..5F push/pop, 90 nop, C3 ret, CC int3, etc.): already consumed 1 byte.
    }
    return (off <= len) ? off : len;
}

// =============================================================================
// Lightweight Zero-Capstone ARM64 Decoder (BL, B, ADRP + ADD/LDR, ADR, LDR lit)
// =============================================================================

struct AdrpRegState {
    uint64_t page  = 0;
    uint32_t age   = 0;
    bool     valid = false;
};

void DecodeArm64Region(const uint8_t*                buf,
                       size_t                        len,
                       uintptr_t                     regionVa,
                       const ImageView&              view,
                       const FunctionIndex*          fnIdx,
                       std::array<AdrpRegState, 32>& regs,
                       uintptr_t&                    lastFuncStart,
                       std::vector<XRef>&            outCode,
                       std::vector<XRef>&            outData) {
    auto resetAll = [&]() noexcept {
        for (auto& r : regs) r.valid = false;
    };
    auto resetCallerSaved = [&]() noexcept {
        for (size_t i = 0u; i <= 18u; ++i) regs[i].valid = false;
    };

    const size_t alignedLen = len & ~size_t{3u};
    for (size_t off = 0u; off < alignedLen; off += 4u) {
        const uintptr_t insnVa   = regionVa + off;
        const uintptr_t fnStart  = LookupFuncStart(fnIdx, insnVa);
        if (fnStart != 0u && fnStart != lastFuncStart) {
            resetAll();
            lastFuncStart = fnStart;
        }

        for (auto& r : regs) {
            if (r.valid && ++r.age > 24u) {
                r.valid = false;
            }
        }

        uint32_t insn = 0u;
        std::memcpy(&insn, buf + off, sizeof(uint32_t));

        // 1. BL imm26 (1001 01xx ...)
        if ((insn & 0xFC000000u) == 0x94000000u) {
            const int64_t delta = SignExtend(insn & 0x03FFFFFFu, 26u) * 4;
            uintptr_t     target = 0u;
            if (TryAddSignedOffset(insnVa, delta, target) && view.Contains(target)) {
                outCode.push_back(XRef{insnVa, fnStart, target, XRefKind::Call});
            }
            resetCallerSaved();
            continue;
        }

        // 2. B imm26 (0001 01xx ...)
        if ((insn & 0xFC000000u) == 0x14000000u) {
            const int64_t delta  = SignExtend(insn & 0x03FFFFFFu, 26u) * 4;
            uintptr_t     target = 0u;
            if (TryAddSignedOffset(insnVa, delta, target) && view.Contains(target)) {
                outCode.push_back(XRef{insnVa, fnStart, target, XRefKind::Jump});
            }
            resetAll();
            continue;
        }

        // 3. RET / BR / BLR
        if ((insn & 0xFFFFFC1Fu) == 0xD65F0000u || (insn & 0xFFFFFC1Fu) == 0xD61F0000u) {
            resetAll();
            continue;
        }
        if ((insn & 0xFFFFFC1Fu) == 0xD63F0000u) {
            resetCallerSaved();
            continue;
        }

        // 4. ADRP Xd, #imm21 (1xx1 0000 ...)
        if ((insn & 0x9F000000u) == 0x90000000u) {
            const uint32_t rd    = insn & 0x1Fu;
            const uint64_t immlo = (insn >> 29u) & 0x3u;
            const uint64_t immhi = (insn >> 5u) & 0x7FFFFu;
            const uint64_t imm21 = (immhi << 2u) | immlo;
            const int64_t  delta = SignExtend(imm21, 21u) * 4096;
            const uint64_t pcPg  = static_cast<uint64_t>(insnVa) & ~uint64_t{0xFFFu};
            if (rd < 31u) {
                regs[rd].page  = pcPg + static_cast<uint64_t>(delta);
                regs[rd].age   = 0u;
                regs[rd].valid = true;
            }
            continue;
        }

        // 5. ADR Xd, #imm21 (0xx1 0000 ...)
        if ((insn & 0x9F000000u) == 0x10000000u) {
            const uint32_t rd    = insn & 0x1Fu;
            const uint64_t immlo = (insn >> 29u) & 0x3u;
            const uint64_t immhi = (insn >> 5u) & 0x7FFFFu;
            const int64_t  delta = SignExtend((immhi << 2u) | immlo, 21u);
            uintptr_t      target = 0u;
            if (TryAddSignedOffset(insnVa, delta, target) && view.Contains(target)) {
                outData.push_back(XRef{insnVa, fnStart, target, XRefKind::DataRef});
            }
            if (rd < 31u) regs[rd].valid = false;
            continue;
        }

        // 6. ADD (immediate, 64-bit) Xd, Xn, #imm12{, LSL #12} (1001 0001 ...)
        if ((insn & 0xFF800000u) == 0x91000000u) {
            const uint32_t rd    = insn & 0x1Fu;
            const uint32_t rn    = (insn >> 5u) & 0x1Fu;
            const uint64_t imm12 = (insn >> 10u) & 0xFFFu;
            const uint32_t sh    = (insn >> 22u) & 0x1u;
            if (rn < 31u && regs[rn].valid) {
                const uint64_t target64 = regs[rn].page + (sh ? (imm12 << 12u) : imm12);
                if (target64 <= static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)())) {
                    const uintptr_t target = static_cast<uintptr_t>(target64);
                    if (view.Contains(target)) {
                        outData.push_back(XRef{insnVa, fnStart, target, XRefKind::DataRef});
                    }
                }
            }
            if (rd < 31u) regs[rd].valid = false;
            continue;
        }

        // 7. LDR/STR (unsigned offset) paired with ADRP base register Rn (bit 26 V=0 GP vs V=1 SIMD/FP)
        const bool isGpUnsignedLoad  = (insn & 0x3FC00000u) == 0x39400000u; // LDRB/H/W/X
        const bool isGpUnsignedStore = (insn & 0x3FC00000u) == 0x39000000u; // STRB/H/W/X
        const bool isGpSignedLoadB   = (insn & 0xFF800000u) == 0x39800000u; // LDRSB
        const bool isGpSignedLoadH   = (insn & 0xFF800000u) == 0x79800000u; // LDRSH
        const bool isLdrswUnsigned   = (insn & 0xFFC00000u) == 0xB9800000u; // LDRSW
        const bool isFpUnsignedLdr   = (insn & 0x3FC00000u) == 0x3D400000u; // LDR B/H/S/D
        const bool isFpUnsignedStr   = (insn & 0x3FC00000u) == 0x3D000000u; // STR B/H/S/D
        const bool isFp128Ldr        = (insn & 0xFFC00000u) == 0x3DC00000u; // LDR Q
        const bool isFp128Str        = (insn & 0xFFC00000u) == 0x3D800000u; // STR Q

        if (isGpUnsignedLoad || isGpUnsignedStore || isGpSignedLoadB || isGpSignedLoadH ||
            isLdrswUnsigned || isFpUnsignedLdr || isFpUnsignedStr || isFp128Ldr || isFp128Str) {
            const uint32_t rt    = insn & 0x1Fu;
            const uint32_t rn    = (insn >> 5u) & 0x1Fu;
            const uint64_t imm12 = (insn >> 10u) & 0xFFFu;
            uint32_t       shift = (insn >> 30u) & 0x3u;
            if (isGpSignedLoadB) shift = 0u;
            else if (isGpSignedLoadH) shift = 1u;
            else if (isLdrswUnsigned) shift = 2u;
            else if (isFp128Ldr || isFp128Str) shift = 4u;

            if (rn < 31u && regs[rn].valid) {
                const uint64_t target64 = regs[rn].page + (imm12 << shift);
                if (target64 <= static_cast<uint64_t>((std::numeric_limits<uintptr_t>::max)())) {
                    const uintptr_t target = static_cast<uintptr_t>(target64);
                    if (view.Contains(target)) {
                        outData.push_back(XRef{insnVa, fnStart, target, XRefKind::DataRef});
                    }
                }
            }
            if ((isGpUnsignedLoad || isGpSignedLoadB || isGpSignedLoadH || isLdrswUnsigned) && rt < 31u) {
                regs[rt].valid = false;
            }
            continue;
        }

        // 8. LDR / LDRSW (literal) Wt/Xt, label (exclude PRFM literal 0xD8000000)
        if ((insn & 0xBF000000u) == 0x18000000u && (insn & 0xFF000000u) != 0xD8000000u) {
            const uint32_t rt     = insn & 0x1Fu;
            const int64_t  delta  = SignExtend((insn >> 5u) & 0x7FFFFu, 19u) * 4;
            uintptr_t      target = 0u;
            if (TryAddSignedOffset(insnVa, delta, target) && view.Contains(target)) {
                outData.push_back(XRef{insnVa, fnStart, target, XRefKind::DataRef});
            }
            if (rt < 31u) regs[rt].valid = false;
            continue;
        }

        // 9. Conservatively invalidate destination GP registers on data-processing and GP load opcodes
        const uint32_t op0 = (insn >> 25u) & 0xFu;
        if (op0 == 0x8u || op0 == 0x9u || op0 == 0x5u || op0 == 0xDu) {
            // Data processing immediate / register
            const uint32_t rd = insn & 0x1Fu;
            if (rd < 31u) regs[rd].valid = false;
        } else if ((op0 & 0x5u) == 0x4u && ((insn >> 26u) & 0x1u) == 0u) {
            // General-purpose Load/Store family (V == 0)
            if ((insn & 0x3A000000u) == 0x28000000u) {
                // LDP / LDPSW / LDNP (bit 22 L == 1) writes both Rt and Rt2
                if (((insn >> 22u) & 0x1u) != 0u) {
                    const uint32_t rt  = insn & 0x1Fu;
                    const uint32_t rt2 = (insn >> 10u) & 0x1Fu;
                    if (rt < 31u) regs[rt].valid = false;
                    if (rt2 < 31u) regs[rt2].valid = false;
                }
            } else if (((insn >> 22u) & 0x3u) != 0u) {
                // Non-store GP load (LDUR, reg-offset LDR, pre/post-index LDR, atomics/exclusives)
                const uint32_t rt = insn & 0x1Fu;
                if (rt < 31u) regs[rt].valid = false;
            }
        }
    }
}

void SortAndDeduplicateByTarget(std::vector<XRef>& v) {
    std::sort(v.begin(), v.end(), [](const XRef& a, const XRef& b) noexcept {
        if (a.targetVa != b.targetVa) return a.targetVa < b.targetVa;
        if (a.fromVa != b.fromVa) return a.fromVa < b.fromVa;
        return static_cast<uint8_t>(a.kind) < static_cast<uint8_t>(b.kind);
    });
    v.erase(std::unique(v.begin(), v.end()), v.end());
}

void SortAndDeduplicateBySource(std::vector<XRef>& v) {
    std::sort(v.begin(), v.end(), [](const XRef& a, const XRef& b) noexcept {
        if (a.fromVa != b.fromVa) return a.fromVa < b.fromVa;
        if (a.targetVa != b.targetVa) return a.targetVa < b.targetVa;
        return static_cast<uint8_t>(a.kind) < static_cast<uint8_t>(b.kind);
    });
    v.erase(std::unique(v.begin(), v.end()), v.end());
}

bool DecodeManagedStringUtf8NoFault(uintptr_t              il2cppStrPtr,
                                    size_t                 minUtf16Len,
                                    size_t                 maxUtf16Len,
                                    std::vector<char16_t>& u16Scratch,
                                    std::string&           utf8Out) {
    utf8Out.clear();
    if (il2cppStrPtr < 0x1000u || maxUtf16Len == 0u) return false;

    const RuntimeLayout& lay = Layout();
    int32_t              len = 0;
    if (!Platform::SafeMem::ReadNoFault(
            reinterpret_cast<const void*>(il2cppStrPtr + lay.stringLengthOffset), len)) {
        return false;
    }
    if (len <= 0 || len > 4096) return false;

    const size_t ulen = static_cast<size_t>(len);
    if (ulen < minUtf16Len || ulen > maxUtf16Len) return false;

    u16Scratch.resize(ulen);
    if (!Platform::SafeMem::ReadNoFault(
            reinterpret_cast<const void*>(il2cppStrPtr + lay.stringCharsOffset),
            u16Scratch.data(),
            u16Scratch.size() * sizeof(char16_t))) {
        return false;
    }

    utf8Out.reserve(ulen);
    for (size_t i = 0u; i < ulen; ++i) {
        uint32_t cp = static_cast<uint32_t>(u16Scratch[i]);
        if (cp >= 0xD800u && cp <= 0xDBFFu) {
            if ((i + 1u) < ulen && u16Scratch[i + 1u] >= 0xDC00u && u16Scratch[i + 1u] <= 0xDFFFu) {
                const uint32_t lo = static_cast<uint32_t>(u16Scratch[++i]);
                cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
            } else {
                cp = 0xFFFDu;
            }
        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }

        if (cp < 0x80u) {
            utf8Out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            utf8Out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
            utf8Out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            utf8Out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
            utf8Out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            utf8Out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            utf8Out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
            utf8Out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
            utf8Out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            utf8Out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return true;
}

} // namespace

// =============================================================================
// XRefEngine Implementation
// =============================================================================

XRefEngine XRefEngine::Build(const ImageView& view, const FunctionIndex* fnIdx) {
    XRefEngine eng{};
    if (!view.Valid()) return eng;

    eng.view_  = view;
    eng.fnIdx_ = fnIdx;
    eng.arch_  = view.Arch();

    std::vector<uint8_t> buf;
    constexpr size_t     kChunk    = 256u * 1024u;
    constexpr size_t     kPageSize = 4096u;
    constexpr size_t     kX86Guard = 15u; // Max x86/x64 instruction length

    for (const SegmentView& seg : view.Segments()) {
        if (!seg.executable || !seg.readable || seg.Empty()) continue;

        std::array<AdrpRegState, 32> armRegs{};
        uintptr_t                    lastFuncStart = 0u;

        auto resetArmState = [&]() noexcept {
            for (auto& r : armRegs) r.valid = false;
            lastFuncStart = 0u;
        };

        auto decodeContiguousSpan = [&](const uint8_t* spanBuf,
                                        size_t         spanLen,
                                        uintptr_t      spanVa,
                                        bool           isFinalSpan) -> size_t {
            if (eng.arch_ == BinaryArch::Arm64) {
                const size_t aligned = spanLen & ~size_t{3u};
                if (aligned > 0u) {
                    DecodeArm64Region(spanBuf, aligned, spanVa, view, fnIdx,
                                      armRegs, lastFuncStart,
                                      eng.codeByTarget_, eng.dataByTarget_);
                }
                return isFinalSpan ? spanLen : aligned;
            }
            if (eng.arch_ == BinaryArch::X64 || eng.arch_ == BinaryArch::X86) {
                const bool   is64   = (eng.arch_ == BinaryArch::X64);
                const size_t margin = (!isFinalSpan && spanLen > kX86Guard) ? kX86Guard : 0u;
                const size_t used   = DecodeX86Region(spanBuf, spanLen, margin, spanVa, is64, view, fnIdx,
                                                      eng.codeByTarget_, eng.dataByTarget_);
                return (used > 0u) ? used : spanLen;
            }
            return spanLen;
        };

        buf.resize(kChunk);
        size_t offset = 0u;
        while (offset < seg.size) {
            const size_t    toRead      = (std::min)(kChunk, seg.size - offset);
            const uintptr_t va          = seg.base + offset;
            const bool      atSegTail   = (offset + toRead >= seg.size);

            if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), buf.data(), toRead)) {
                const size_t consumed = decodeContiguousSpan(buf.data(), toRead, va, atSegTail);
                offset += (consumed > 0u) ? consumed : toRead;
            } else {
                // Page-by-page coalescing fallback so a single unmapped/guard page never
                // drops an entire 256 KiB chunk of code XRefs.
                size_t pageOff  = 0u;
                size_t runStart = 0u;
                size_t runLen   = 0u;
                while (pageOff < toRead) {
                    const size_t pageLen = (std::min)(kPageSize, toRead - pageOff);
                    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va + pageOff),
                                                       buf.data() + runLen,
                                                       pageLen)) {
                        if (runLen == 0u) runStart = pageOff;
                        runLen += pageLen;
                    } else {
                        if (runLen > 0u) {
                            (void)decodeContiguousSpan(buf.data(), runLen, va + runStart, true);
                            runLen = 0u;
                        }
                        resetArmState();
                    }
                    pageOff += pageLen;
                }
                if (runLen > 0u) {
                    const bool runReachesSegEnd = atSegTail && (runStart + runLen == toRead);
                    const size_t consumed =
                        decodeContiguousSpan(buf.data(), runLen, va + runStart, runReachesSegEnd);
                    if (!runReachesSegEnd && (runStart + consumed < toRead)) {
                        offset += runStart + consumed;
                        continue;
                    }
                }
                offset += toRead;
            }
        }
    }

    SortAndDeduplicateByTarget(eng.codeByTarget_);
    SortAndDeduplicateByTarget(eng.dataByTarget_);
    eng.codeBySource_ = eng.codeByTarget_;
    SortAndDeduplicateBySource(eng.codeBySource_);
    eng.built_ = true;
    return eng;
}

std::vector<XRef> XRefEngine::FindCallersOf(uintptr_t targetVa) const {
    std::vector<XRef> out;
    if (!built_ || targetVa == 0u) return out;
    const uintptr_t cleanTarget = Platform::StripThumbBit(SX_STRIP_PAC(targetVa));

    auto it = std::lower_bound(
        codeByTarget_.begin(), codeByTarget_.end(), cleanTarget,
        [](const XRef& x, uintptr_t key) noexcept { return x.targetVa < key; });
    while (it != codeByTarget_.end() && it->targetVa == cleanTarget) {
        out.push_back(*it);
        ++it;
    }
    return out;
}

std::vector<uintptr_t> XRefEngine::FindCalleesOf(FunctionRange range) const {
    std::vector<uintptr_t> out;
    if (!built_ || !range.Valid()) return out;

    auto it = std::lower_bound(
        codeBySource_.begin(), codeBySource_.end(), range.start,
        [](const XRef& x, uintptr_t key) noexcept { return x.fromVa < key; });
    while (it != codeBySource_.end() && it->fromVa < range.end) {
        // Exclude intra-range local basic-block branches while keeping direct calls and external tail-jumps.
        if (it->kind == XRefKind::Call || !range.Contains(it->targetVa)) {
            out.push_back(it->targetVa);
        }
        ++it;
    }

    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<XRef> XRefEngine::FindDataRefsTo(uintptr_t dataVa) const {
    std::vector<XRef> out;
    if (!built_ || dataVa == 0u) return out;

    auto it = std::lower_bound(
        dataByTarget_.begin(), dataByTarget_.end(), dataVa,
        [](const XRef& x, uintptr_t key) noexcept { return x.targetVa < key; });
    while (it != dataByTarget_.end() && it->targetVa == dataVa) {
        out.push_back(*it);
        ++it;
    }
    return out;
}

std::vector<XRef> XRefEngine::FindDataRefsInRange(uintptr_t startVa, uintptr_t endVa) const {
    std::vector<XRef> out;
    if (!built_ || endVa <= startVa) return out;

    auto it = std::lower_bound(
        dataByTarget_.begin(), dataByTarget_.end(), startVa,
        [](const XRef& x, uintptr_t key) noexcept { return x.targetVa < key; });
    while (it != dataByTarget_.end() && it->targetVa < endVa) {
        out.push_back(*it);
        ++it;
    }
    return out;
}

std::vector<uintptr_t> XRefEngine::FindStringAddresses(std::string_view utf8) const {
    std::vector<uintptr_t> addrs;
    if (!built_ || utf8.empty()) return addrs;

    constexpr size_t     kChunk   = 256u * 1024u;
    const size_t         overlap  = (utf8.size() > 1u) ? (utf8.size() - 1u) : 0u;
    std::vector<uint8_t> buf;

    for (const SegmentView& seg : view_.Segments()) {
        if (!seg.readable || seg.executable || seg.size < utf8.size()) continue;

        size_t offset = 0u;
        while (offset < seg.size) {
            const size_t    toRead = (std::min)(kChunk, seg.size - offset);
            const uintptr_t va     = seg.base + offset;
            buf.resize(toRead);

            if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), buf.data(), toRead)) {
                const std::string_view sv(reinterpret_cast<const char*>(buf.data()), toRead);
                size_t                 pos = sv.find(utf8);
                while (pos != std::string_view::npos) {
                    addrs.push_back(va + pos);

                    // Also record enclosing C-string start if utf8 is a substring inside a printable string
                    size_t strStart = pos;
                    size_t back     = 0u;
                    while (strStart > 0u && back < 256u) {
                        const uint8_t prev = buf[strStart - 1u];
                        if (prev == 0u || prev < 0x20u || prev > 0x7Eu) break;
                        --strStart;
                        ++back;
                    }
                    if (strStart != pos) {
                        addrs.push_back(va + strStart);
                    }

                    pos = sv.find(utf8, pos + 1u);
                }
            }

            if (offset + toRead >= seg.size) break;
            offset += (toRead > overlap) ? (toRead - overlap) : toRead;
        }
    }

    std::sort(addrs.begin(), addrs.end());
    addrs.erase(std::unique(addrs.begin(), addrs.end()), addrs.end());
    return addrs;
}

std::vector<XRef> XRefEngine::FindXRefsToString(std::string_view          utf8,
                                                const GlobalMetadataView* meta) const {
    std::vector<XRef> refs;
    if (!built_ || utf8.empty()) return refs;

    // 1. Native C-string occurrences in .rdata / .rodata / __cstring
    const std::vector<uintptr_t> strAddrs = FindStringAddresses(utf8);
    for (uintptr_t strVa : strAddrs) {
        const std::vector<XRef> hits = FindDataRefsTo(strVa);
        refs.insert(refs.end(), hits.begin(), hits.end());
    }

    // 2. Live GlobalMetadataView string literals (both direct metadata refs and live Il2CppString* slots)
    if (meta != nullptr && meta->Valid()) {
        const std::vector<size_t> indices = meta->FindStringLiteralIndices(utf8);
        if (!indices.empty()) {
            std::unordered_set<std::string> matchedLiterals;
            matchedLiterals.reserve(indices.size() * 2u);
            size_t minUtf16Len = (std::numeric_limits<size_t>::max)();
            size_t maxUtf16Len = 0u;
            for (size_t idx : indices) {
                std::string lit = meta->GetStringLiteral(idx);
                if (!lit.empty()) {
                    const size_t minU16 = (lit.size() + 3u) / 4u;
                    const size_t maxU16 = lit.size();
                    if (minU16 < minUtf16Len) minUtf16Len = minU16;
                    if (maxU16 > maxUtf16Len) maxUtf16Len = maxU16;
                    matchedLiterals.insert(std::move(lit));
                }
            }

            // 2a. Check writable data-segment Il2CppString* slots in O(1) via hash lookup,
            //     decoding each unique pointer at most once with reused scratch buffers.
            if (!matchedLiterals.empty() && !dataByTarget_.empty()) {
                std::unordered_set<uintptr_t> matchedPtrs;
                std::unordered_set<uintptr_t> rejectedPtrs;
                std::vector<char16_t>         u16Scratch;
                std::string                   decodedUtf8;

                uintptr_t lastTarget = 0u;
                for (const XRef& dr : dataByTarget_) {
                    if (dr.targetVa == lastTarget) continue;
                    lastTarget = dr.targetVa;

                    const SegmentView* seg = view_.FindSegmentContaining(dr.targetVa);
                    if (!seg || !seg->readable || !seg->writable || seg->executable) continue;

                    uintptr_t ptrVal = 0u;
                    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(dr.targetVa), ptrVal)) {
                        continue;
                    }
                    if (ptrVal < 0x1000u || rejectedPtrs.find(ptrVal) != rejectedPtrs.end()) {
                        continue;
                    }

                    bool isMatch = (matchedPtrs.find(ptrVal) != matchedPtrs.end());
                    if (!isMatch) {
                        if (DecodeManagedStringUtf8NoFault(ptrVal, minUtf16Len, maxUtf16Len,
                                                           u16Scratch, decodedUtf8) &&
                            matchedLiterals.find(decodedUtf8) != matchedLiterals.end()) {
                            matchedPtrs.insert(ptrVal);
                            isMatch = true;
                        } else {
                            rejectedPtrs.insert(ptrVal);
                        }
                    }

                    if (isMatch) {
                        const std::vector<XRef> hits = FindDataRefsTo(dr.targetVa);
                        refs.insert(refs.end(), hits.begin(), hits.end());
                    }
                }
            }

            // 2b. Check direct DataRefs pointing into the metadata buffer's string-literal data entries
            const uintptr_t metaBase = meta->BaseAddress();
            const auto&     hdr      = meta->Header();
            if (metaBase != 0u && hdr.stringLiteralOffset > 0 && hdr.stringLiteralDataOffset > 0) {
                const uintptr_t tableBase = metaBase + static_cast<uintptr_t>(hdr.stringLiteralOffset);
                const uintptr_t dataBase  = metaBase + static_cast<uintptr_t>(hdr.stringLiteralDataOffset);
                for (size_t idx : indices) {
                    const uintptr_t entryVa = tableBase + idx * 8u;
                    const auto      eHits   = FindDataRefsTo(entryVa);
                    refs.insert(refs.end(), eHits.begin(), eHits.end());

                    struct LitEntry {
                        uint32_t len;
                        int32_t  dataIdx;
                    } entry{};
                    if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(entryVa), entry) &&
                        entry.dataIdx >= 0) {
                        const uintptr_t litVa = dataBase + static_cast<uintptr_t>(entry.dataIdx);
                        const auto      dHits = FindDataRefsTo(litVa);
                        refs.insert(refs.end(), dHits.begin(), dHits.end());
                    }
                }
            }
        }
    }

    SortAndDeduplicateBySource(refs);
    return refs;
}

std::vector<Sx::Method> XRefEngine::FindMethodsReferencingString(
    std::string_view          utf8,
    const GlobalMetadataView* meta) const {
    std::vector<Sx::Method> methods;
    if (!built_ || !fnIdx_ || utf8.empty()) return methods;

    const std::vector<XRef> refs = FindXRefsToString(utf8, meta);
    std::unordered_set<const MethodInfo*> seen;

    for (const XRef& r : refs) {
        const uintptr_t lookupVa = (r.fromFuncVa != 0u) ? r.fromFuncVa : r.fromVa;
        Sx::Method      m        = fnIdx_->FindMethodContaining(lookupVa);
        if (!m.Valid() && r.fromFuncVa != 0u && r.fromVa != r.fromFuncVa) {
            m = fnIdx_->FindMethodContaining(r.fromVa);
        }
        if (m.Valid() && seen.insert(m.Raw()).second) {
            methods.push_back(m);
        }
    }
    return methods;
}

} // namespace Sx::Binary

#else // !(defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS)

namespace Sx::Binary::Detail {
void DisabledBinaryXRefAnchor() noexcept {}
} // namespace Sx::Binary::Detail

#endif
