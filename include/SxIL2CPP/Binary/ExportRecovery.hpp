#pragma once

#include "ImageView.hpp"
#include "../Platform/DynLib.hpp"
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

class XRefEngine;

enum class RecoveryStage : uint8_t {
    None = 0,
    Stage1_ExportEnum,
    Stage2_UnityEngineTable,
    Stage3_StringAnchorXRef,
};

struct RecoveredExport {
    std::string   name;
    void*         address  = nullptr;
    RecoveryStage stage    = RecoveryStage::None;
    bool          verified = false;
};

struct StringAnchorRule {
    std::string exportName;
    std::string anchorString;
    bool        resolveCallee = false; // false = enclosing function; true = first direct callee after string ref
};

struct RecoveryOptions {
    Platform::ModuleHandle        targetModule{};
    Platform::ModuleHandle        unityPlayerModule{};
    std::string_view              targetModuleName = SX_GAME_ASSEMBLY_NAME;
    std::string_view              unityPlayerName  = {};
    const ImageView*              targetImageView  = nullptr;
    const ImageView*              playerImageView  = nullptr;
    std::vector<StringAnchorRule> extraStringAnchors;
    bool                          enableStage1ExportEnum = true;
    bool                          enableStage2UnityTable = true;
    bool                          enableStage3StringXRef = true;
    bool                          enableStage4Verify     = true;
    bool                          allowObfuscatedAffixes = true;
};

struct RecoveryReport {
    size_t                       stage1Count   = 0;
    size_t                       stage2Count   = 0;
    size_t                       stage3Count   = 0;
    size_t                       verifiedCount = 0;
    size_t                       rejectedCount = 0;
    size_t                       totalResolved = 0;
    bool                         verified      = false;
    std::vector<RecoveredExport> exports;
};

namespace Detail {
struct ExportResolverState;
} // namespace Detail

// -----------------------------------------------------------------------------
// ExportResolver: Lightweight, copyable, ref-counted callable functor directly
// assignable/convertible to Sx::CustomExportResolver (std::function<void*(std::string_view)>)
// without pulling <functional> into this public header.
// -----------------------------------------------------------------------------
class ExportResolver {
public:
    ExportResolver() noexcept = default;

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS
    ~ExportResolver() noexcept;
    ExportResolver(const ExportResolver& other) noexcept;
    ExportResolver& operator=(const ExportResolver& other) noexcept;
    ExportResolver(ExportResolver&& other) noexcept;
    ExportResolver& operator=(ExportResolver&& other) noexcept;

    [[nodiscard]] void*                 operator()(std::string_view symbolName) const noexcept;
    [[nodiscard]] void*                 Resolve(std::string_view symbolName) const noexcept;
    [[nodiscard]] bool                  Valid() const noexcept;
    [[nodiscard]] size_t                ResolvedCount() const noexcept;
    [[nodiscard]] const RecoveryReport* Report() const noexcept;
#else
    ~ExportResolver() noexcept                                  = default;
    ExportResolver(const ExportResolver&) noexcept              = default;
    ExportResolver& operator=(const ExportResolver&) noexcept   = default;
    ExportResolver(ExportResolver&&) noexcept                   = default;
    ExportResolver& operator=(ExportResolver&&) noexcept        = default;

    [[nodiscard]] inline void*                 operator()(std::string_view) const noexcept { return nullptr; }
    [[nodiscard]] inline void*                 Resolve(std::string_view) const noexcept { return nullptr; }
    [[nodiscard]] inline bool                  Valid() const noexcept { return false; }
    [[nodiscard]] inline size_t                ResolvedCount() const noexcept { return 0; }
    [[nodiscard]] inline const RecoveryReport* Report() const noexcept { return nullptr; }
#endif

    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

private:
    friend class ExportRecovery;
    explicit ExportResolver(Detail::ExportResolverState* state) noexcept : state_(state) {}

    Detail::ExportResolverState* state_ = nullptr;
};

// -----------------------------------------------------------------------------
// ExportRecovery: Multi-stage stripped IL2CPP export recovery pipeline
//   Stage 1: DynLib::EnumerateExports + obfuscated affix learner
//   Stage 2: UnityPlayer.dll / libunity.so / UnityFramework API table probing
//   Stage 3: XRef string-anchor recovery
//   Stage 4: Executable-bounds, code-sanity, & alias self-verification
// -----------------------------------------------------------------------------
class ExportRecovery {
public:
#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS
    static size_t Stage1_ExportTable(const Platform::ModuleHandle& mod,
                                     bool                          allowObfuscatedAffixes,
                                     std::vector<RecoveredExport>& outExports);

    static size_t Stage2_UnityEngineTable(const ImageView&              targetView,
                                          const ImageView&              playerView,
                                          std::vector<RecoveredExport>& outExports);

    static size_t Stage3_StringAnchorXRef(const ImageView&                     targetView,
                                          const FunctionIndex*                 fnIdx,
                                          const XRefEngine*                    xrefs,
                                          const std::vector<StringAnchorRule>& extraRules,
                                          std::vector<RecoveredExport>&        outExports);

    static bool Stage4_VerifyResolved(const ImageView&              targetView,
                                      std::vector<RecoveredExport>& inOutExports,
                                      size_t*                       outRejected = nullptr);

    [[nodiscard]] static RecoveryReport Recover(const RecoveryOptions& opts = {});

    // Returns a pluggable resolver directly compatible with Sx::InitOptions::customExportResolver.
    [[nodiscard]] static ExportResolver BuildResolver(const RecoveryOptions& opts = {});
#else
    static inline size_t Stage1_ExportTable(const Platform::ModuleHandle&,
                                            bool,
                                            std::vector<RecoveredExport>&) noexcept {
        return 0;
    }

    static inline size_t Stage2_UnityEngineTable(const ImageView&,
                                                 const ImageView&,
                                                 std::vector<RecoveredExport>&) noexcept {
        return 0;
    }

    static inline size_t Stage3_StringAnchorXRef(const ImageView&,
                                                 const FunctionIndex*,
                                                 const XRefEngine*,
                                                 const std::vector<StringAnchorRule>&,
                                                 std::vector<RecoveredExport>&) noexcept {
        return 0;
    }

    static inline bool Stage4_VerifyResolved(const ImageView&,
                                             std::vector<RecoveredExport>&,
                                             size_t* outRejected = nullptr) noexcept {
        if (outRejected) *outRejected = 0;
        return false;
    }

    [[nodiscard]] static inline RecoveryReport Recover(const RecoveryOptions& = {}) { return {}; }
    [[nodiscard]] static inline ExportResolver BuildResolver(const RecoveryOptions& = {}) { return {}; }
#endif
};

} // namespace Sx::Binary
