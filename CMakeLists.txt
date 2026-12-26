cmake_minimum_required(VERSION 3.16)

project(SxIL2CPP_v2 VERSION 2.0.0 LANGUAGES C CXX)

# -----------------------------------------------------------------------------
# Build Options
# -----------------------------------------------------------------------------
set(_SX_IS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(_SX_IS_TOP_LEVEL ON)
endif()

set(_SX_IS_IOS OFF)
if(APPLE AND (IOS OR CMAKE_SYSTEM_NAME STREQUAL "iOS"))
    set(_SX_IS_IOS ON)
endif()

set(_SX_DEFAULT_TESTS OFF)
if(_SX_IS_TOP_LEVEL AND NOT CMAKE_CROSSCOMPILING AND (WIN32 OR (UNIX AND NOT ANDROID AND NOT APPLE)))
    set(_SX_DEFAULT_TESTS ON)
endif()

option(SX_ENABLE_HOOKS         "Enable Sx::Hook subsystem (MinHook / Dobby / Titanox)" ON)
option(SX_ENABLE_DUMPER        "Enable standalone Sx::Dumper runtime dumper"           ON)
option(SX_ENABLE_LOGGING       "Enable internal diagnostic logging"                    ON)
option(SX_ENABLE_DEVBRIDGE       "Enable opt-in remote HTTP/WebSocket DevBridge server (DEV ONLY)"                                    OFF)
option(SX_ENABLE_PROFILES        "Enable opt-in binding cache & hotfix override profiles"                                             OFF)
option(SX_ENABLE_CRASHGUARD      "Enable opt-in crash diagnostics handler (Sx::CrashGuard)"                                           OFF)
option(SX_ENABLE_BINARY_ANALYSIS "Enable opt-in binary analysis (ImageView, Pattern, XRefEngine, GlobalMetadataView, ExportRecovery)" OFF)
option(SX_ENABLE_COROUTINES      "Enable opt-in C++20 frame-paced coroutines (Sx::Unity::Coro<T>)"                                    OFF)
option(SX_ENABLE_TRACER          "Enable opt-in zero-HW-slot managed call tracer & profiler (Sx::Tracer)"                             OFF)
option(SX_ENABLE_WATCH           "Enable opt-in field diff watcher & trap attribution (Sx::Watch)"                                    OFF)
option(SX_IOS_JAILBROKEN       "iOS: OFF = Titanox (non-jailbroken, max 6 HW hooks), ON = Dobby/Substrate (jailbroken)" OFF)
option(SX_IOS_USE_SUBSTRATE    "iOS (jailbroken): prefer ElleKit/Substrate MSHookFunction over Dobby" OFF)
option(SX_WARNINGS_AS_ERRORS   "Treat compiler warnings as errors in SxIL2CPP C++ targets" OFF)
option(SX_BUILD_TESTS          "Build portable MockGameAssembly and SxIL2CPP_v2_Tests" ${_SX_DEFAULT_TESTS})
option(SX_HEADER_HYGIENE_TESTS "Compile standalone header-hygiene gate translation units (zero -I flags)" OFF)
set(SX_DOBBY_PREBUILT_DIR      "" CACHE PATH "Optional directory containing prebuilt per-ABI/arch libdobby.a (skips building Dobby from source)")

# -----------------------------------------------------------------------------
# Internal Helpers
# -----------------------------------------------------------------------------
function(_sx_write_if_different file_path content)
    if(EXISTS "${file_path}")
        file(READ "${file_path}" _existing)
        if(_existing STREQUAL "${content}")
            return()
        endif()
    endif()
    file(WRITE "${file_path}" "${content}")
endfunction()

function(_sx_apply_target_defaults target_name)
    target_compile_features(${target_name} PUBLIC cxx_std_20)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
    )
    target_include_directories(${target_name}
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    )
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:/W4>
            $<$<COMPILE_LANGUAGE:C>:/W3>
        )
        if(NOT "${CMAKE_CXX_FLAGS}" MATCHES "(/EHs-|_HAS_EXCEPTIONS=0)")
            target_compile_options(${target_name} PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
            )
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:/WX>
            )
        endif()
    else()
        target_compile_options(${target_name} PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic>
        )
        if(ANDROID AND NOT "${CMAKE_CXX_FLAGS}" MATCHES "-fno-exceptions")
            target_compile_options(${target_name} PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>
            )
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE
                $<$<COMPILE_LANGUAGE:CXX>:-Werror>
            )
        endif()
    endif()
endfunction()

# -----------------------------------------------------------------------------
# Helper: Wire Dobby (Prebuilt Fast-Path or Vendored Subdirectory)
# -----------------------------------------------------------------------------
macro(_sx_configure_dobby)
    if(SX_DOBBY_PREBUILT_DIR)
        set(_SX_DOBBY_CANDIDATES "")
        get_filename_component(_SX_DOBBY_DIR_NAME "${SX_DOBBY_PREBUILT_DIR}" NAME)
        if(ANDROID)
            if(ANDROID_ABI)
                list(APPEND _SX_DOBBY_CANDIDATES
                    "${SX_DOBBY_PREBUILT_DIR}/${ANDROID_ABI}/libdobby.a"
                    "${SX_DOBBY_PREBUILT_DIR}/android/${ANDROID_ABI}/libdobby.a"
                )
                if(_SX_DOBBY_DIR_NAME STREQUAL "${ANDROID_ABI}")
                    list(APPEND _SX_DOBBY_CANDIDATES "${SX_DOBBY_PREBUILT_DIR}/libdobby.a")
                endif()
            else()
                list(APPEND _SX_DOBBY_CANDIDATES "${SX_DOBBY_PREBUILT_DIR}/libdobby.a")
            endif()
        elseif(_SX_IS_IOS)
            if(CMAKE_OSX_ARCHITECTURES)
                list(APPEND _SX_DOBBY_CANDIDATES
                    "${SX_DOBBY_PREBUILT_DIR}/${CMAKE_OSX_ARCHITECTURES}/libdobby.a"
                    "${SX_DOBBY_PREBUILT_DIR}/ios/${CMAKE_OSX_ARCHITECTURES}/libdobby.a"
                )
                if(_SX_DOBBY_DIR_NAME STREQUAL "${CMAKE_OSX_ARCHITECTURES}" OR _SX_DOBBY_DIR_NAME STREQUAL "ios")
                    list(APPEND _SX_DOBBY_CANDIDATES "${SX_DOBBY_PREBUILT_DIR}/libdobby.a")
                endif()
            endif()
            list(APPEND _SX_DOBBY_CANDIDATES "${SX_DOBBY_PREBUILT_DIR}/ios/libdobby.a")
        else()
            if(CMAKE_SYSTEM_PROCESSOR)
                list(APPEND _SX_DOBBY_CANDIDATES
                    "${SX_DOBBY_PREBUILT_DIR}/${CMAKE_SYSTEM_PROCESSOR}/libdobby.a"
                    "${SX_DOBBY_PREBUILT_DIR}/linux-${CMAKE_SYSTEM_PROCESSOR}/libdobby.a"
                )
                if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(amd64|AMD64|x86_64|x64)$")
                    list(APPEND _SX_DOBBY_CANDIDATES
                        "${SX_DOBBY_PREBUILT_DIR}/x86_64/libdobby.a"
                        "${SX_DOBBY_PREBUILT_DIR}/x64/libdobby.a"
                    )
                elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
                    list(APPEND _SX_DOBBY_CANDIDATES
                        "${SX_DOBBY_PREBUILT_DIR}/aarch64/libdobby.a"
                        "${SX_DOBBY_PREBUILT_DIR}/arm64/libdobby.a"
                        "${SX_DOBBY_PREBUILT_DIR}/arm64-v8a/libdobby.a"
                    )
                endif()
            endif()
            list(APPEND _SX_DOBBY_CANDIDATES "${SX_DOBBY_PREBUILT_DIR}/libdobby.a")
        endif()

        set(_SX_DOBBY_LIB "")
        foreach(_cand IN LISTS _SX_DOBBY_CANDIDATES)
            if(EXISTS "${_cand}")
                set(_SX_DOBBY_LIB "${_cand}")
                break()
            endif()
        endforeach()

        if(NOT _SX_DOBBY_LIB)
            message(FATAL_ERROR
                "SX_DOBBY_PREBUILT_DIR='${SX_DOBBY_PREBUILT_DIR}' was set, but libdobby.a was not found "
                "(checked: ${_SX_DOBBY_CANDIDATES}).")
        endif()

        message(STATUS "[SxIL2CPP_v2] Using prebuilt Dobby: ${_SX_DOBBY_LIB}")
        if(NOT TARGET dobby_static)
            add_library(dobby_static STATIC IMPORTED)
            set_target_properties(dobby_static PROPERTIES
                IMPORTED_LOCATION "${_SX_DOBBY_LIB}"
                INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dobby/include"
                INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dobby/include"
            )
        endif()
        list(APPEND SX_HOOK_LIBS dobby_static)
    else()
        set(DOBBY_DEBUG_EXPLICIT ON)
        set(DOBBY_DEBUG OFF CACHE BOOL "" FORCE)
        set(DOBBY_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
        set(DOBBY_BUILD_TEST OFF CACHE BOOL "" FORCE)
        add_subdirectory(third_party/dobby EXCLUDE_FROM_ALL)
        if(TARGET dobby_static)
            target_include_directories(dobby_static SYSTEM INTERFACE
                "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dobby/include"
            )
        endif()
        list(APPEND SX_HOOK_LIBS dobby_static)
    endif()
endmacro()

# -----------------------------------------------------------------------------
# 1. Modular Target: SxIL2CPP_Core (Platform + Core + API + System + Unity)
# -----------------------------------------------------------------------------
set(SX_CORE_SOURCES
    # Platform
    src/Platform/DynLib.cpp
    src/Platform/Env.cpp
    src/Platform/ModuleWatcher.cpp
    src/Platform/Paths.cpp
    src/Platform/SafeMem.cpp

    # Core
    src/Core/Bindings.cpp
    src/Core/CacheRegistry.cpp
    src/Core/Exports.cpp
    src/Core/GcHandle.cpp
    src/Core/Initializer.cpp
    src/Core/Log.cpp
    src/Core/RuntimeLayout.cpp
    src/Core/ThreadGuard.cpp
    src/Core/UnityDispatcher.cpp

    # Memory
    src/Memory/Patch.cpp

    # API
    src/API/Assembly.cpp
    src/API/Class.cpp
    src/API/Domain.cpp
    src/API/Event.cpp
    src/API/Exception.cpp
    src/API/Field.cpp
    src/API/Image.cpp
    src/API/MetadataIndex.cpp
    src/API/Method.cpp
    src/API/NameClassifier.cpp
    src/API/Object.cpp
    src/API/Property.cpp
    src/API/Query.cpp
    src/API/Type.cpp

    # System
    src/System/Delegate.cpp
    src/System/Diagnostics.cpp
    src/System/Enum.cpp
    src/System/Math.cpp
    src/System/String.cpp

    # Unity
    src/Unity/Engine.cpp
    src/Unity/Lifecycle.cpp
    src/Unity/Physics.cpp
    src/Unity/Rendering.cpp
    src/Unity/Screen.cpp
    src/Unity/Services.cpp
    src/Unity/UnityObject.cpp

    # Hooking (zero-dependency VTableHook — required by Unity::Lifecycle even when SX_ENABLE_HOOKS=OFF)
    src/Hooking/VTableHook.cpp
)

if(SX_ENABLE_PROFILES)
    list(APPEND SX_CORE_SOURCES src/Core/Profile.cpp)
endif()

if(SX_ENABLE_COROUTINES)
    list(APPEND SX_CORE_SOURCES src/Unity/Coroutine.cpp)
endif()

add_library(SxIL2CPP_Core STATIC ${SX_CORE_SOURCES})
add_library(SxIL2CPP::Core ALIAS SxIL2CPP_Core)
_sx_apply_target_defaults(SxIL2CPP_Core)

target_compile_definitions(SxIL2CPP_Core
    PUBLIC
        SX_ENABLE_HOOKS=$<BOOL:${SX_ENABLE_HOOKS}>
        SX_ENABLE_DUMPER=$<BOOL:${SX_ENABLE_DUMPER}>
        SX_ENABLE_LOGGING=$<BOOL:${SX_ENABLE_LOGGING}>
        SX_ENABLE_DEVBRIDGE=$<BOOL:${SX_ENABLE_DEVBRIDGE}>
        SX_ENABLE_PROFILES=$<BOOL:${SX_ENABLE_PROFILES}>
        SX_ENABLE_CRASHGUARD=$<BOOL:${SX_ENABLE_CRASHGUARD}>
        SX_ENABLE_BINARY_ANALYSIS=$<BOOL:${SX_ENABLE_BINARY_ANALYSIS}>
        SX_ENABLE_COROUTINES=$<BOOL:${SX_ENABLE_COROUTINES}>
        SX_ENABLE_TRACER=$<BOOL:${SX_ENABLE_TRACER}>
        SX_ENABLE_WATCH=$<BOOL:${SX_ENABLE_WATCH}>
)

if(_SX_IS_IOS)
    target_compile_definitions(SxIL2CPP_Core PUBLIC
        SX_IOS_JAILBROKEN=$<BOOL:${SX_IOS_JAILBROKEN}>
        SX_IOS_USE_SUBSTRATE=$<BOOL:${SX_IOS_USE_SUBSTRATE}>
    )
endif()

if(ANDROID)
    target_link_libraries(SxIL2CPP_Core PUBLIC log dl)
elseif(UNIX AND NOT APPLE)
    target_link_libraries(SxIL2CPP_Core PUBLIC dl pthread)
endif()

# -----------------------------------------------------------------------------
# 2. Modular Target: SxIL2CPP_Hooks (Quiescence + Hook + HookHub + SmartRouter + Backend)
# -----------------------------------------------------------------------------
set(SX_HOOK_SOURCES
    src/Hooking/Hook.cpp
    src/Hooking/HookHub.cpp
    src/Hooking/Quiescence.cpp
    src/Hooking/SmartRouter.cpp
)
set(SX_HOOK_LIBS "")
set(SX_HOOK_PUBLIC_INCLUDES "")

if(SX_ENABLE_HOOKS)
    if(WIN32)
        set(_SX_MINHOOK_SOURCES
            third_party/minhook/src/buffer.c
            third_party/minhook/src/hook.c
            third_party/minhook/src/trampoline.c
        )
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            list(APPEND _SX_MINHOOK_SOURCES third_party/minhook/src/hde/hde64.c)
        else()
            list(APPEND _SX_MINHOOK_SOURCES third_party/minhook/src/hde/hde32.c)
        endif()
        if(MSVC)
            set_source_files_properties(${_SX_MINHOOK_SOURCES} PROPERTIES
                COMPILE_OPTIONS "/W3;/wd4201;/wd4244;/wd4310"
            )
        endif()
        list(APPEND SX_HOOK_SOURCES ${_SX_MINHOOK_SOURCES})

    elseif(_SX_IS_IOS)
        if(SX_IOS_JAILBROKEN)
            if(NOT SX_IOS_USE_SUBSTRATE)
                _sx_configure_dobby()
            endif()
        else()
            list(APPEND SX_HOOK_SOURCES
                third_party/titanox/src/hook.c
                third_party/titanox/src/mach_excServer.c
            )
            list(APPEND SX_HOOK_PUBLIC_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/titanox/include")
        endif()

    elseif(ANDROID OR (UNIX AND NOT APPLE))
        _sx_configure_dobby()
    endif()
endif()

add_library(SxIL2CPP_Hooks STATIC ${SX_HOOK_SOURCES})
add_library(SxIL2CPP::Hooks ALIAS SxIL2CPP_Hooks)
_sx_apply_target_defaults(SxIL2CPP_Hooks)
target_link_libraries(SxIL2CPP_Hooks PUBLIC SxIL2CPP_Core)
if(SX_HOOK_PUBLIC_INCLUDES)
    target_include_directories(SxIL2CPP_Hooks PUBLIC ${SX_HOOK_PUBLIC_INCLUDES})
endif()
if(SX_HOOK_LIBS)
    target_link_libraries(SxIL2CPP_Hooks PUBLIC ${SX_HOOK_LIBS})
    if(TARGET dobby_static)
        target_include_directories(SxIL2CPP_Hooks SYSTEM PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dobby/include"
        )
    endif()
endif()

# -----------------------------------------------------------------------------
# 3. Modular Target: SxIL2CPP_Inspector (ObjectInspector + ObjectScanner)
# -----------------------------------------------------------------------------
add_library(SxIL2CPP_Inspector STATIC
    src/Inspector/ObjectInspector.cpp
    src/Inspector/ObjectScanner.cpp
)
add_library(SxIL2CPP::Inspector ALIAS SxIL2CPP_Inspector)
_sx_apply_target_defaults(SxIL2CPP_Inspector)
target_link_libraries(SxIL2CPP_Inspector PUBLIC SxIL2CPP_Core)

# -----------------------------------------------------------------------------
# 4. Modular Target: SxIL2CPP_Dumper (100% Standalone — Zero Core/API Dep!)
# -----------------------------------------------------------------------------
if(SX_ENABLE_DUMPER)
    set(SX_DUMPER_SOURCES
        src/Dumper/AdvancedDumper.cpp
        src/Dumper/DumperEngine.cpp
        src/Dumper/DumperPipeline.cpp
        src/Dumper/JsonDumper.cpp
        src/Dumper/NormalDumper.cpp
    )
    add_library(SxIL2CPP_Dumper STATIC ${SX_DUMPER_SOURCES})
    add_library(SxIL2CPP::Dumper ALIAS SxIL2CPP_Dumper)
    _sx_apply_target_defaults(SxIL2CPP_Dumper)
    target_compile_definitions(SxIL2CPP_Dumper PUBLIC
        SX_ENABLE_DUMPER=1
    )
    if(ANDROID)
        target_link_libraries(SxIL2CPP_Dumper PUBLIC dl)
    elseif(UNIX AND NOT APPLE)
        target_link_libraries(SxIL2CPP_Dumper PUBLIC dl)
    endif()
endif()

# -----------------------------------------------------------------------------
# 4b. Opt-In Modular Targets: Binary, Tracer, Watch, CrashGuard & DevBridge
# -----------------------------------------------------------------------------
if(SX_ENABLE_BINARY_ANALYSIS)
    add_library(SxIL2CPP_Binary STATIC
        src/Binary/ExportRecovery.cpp
        src/Binary/GlobalMetadata.cpp
        src/Binary/ImageView.cpp
        src/Binary/Pattern.cpp
        src/Binary/XRefEngine.cpp
    )
    add_library(SxIL2CPP::Binary ALIAS SxIL2CPP_Binary)
    _sx_apply_target_defaults(SxIL2CPP_Binary)
    target_link_libraries(SxIL2CPP_Binary PUBLIC SxIL2CPP_Core)
endif()

if(SX_ENABLE_TRACER)
    add_library(SxIL2CPP_Tracer STATIC
        src/Diagnostics/Tracer.cpp
    )
    add_library(SxIL2CPP::Tracer ALIAS SxIL2CPP_Tracer)
    _sx_apply_target_defaults(SxIL2CPP_Tracer)
    target_link_libraries(SxIL2CPP_Tracer PUBLIC SxIL2CPP_Core)
endif()

if(SX_ENABLE_WATCH)
    add_library(SxIL2CPP_Watch STATIC
        src/Diagnostics/Watch.cpp
    )
    add_library(SxIL2CPP::Watch ALIAS SxIL2CPP_Watch)
    _sx_apply_target_defaults(SxIL2CPP_Watch)
    target_link_libraries(SxIL2CPP_Watch PUBLIC SxIL2CPP_Core)
endif()

if(SX_ENABLE_CRASHGUARD)
    add_library(SxIL2CPP_CrashGuard STATIC
        src/Diagnostics/CrashGuard.cpp
    )
    add_library(SxIL2CPP::CrashGuard ALIAS SxIL2CPP_CrashGuard)
    _sx_apply_target_defaults(SxIL2CPP_CrashGuard)
    target_link_libraries(SxIL2CPP_CrashGuard PUBLIC
        SxIL2CPP_Core
        SxIL2CPP_Hooks
    )
endif()

if(SX_ENABLE_DEVBRIDGE)
    add_library(SxIL2CPP_DevBridge STATIC
        src/DevBridge/DevBridge.cpp
    )
    add_library(SxIL2CPP::DevBridge ALIAS SxIL2CPP_DevBridge)
    _sx_apply_target_defaults(SxIL2CPP_DevBridge)
    target_link_libraries(SxIL2CPP_DevBridge PUBLIC
        SxIL2CPP_Core
        SxIL2CPP_Hooks
        SxIL2CPP_Inspector
    )
    if(SX_ENABLE_DUMPER)
        target_link_libraries(SxIL2CPP_DevBridge PUBLIC SxIL2CPP_Dumper)
    endif()
    if(WIN32)
        target_link_libraries(SxIL2CPP_DevBridge PUBLIC ws2_32)
    endif()
endif()

# -----------------------------------------------------------------------------
# 5. Full Umbrella Library Target: SxIL2CPP_v2 (SxIL2CPP::SxIL2CPP_v2)
# -----------------------------------------------------------------------------
set(_SX_UMBRELLA_ANCHOR "${CMAKE_CURRENT_BINARY_DIR}/_sx_umbrella_anchor.cpp")
# Ensure non-empty symbol so archivers (ar/ranlib/lib.exe) always emit a valid static archive.
_sx_write_if_different("${_SX_UMBRELLA_ANCHOR}"
"// Generated anchor TU for SxIL2CPP_v2 umbrella target.\n"
"namespace Sx::Detail {\n"
"[[nodiscard]] unsigned int UmbrellaAbiVersion() noexcept { return 20000u; }\n"
"} // namespace Sx::Detail\n"
)

add_library(SxIL2CPP_v2 STATIC "${_SX_UMBRELLA_ANCHOR}")
add_library(SxIL2CPP::SxIL2CPP_v2 ALIAS SxIL2CPP_v2)
_sx_apply_target_defaults(SxIL2CPP_v2)
target_link_libraries(SxIL2CPP_v2 PUBLIC
    SxIL2CPP_Core
    SxIL2CPP_Hooks
    SxIL2CPP_Inspector
)
if(SX_ENABLE_DUMPER)
    target_link_libraries(SxIL2CPP_v2 PUBLIC SxIL2CPP_Dumper)
endif()
if(SX_ENABLE_BINARY_ANALYSIS)
    target_link_libraries(SxIL2CPP_v2 PUBLIC SxIL2CPP_Binary)
endif()
if(SX_ENABLE_TRACER)
    target_link_libraries(SxIL2CPP_v2 PUBLIC SxIL2CPP_Tracer)
endif()
if(SX_ENABLE_WATCH)
    target_link_libraries(SxIL2CPP_v2 PUBLIC SxIL2CPP_Watch)
endif()
if(SX_ENABLE_CRASHGUARD)
    target_link_libraries(SxIL2CPP_v2 PUBLIC SxIL2CPP_CrashGuard)
endif()
if(SX_ENABLE_DEVBRIDGE)
    target_link_libraries(SxIL2CPP_v2 PUBLIC SxIL2CPP_DevBridge)
endif()

# -----------------------------------------------------------------------------
# Optional Header Hygiene Gate (zero -I flags, forbidden OS/heavy/3p checks)
# -----------------------------------------------------------------------------
if(SX_HEADER_HYGIENE_TESTS)
    set(_SX_HYGIENE_DIR "${CMAKE_CURRENT_BINARY_DIR}/_hygiene")
    file(MAKE_DIRECTORY "${_SX_HYGIENE_DIR}")

    set(_SX_HYGIENE_GUARDS
"#if defined(_WINDOWS_) || defined(_WINDEF_) || defined(_INC_WINDOWS)
#error \"Header hygiene violation: leaked <Windows.h> into public header!\"
#endif
#if defined(_WINSOCK2API_) || defined(_WINSOCKAPI_)
#error \"Header hygiene violation: leaked <winsock2.h> into public header!\"
#endif
#if defined(_DLFCN_H) || defined(_DLFCN_H_)
#error \"Header hygiene violation: leaked <dlfcn.h> into public header!\"
#endif
#if defined(_IOSTREAM_) || defined(_GLIBCXX_IOSTREAM) || defined(_LIBCPP_IOSTREAM)
#error \"Header hygiene violation: leaked <iostream> into public header!\"
#endif
#if defined(_SSTREAM_) || defined(_GLIBCXX_SSTREAM) || defined(_LIBCPP_SSTREAM)
#error \"Header hygiene violation: leaked <sstream> into public header!\"
#endif
#if defined(_FSTREAM_) || defined(_GLIBCXX_FSTREAM) || defined(_LIBCPP_FSTREAM)
#error \"Header hygiene violation: leaked <fstream> into public header!\"
#endif
#if defined(_REGEX_) || defined(_GLIBCXX_REGEX) || defined(_LIBCPP_REGEX)
#error \"Header hygiene violation: leaked <regex> into public header!\"
#endif
#if defined(_THREAD_) || defined(_GLIBCXX_THREAD) || defined(_LIBCPP_THREAD)
#error \"Header hygiene violation: leaked <thread> into public header!\"
#endif
#if defined(_MUTEX_) || defined(_GLIBCXX_MUTEX) || defined(_LIBCPP_MUTEX)
#error \"Header hygiene violation: leaked <mutex> into public header!\"
#endif
#if defined(_ELF_H) || defined(_SYS_ELF_H)
#error \"Header hygiene violation: leaked <elf.h> into public header!\"
#endif
#if defined(_MACHO_LOADER_H_)
#error \"Header hygiene violation: leaked <mach-o/loader.h> into public header!\"
#endif
#if (!defined(SX_ENABLE_COROUTINES) || !SX_ENABLE_COROUTINES) && (defined(_COROUTINE_) || defined(_GLIBCXX_COROUTINE) || defined(_LIBCPP_COROUTINE))
#error \"Header hygiene violation: leaked <coroutine> while SX_ENABLE_COROUTINES == 0!\"
#endif
#if defined(MH_ALL_HOOKS) || defined(dobby_h) || defined(TITANOX_HOOK_H)
#error \"Header hygiene violation: leaked third-party hooking header into public header!\"
#endif
"
    )

    set(_SX_HYGIENE_HEADERS core api system unity hooks inspector dumper binary diagnostics devbridge include)
    set(_SX_HYGIENE_SOURCES "")
    foreach(_hdr IN LISTS _SX_HYGIENE_HEADERS)
        set(_extra_check "")
        if(_hdr STREQUAL "dumper")
            set(_extra_check
"#if defined(SX_IL2CPP_EXPORTS)
#error \"Header hygiene violation: dumper.h must remain 100% standalone (pulled Core/Exports.hpp)!\"
#endif
"
            )
        endif()
        set(_tu "${_SX_HYGIENE_DIR}/hygiene_${_hdr}.cpp")
        _sx_write_if_different("${_tu}"
"#include \"${CMAKE_CURRENT_SOURCE_DIR}/${_hdr}.h\"
${_SX_HYGIENE_GUARDS}${_extra_check}namespace Sx::Hygiene {
int Check_${_hdr}() noexcept { return 0; }
} // namespace Sx::Hygiene
"
        )
        list(APPEND _SX_HYGIENE_SOURCES "${_tu}")
    endforeach()

    add_library(SxIL2CPP_HeaderHygiene OBJECT ${_SX_HYGIENE_SOURCES})
    target_compile_features(SxIL2CPP_HeaderHygiene PRIVATE cxx_std_20)
    set_target_properties(SxIL2CPP_HeaderHygiene PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_definitions(SxIL2CPP_HeaderHygiene PRIVATE
        SX_ENABLE_HOOKS=$<BOOL:${SX_ENABLE_HOOKS}>
        SX_ENABLE_DUMPER=$<BOOL:${SX_ENABLE_DUMPER}>
        SX_ENABLE_LOGGING=$<BOOL:${SX_ENABLE_LOGGING}>
        SX_ENABLE_DEVBRIDGE=$<BOOL:${SX_ENABLE_DEVBRIDGE}>
        SX_ENABLE_PROFILES=$<BOOL:${SX_ENABLE_PROFILES}>
        SX_ENABLE_CRASHGUARD=$<BOOL:${SX_ENABLE_CRASHGUARD}>
        SX_ENABLE_BINARY_ANALYSIS=$<BOOL:${SX_ENABLE_BINARY_ANALYSIS}>
        SX_ENABLE_COROUTINES=$<BOOL:${SX_ENABLE_COROUTINES}>
        SX_ENABLE_TRACER=$<BOOL:${SX_ENABLE_TRACER}>
        SX_ENABLE_WATCH=$<BOOL:${SX_ENABLE_WATCH}>
    )
    if(_SX_IS_IOS)
        target_compile_definitions(SxIL2CPP_HeaderHygiene PRIVATE
            SX_IOS_JAILBROKEN=$<BOOL:${SX_IOS_JAILBROKEN}>
            SX_IOS_USE_SUBSTRATE=$<BOOL:${SX_IOS_USE_SUBSTRATE}>
        )
    endif()
    # Deliberately ZERO target_include_directories: proves relative includes work without -I!
    if(MSVC)
        target_compile_options(SxIL2CPP_HeaderHygiene PRIVATE /W4)
        if(NOT "${CMAKE_CXX_FLAGS}" MATCHES "(/EHs-|_HAS_EXCEPTIONS=0)")
            target_compile_options(SxIL2CPP_HeaderHygiene PRIVATE /EHsc)
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(SxIL2CPP_HeaderHygiene PRIVATE /WX)
        endif()
    else()
        target_compile_options(SxIL2CPP_HeaderHygiene PRIVATE -Wall -Wextra -Wpedantic)
        if(ANDROID AND NOT "${CMAKE_CXX_FLAGS}" MATCHES "-fno-exceptions")
            target_compile_options(SxIL2CPP_HeaderHygiene PRIVATE -fexceptions)
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(SxIL2CPP_HeaderHygiene PRIVATE -Werror)
        endif()
    endif()
endif()

# -----------------------------------------------------------------------------
# Optional Portable Tests (Windows, Linux; iOS via cross-compile)
# -----------------------------------------------------------------------------
if(SX_BUILD_TESTS)
    # Standard mock runtime (plain il2cpp_* exports; adapts ABI via SX_MOCK_PROFILE)
    add_library(MockGameAssembly SHARED tests/MockGameAssembly.cpp)
    target_compile_features(MockGameAssembly PRIVATE cxx_std_20)
    set_target_properties(MockGameAssembly PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
    )
    if(WIN32)
        set_target_properties(MockGameAssembly PROPERTIES PREFIX "")
    endif()
    if(MSVC)
        target_compile_options(MockGameAssembly PRIVATE /W4 /EHsc)
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(MockGameAssembly PRIVATE /WX)
        endif()
    else()
        target_compile_options(MockGameAssembly PRIVATE -Wall -Wextra)
        if(ANDROID AND NOT "${CMAKE_CXX_FLAGS}" MATCHES "-fno-exceptions")
            target_compile_options(MockGameAssembly PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>)
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(MockGameAssembly PRIVATE -Werror)
        endif()
    endif()

    # Obfuscated mock runtime (ONLY game_il2cpp_*_wasting_your_life exports — exercises O(S) affix recovery!)
    add_library(MockGameAssemblyObf SHARED tests/MockGameAssembly.cpp)
    target_compile_features(MockGameAssemblyObf PRIVATE cxx_std_20)
    target_compile_definitions(MockGameAssemblyObf PRIVATE SX_MOCK_OBFUSCATED_EXPORTS=1)
    set_target_properties(MockGameAssemblyObf PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
    )
    if(WIN32)
        set_target_properties(MockGameAssemblyObf PROPERTIES PREFIX "")
    endif()
    if(MSVC)
        target_compile_options(MockGameAssemblyObf PRIVATE /W4 /EHsc)
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(MockGameAssemblyObf PRIVATE /WX)
        endif()
    else()
        target_compile_options(MockGameAssemblyObf PRIVATE -Wall -Wextra)
        if(ANDROID AND NOT "${CMAKE_CXX_FLAGS}" MATCHES "-fno-exceptions")
            target_compile_options(MockGameAssemblyObf PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>)
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(MockGameAssemblyObf PRIVATE -Werror)
        endif()
    endif()

    add_executable(SxIL2CPP_v2_Tests tests/TestRunner.cpp)
    target_compile_features(SxIL2CPP_v2_Tests PRIVATE cxx_std_20)
    set_target_properties(SxIL2CPP_v2_Tests PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(SxIL2CPP_v2_Tests PRIVATE SxIL2CPP::SxIL2CPP_v2)
    if(UNIX AND NOT APPLE AND NOT ANDROID)
        target_link_libraries(SxIL2CPP_v2_Tests PRIVATE dl pthread)
        set_target_properties(SxIL2CPP_v2_Tests PROPERTIES BUILD_RPATH "\$ORIGIN")
    elseif(APPLE)
        set_target_properties(SxIL2CPP_v2_Tests PROPERTIES BUILD_RPATH "@loader_path")
    endif()
    add_dependencies(SxIL2CPP_v2_Tests MockGameAssembly MockGameAssemblyObf)
    if(MSVC)
        target_compile_options(SxIL2CPP_v2_Tests PRIVATE /W4 /EHsc)
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(SxIL2CPP_v2_Tests PRIVATE /WX)
        endif()
    else()
        target_compile_options(SxIL2CPP_v2_Tests PRIVATE -Wall -Wextra)
        if(ANDROID AND NOT "${CMAKE_CXX_FLAGS}" MATCHES "-fno-exceptions")
            target_compile_options(SxIL2CPP_v2_Tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>)
        endif()
        if(SX_WARNINGS_AS_ERRORS)
            target_compile_options(SxIL2CPP_v2_Tests PRIVATE -Werror)
        endif()
    endif()

    enable_testing()
    foreach(_profile IN ITEMS default unity2022_corefx unity2019_mono unity6_obfuscated)
        add_test(NAME SxIL2CPP_v2_Tests_${_profile}
                 COMMAND SxIL2CPP_v2_Tests
                 WORKING_DIRECTORY $<TARGET_FILE_DIR:SxIL2CPP_v2_Tests>)
        set_tests_properties(SxIL2CPP_v2_Tests_${_profile} PROPERTIES
            ENVIRONMENT "SX_MOCK_PROFILE=${_profile}"
        )
    endforeach()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/TestTitanox.cpp")
        add_executable(SxIL2CPP_v2_TitanoxTests tests/TestTitanox.cpp)
        target_compile_features(SxIL2CPP_v2_TitanoxTests PRIVATE cxx_std_20)
        set_target_properties(SxIL2CPP_v2_TitanoxTests PROPERTIES
            CXX_STANDARD 20
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        target_include_directories(SxIL2CPP_v2_TitanoxTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/titanox/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/titanox/src"
        )
        if(MSVC)
            target_compile_options(SxIL2CPP_v2_TitanoxTests PRIVATE /W4 /EHsc)
            if(SX_WARNINGS_AS_ERRORS)
                target_compile_options(SxIL2CPP_v2_TitanoxTests PRIVATE /WX)
            endif()
        else()
            target_compile_options(SxIL2CPP_v2_TitanoxTests PRIVATE -Wall -Wextra)
            if(ANDROID AND NOT "${CMAKE_CXX_FLAGS}" MATCHES "-fno-exceptions")
                target_compile_options(SxIL2CPP_v2_TitanoxTests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>)
            endif()
            if(SX_WARNINGS_AS_ERRORS)
                target_compile_options(SxIL2CPP_v2_TitanoxTests PRIVATE -Werror)
            endif()
        endif()
        if(UNIX AND NOT APPLE AND NOT ANDROID)
            target_link_libraries(SxIL2CPP_v2_TitanoxTests PRIVATE pthread)
        endif()
        add_test(NAME SxIL2CPP_v2_TitanoxTests
                 COMMAND SxIL2CPP_v2_TitanoxTests
                 WORKING_DIRECTORY $<TARGET_FILE_DIR:SxIL2CPP_v2_TitanoxTests>)
    endif()
endif()
