#pragma once

#include "Exports.hpp"
#include "Types.hpp"
#include "../Platform/DynLib.hpp"
#include "../Platform/Platform.hpp"

#include <cstdint>
#include <string_view>

namespace Sx {

struct InitOptions {
    std::string_view     moduleName             = SX_GAME_ASSEMBLY_NAME;
    uint32_t             timeoutMs              = SX_INIT_TIMEOUT_MS;
    CustomExportResolver customExportResolver   = nullptr;
    bool                 allowObfuscatedExports = true;
    bool                 attachThread           = true;
    bool                 probeLayout            = true;
};

enum class InitResult : uint8_t {
    Ok = 0,
    AlreadyInitialized,
    ModuleNotFound,
    MissingRequiredExports,
    DomainUnavailable,
};

using InitCallback = void (*)(InitResult result, void* userData);

[[nodiscard]] InitResult                    Init(const InitOptions& options = {}) noexcept;
void                                        InitAsync(const InitOptions& options,
                                                      InitCallback       callback,
                                                      void*              userData = nullptr) noexcept;
void                                        CancelInitAsync() noexcept;
void                                        Shutdown() noexcept;
[[nodiscard]] bool                          IsInitialized() noexcept;
[[nodiscard]] uintptr_t                     ModuleBase() noexcept;
[[nodiscard]] Platform::ModuleHandle        Module() noexcept;
[[nodiscard]] Il2CppDomain*                 RawDomain() noexcept;

} // namespace Sx
