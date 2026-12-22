#include "../../include/SxIL2CPP/Binary/Pattern.hpp"

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS

#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

#if SX_ARCH_X64 || (SX_ARCH_X86 && (defined(__SSE2__) || (defined(_MSC_VER) && defined(_M_IX86_FP) && _M_IX86_FP >= 2)))
    #include <emmintrin.h>
    #if defined(_MSC_VER)
        #include <intrin.h>
    #endif
    #define SX_PATTERN_USE_SSE2 1
    #define SX_PATTERN_USE_NEON 0
#elif SX_ARCH_ARM64
    #include <arm_neon.h>
    #define SX_PATTERN_USE_SSE2 0
    #define SX_PATTERN_USE_NEON 1
#else
    #define SX_PATTERN_USE_SSE2 0
    #define SX_PATTERN_USE_NEON 0
#endif

namespace Sx::Binary {

namespace {

int HexDigitValue(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool ParseHexUint32(std::string_view sv, uint32_t& out) noexcept {
    if (sv.size() > 2u && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X')) {
        sv.remove_prefix(2u);
    }
    if (sv.empty() || sv.size() > 8u) return false;
    uint32_t acc = 0u;
    for (char c : sv) {
        const int d = HexDigitValue(c);
        if (d < 0) return false;
        acc = (acc << 4u) | static_cast<uint32_t>(d);
    }
    out = acc;
    return true;
}

inline uint32_t CountTrailingZeros32(uint32_t mask) noexcept {
#if defined(_MSC_VER)
    unsigned long idx = 0u;
    _BitScanForward(&idx, mask);
    return static_cast<uint32_t>(idx);
#else
    return static_cast<uint32_t>(__builtin_ctz(mask));
#endif
}

inline bool MatchBytePatternAt(const uint8_t* data, size_t offset, const BytePattern& pat) noexcept {
    const size_t   len   = pat.bytes.size();
    const uint8_t* bytes = pat.bytes.data();
    const uint8_t* mask  = pat.mask.data();
    for (size_t j = 0u; j < len; ++j) {
        if (mask[j] != 0u && data[offset + j] != bytes[j]) {
            return false;
        }
    }
    return true;
}

inline bool MatchArm64PatternAt(const uint8_t* data, size_t offset, const Arm64Pattern& pat) noexcept {
    const size_t count = pat.rules.size();
    for (size_t j = 0u; j < count; ++j) {
        const Arm64InsnRule& r = pat.rules[j];
        if (r.mask == 0u) continue;
        uint32_t insn = 0u;
        std::memcpy(&insn, data + offset + j * sizeof(uint32_t), sizeof(uint32_t));
        if ((insn & r.mask) != r.value) {
            return false;
        }
    }
    return true;
}

void ScanByteBufferImpl(const uint8_t*       data,
                        size_t               size,
                        const BytePattern&   pat,
                        bool                 stopAfterFirst,
                        std::vector<size_t>& outOffsets) {
    if (!data || !pat.Valid() || size < pat.Size()) return;

    const size_t patLen   = pat.Size();
    const size_t lastPos  = size - patLen;

    if (!pat.hasAnchor) {
        for (size_t pos = 0u; pos <= lastPos; ++pos) {
            outOffsets.push_back(pos);
            if (stopAfterFirst) return;
        }
        return;
    }

    const size_t  anchorIdx  = pat.anchorIndex;
    const uint8_t anchorByte = pat.bytes[anchorIdx];
    size_t        pos        = 0u;

#if SX_PATTERN_USE_SSE2
    const __m128i anchorVec = _mm_set1_epi8(static_cast<char>(anchorByte));
    while (pos + 16u <= lastPos + 1u) {
        const __m128i chunk = _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + pos + anchorIdx));
        uint32_t      bits  = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(chunk, anchorVec)));
        while (bits != 0u) {
            const uint32_t bit = CountTrailingZeros32(bits);
            bits &= (bits - 1u);
            const size_t cand = pos + static_cast<size_t>(bit);
            if (MatchBytePatternAt(data, cand, pat)) {
                outOffsets.push_back(cand);
                if (stopAfterFirst) return;
            }
        }
        pos += 16u;
    }
#elif SX_PATTERN_USE_NEON
    const uint8x16_t anchorVec = vdupq_n_u8(anchorByte);
    while (pos + 16u <= lastPos + 1u) {
        const uint8x16_t chunk = vld1q_u8(data + pos + anchorIdx);
        const uint8x16_t cmp   = vceqq_u8(chunk, anchorVec);
        const uint64x2_t cmp64 = vreinterpretq_u64_u8(cmp);
        const uint64_t   lo    = vgetq_lane_u64(cmp64, 0);
        const uint64_t   hi    = vgetq_lane_u64(cmp64, 1);
        if ((lo | hi) != 0u) {
            alignas(16) uint8_t lanes[16];
            vst1q_u8(lanes, cmp);
            for (size_t lane = 0u; lane < 16u; ++lane) {
                if (lanes[lane] != 0u) {
                    const size_t cand = pos + lane;
                    if (MatchBytePatternAt(data, cand, pat)) {
                        outOffsets.push_back(cand);
                        if (stopAfterFirst) return;
                    }
                }
            }
        }
        pos += 16u;
    }
#endif

    // Tail (and portable fallback via memchr)
    while (pos <= lastPos) {
        const size_t rem = (lastPos - pos) + 1u;
        const void*  hit = std::memchr(data + pos + anchorIdx, static_cast<int>(anchorByte), rem);
        if (!hit) break;
        const size_t cand = static_cast<size_t>(static_cast<const uint8_t*>(hit) - (data + anchorIdx));
        if (MatchBytePatternAt(data, cand, pat)) {
            outOffsets.push_back(cand);
            if (stopAfterFirst) return;
        }
        pos = cand + 1u;
    }
}

void ReadSegmentSafeChunked(const SegmentView&     seg,
                            size_t                 overlapBytes,
                            size_t                 alignment,
                            std::vector<uint8_t>&  scratch,
                            void (*onChunk)(const uint8_t* buf, size_t len, uintptr_t chunkVa, void* ud),
                            void*                  ud) {
    if (!seg.readable || seg.Empty()) return;

    constexpr size_t kChunkSize = 256u * 1024u;
    constexpr size_t kPageSize  = 4096u;
    const size_t     step       = (kChunkSize > overlapBytes) ? (kChunkSize - overlapBytes) : kChunkSize;
    const size_t     alignedStep = (alignment > 1u) ? (step & ~(alignment - 1u)) : step;
    if (alignedStep == 0u) return;

    scratch.resize(kChunkSize);
    size_t offset = 0u;
    while (offset < seg.size) {
        const size_t toRead = (std::min)(kChunkSize, seg.size - offset);
        const uintptr_t va  = seg.base + offset;

        if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va), scratch.data(), toRead)) {
            onChunk(scratch.data(), toRead, va, ud);
        } else {
            // Fallback: page-by-page non-signaling reads so guard/unmapped pages skip cleanly.
            size_t pageOff = 0u;
            while (pageOff < toRead) {
                const size_t pageLen = (std::min)(kPageSize, toRead - pageOff);
                if (Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(va + pageOff),
                                                   scratch.data(),
                                                   pageLen)) {
                    onChunk(scratch.data(), pageLen, va + pageOff, ud);
                }
                pageOff += pageLen;
            }
        }

        if (offset + toRead >= seg.size) break;
        offset += alignedStep;
    }
}

void DeduplicateSorted(std::vector<uintptr_t>& addrs) {
    std::sort(addrs.begin(), addrs.end());
    addrs.erase(std::unique(addrs.begin(), addrs.end()), addrs.end());
}

} // namespace

// =============================================================================
// Unified IDA Byte Pattern Scanner
// =============================================================================

BytePattern ParseIdaPattern(std::string_view pat) {
    BytePattern result{};
    size_t      i = 0u;

    while (i < pat.size()) {
        while (i < pat.size() && (pat[i] == ' ' || pat[i] == '\t' || pat[i] == '\r' ||
                                  pat[i] == '\n' || pat[i] == ',')) {
            ++i;
        }
        if (i >= pat.size()) break;

        const size_t start = i;
        while (i < pat.size() && pat[i] != ' ' && pat[i] != '\t' && pat[i] != '\r' &&
               pat[i] != '\n' && pat[i] != ',') {
            ++i;
        }
        std::string_view tok = pat.substr(start, i - start);

        if (tok == "?" || tok == "??" || tok == "*") {
            result.bytes.push_back(0u);
            result.mask.push_back(0u);
            continue;
        }

        if (tok.size() == 4u && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) {
            tok.remove_prefix(2u);
        }
        if (tok.size() != 2u) {
            return {};
        }

        const int hi = HexDigitValue(tok[0]);
        const int lo = HexDigitValue(tok[1]);
        if (hi < 0 || lo < 0) {
            return {};
        }

        if (!result.hasAnchor) {
            result.anchorIndex = result.bytes.size();
            result.hasAnchor   = true;
        }
        result.bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
        result.mask.push_back(0xFFu);
    }

    return result;
}

std::vector<size_t> Scan(const uint8_t* data, size_t size, const BytePattern& pat) {
    std::vector<size_t> matches;
    ScanByteBufferImpl(data, size, pat, false, matches);
    return matches;
}

size_t ScanFirst(const uint8_t* data, size_t size, const BytePattern& pat) noexcept {
    try {
        std::vector<size_t> matches;
        matches.reserve(1u);
        ScanByteBufferImpl(data, size, pat, true, matches);
        return matches.empty() ? kPatternNotFound : matches[0];
    } catch (...) {
        return kPatternNotFound;
    }
}

std::vector<uintptr_t> ScanModule(const ImageView& view, const BytePattern& pat, bool execOnly) {
    std::vector<uintptr_t> results;
    if (!view.Valid() || !pat.Valid()) return results;

    struct ChunkCtx {
        const BytePattern*      pat;
        std::vector<uintptr_t>* out;
    } ctx{&pat, &results};

    std::vector<uint8_t> scratch;
    const size_t         overlap = (pat.Size() > 1u) ? (pat.Size() - 1u) : 0u;

    for (const SegmentView& seg : view.Segments()) {
        if (!seg.readable) continue;
        if (execOnly && !seg.executable) continue;
        if (seg.size < pat.Size()) continue;

        ReadSegmentSafeChunked(
            seg, overlap, 1u, scratch,
            [](const uint8_t* buf, size_t len, uintptr_t chunkVa, void* ud) {
                auto*                     c       = static_cast<ChunkCtx*>(ud);
                const std::vector<size_t> offsets = Scan(buf, len, *c->pat);
                for (size_t off : offsets) {
                    c->out->push_back(chunkVa + off);
                }
            },
            &ctx);
    }

    DeduplicateSorted(results);
    return results;
}

std::vector<uintptr_t> ScanModule(const ImageView& view, std::string_view pat, bool execOnly) {
    const BytePattern parsed = ParseIdaPattern(pat);
    if (!parsed.Valid()) return {};
    return ScanModule(view, parsed, execOnly);
}

// =============================================================================
// Register-Agnostic 32-Bit Masked ARM64 Pattern Scanner
// =============================================================================

Arm64Pattern ParseArm64Pattern(std::string_view pat) {
    Arm64Pattern result{};
    size_t       i = 0u;

    while (i < pat.size()) {
        while (i < pat.size() && (pat[i] == ' ' || pat[i] == '\t' || pat[i] == '\r' ||
                                  pat[i] == '\n' || pat[i] == ',')) {
            ++i;
        }
        if (i >= pat.size()) break;

        const size_t start = i;
        while (i < pat.size() && pat[i] != ' ' && pat[i] != '\t' && pat[i] != '\r' &&
               pat[i] != '\n' && pat[i] != ',') {
            ++i;
        }
        const std::string_view tok = pat.substr(start, i - start);

        if (tok == "*" || tok == "?" || tok == "??") {
            result.rules.push_back(Arm64InsnRule{0u, 0u});
            continue;
        }

        const size_t slash = tok.find('/');
        uint32_t     val   = 0u;
        uint32_t     msk   = 0xFFFFFFFFu;
        if (slash == std::string_view::npos) {
            if (!ParseHexUint32(tok, val)) return {};
        } else {
            const std::string_view valPart = tok.substr(0u, slash);
            const std::string_view mskPart = tok.substr(slash + 1u);
            if (!ParseHexUint32(valPart, val) || !ParseHexUint32(mskPart, msk)) {
                return {};
            }
        }

        if (msk != 0u && !result.hasAnchor) {
            result.anchorIndex = result.rules.size();
            result.hasAnchor   = true;
        }
        result.rules.push_back(Arm64InsnRule{val & msk, msk});
    }

    return result;
}

std::vector<size_t> ScanArm64(const uint8_t* data, size_t size, const Arm64Pattern& pat) {
    std::vector<size_t> results;
    if (!data || !pat.Valid()) return results;

    const size_t patBytes = pat.ByteSize();
    if (size < patBytes) return results;

    const size_t alignedEnd = (size - patBytes) & ~size_t{3u};

    if (!pat.hasAnchor) {
        for (size_t off = 0u; off <= alignedEnd; off += 4u) {
            results.push_back(off);
        }
        return results;
    }

    const size_t   anchorByteOff = pat.anchorIndex * sizeof(uint32_t);
    const uint32_t anchorVal     = pat.rules[pat.anchorIndex].value;
    const uint32_t anchorMask    = pat.rules[pat.anchorIndex].mask;

    size_t off = 0u;

#if SX_PATTERN_USE_SSE2
    const __m128i maskVec = _mm_set1_epi32(static_cast<int>(anchorMask));
    const __m128i valVec  = _mm_set1_epi32(static_cast<int>(anchorVal));
    while (off + 16u <= alignedEnd + 4u) {
        const __m128i insns  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + off + anchorByteOff));
        const __m128i masked = _mm_and_si128(insns, maskVec);
        const __m128i eq     = _mm_cmpeq_epi32(masked, valVec);
        uint32_t      bits   = static_cast<uint32_t>(_mm_movemask_epi8(eq));
        if (bits != 0u) {
            for (size_t lane = 0u; lane < 4u; ++lane) {
                if ((bits & (0xFu << (lane * 4u))) == (0xFu << (lane * 4u))) {
                    const size_t cand = off + lane * 4u;
                    if (MatchArm64PatternAt(data, cand, pat)) {
                        results.push_back(cand);
                    }
                }
            }
        }
        off += 16u;
    }
#elif SX_PATTERN_USE_NEON
    const uint32x4_t maskVec = vdupq_n_u32(anchorMask);
    const uint32x4_t valVec  = vdupq_n_u32(anchorVal);
    while (off + 16u <= alignedEnd + 4u) {
        uint32_t raw[4];
        std::memcpy(raw, data + off + anchorByteOff, sizeof(raw));
        const uint32x4_t insns  = vld1q_u32(raw);
        const uint32x4_t eq     = vceqq_u32(vandq_u32(insns, maskVec), valVec);
        const uint64x2_t eq64   = vreinterpretq_u64_u32(eq);
        if ((vgetq_lane_u64(eq64, 0) | vgetq_lane_u64(eq64, 1)) != 0u) {
            alignas(16) uint32_t lanes[4];
            vst1q_u32(lanes, eq);
            for (size_t lane = 0u; lane < 4u; ++lane) {
                if (lanes[lane] != 0u) {
                    const size_t cand = off + lane * 4u;
                    if (MatchArm64PatternAt(data, cand, pat)) {
                        results.push_back(cand);
                    }
                }
            }
        }
        off += 16u;
    }
#endif

    for (; off <= alignedEnd; off += 4u) {
        uint32_t insn = 0u;
        std::memcpy(&insn, data + off + anchorByteOff, sizeof(uint32_t));
        if ((insn & anchorMask) == anchorVal && MatchArm64PatternAt(data, off, pat)) {
            results.push_back(off);
        }
    }

    return results;
}

std::vector<uintptr_t> ScanModuleArm64(const ImageView& view, const Arm64Pattern& pat, bool execOnly) {
    std::vector<uintptr_t> results;
    if (!view.Valid() || !pat.Valid()) return results;

    struct ChunkCtx {
        const Arm64Pattern*     pat;
        std::vector<uintptr_t>* out;
    } ctx{&pat, &results};

    std::vector<uint8_t> scratch;
    const size_t         overlap = (pat.ByteSize() > 4u) ? (pat.ByteSize() - 4u) : 0u;

    for (const SegmentView& seg : view.Segments()) {
        if (!seg.readable) continue;
        if (execOnly && !seg.executable) continue;
        if (seg.size < pat.ByteSize()) continue;

        ReadSegmentSafeChunked(
            seg, overlap, 4u, scratch,
            [](const uint8_t* buf, size_t len, uintptr_t chunkVa, void* ud) {
                auto*                     c       = static_cast<ChunkCtx*>(ud);
                const std::vector<size_t> offsets = ScanArm64(buf, len, *c->pat);
                for (size_t off : offsets) {
                    c->out->push_back(chunkVa + off);
                }
            },
            &ctx);
    }

    DeduplicateSorted(results);
    return results;
}

std::vector<uintptr_t> ScanModuleArm64(const ImageView& view, std::string_view pat, bool execOnly) {
    const Arm64Pattern parsed = ParseArm64Pattern(pat);
    if (!parsed.Valid()) return {};
    return ScanModuleArm64(view, parsed, execOnly);
}

} // namespace Sx::Binary

#else // !(defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS)

namespace Sx::Binary::Detail {
void DisabledBinaryPatternAnchor() noexcept {}
} // namespace Sx::Binary::Detail

#endif
