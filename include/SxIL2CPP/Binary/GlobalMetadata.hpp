#pragma once

#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#ifndef SX_ENABLE_BINARY_ANALYSIS
    #define SX_ENABLE_BINARY_ANALYSIS 0
#endif

namespace Sx::Binary {

struct GlobalMetadataHeader {
    uint32_t sanity                  = 0;
    int32_t  version                 = 0;
    int32_t  stringLiteralOffset     = 0;
    int32_t  stringLiteralSize       = 0;
    int32_t  stringLiteralDataOffset = 0;
    int32_t  stringLiteralDataSize   = 0;
    int32_t  stringOffset            = 0;
    int32_t  stringSize              = 0;
};

// -----------------------------------------------------------------------------
// GlobalMetadataView: Non-signaling view over live or buffered IL2CPP
// global-metadata.dat (magic 0xFAB11BAF, versions 24..31).
// -----------------------------------------------------------------------------
class GlobalMetadataView {
public:
    static constexpr uint32_t kMagic      = 0xFAB11BAFu;
    static constexpr int32_t  kMinVersion = 24;
    static constexpr int32_t  kMaxVersion = 31;

    GlobalMetadataView() = default;

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS
    // Scans process memory safely via SafeMem::ReadNoFault for decrypted global-metadata.dat.
    [[nodiscard]] static GlobalMetadataView FindInMemory();

    // Validates and wraps an existing metadata buffer (validated via SafeMem::ReadNoFault).
    [[nodiscard]] static GlobalMetadataView FromBuffer(const uint8_t* ptr, size_t size);

    [[nodiscard]] size_t              StringLiteralCount() const noexcept;
    [[nodiscard]] std::string         GetStringLiteral(size_t index) const;
    [[nodiscard]] std::vector<size_t> FindStringLiteralIndices(std::string_view substr) const;
    [[nodiscard]] std::string         GetMetadataStringAtOffset(uint32_t offset) const;

    // Writes the live decrypted metadata buffer cleanly to disk via portable std::FILE*.
    [[nodiscard]] bool DumpToFile(std::string_view outputPath) const;
#else
    [[nodiscard]] static inline GlobalMetadataView FindInMemory() { return {}; }
    [[nodiscard]] static inline GlobalMetadataView FromBuffer(const uint8_t*, size_t) { return {}; }

    [[nodiscard]] inline size_t              StringLiteralCount() const noexcept { return 0; }
    [[nodiscard]] inline std::string         GetStringLiteral(size_t) const { return {}; }
    [[nodiscard]] inline std::vector<size_t> FindStringLiteralIndices(std::string_view) const { return {}; }
    [[nodiscard]] inline std::string         GetMetadataStringAtOffset(uint32_t) const { return {}; }
    [[nodiscard]] inline bool                DumpToFile(std::string_view) const noexcept { return false; }
#endif

    [[nodiscard]] bool Valid() const noexcept { return data_ != nullptr && size_ > 0u && header_.sanity == kMagic; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] const uint8_t*              Data() const noexcept { return data_; }
    [[nodiscard]] uintptr_t                   BaseAddress() const noexcept { return reinterpret_cast<uintptr_t>(data_); }
    [[nodiscard]] size_t                      Size() const noexcept { return size_; }
    [[nodiscard]] int32_t                     Version() const noexcept { return header_.version; }
    [[nodiscard]] const GlobalMetadataHeader& Header() const noexcept { return header_; }

private:
    const uint8_t*       data_ = nullptr;
    size_t               size_ = 0;
    GlobalMetadataHeader header_{};
};

} // namespace Sx::Binary
