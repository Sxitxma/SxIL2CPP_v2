# =============================================================================
# SxIL2CPP_v2 — Android NDK (ndk-build) Module
# =============================================================================
# Usage:
#   Include from your project's jni/Android.mk:
#     include $(LOCAL_PATH)/SxIL2CPP_v2/build/Android.mk
#   Then link in your shared library:
#     LOCAL_STATIC_LIBRARIES += SxIL2CPP_v2
#
# Optional parity flags (set before including):
#   SX_ENABLE_HOOKS           ?= 0  (auto-set to 1 if SX_DOBBY_PREBUILT_DIR is defined)
#   SX_ENABLE_DUMPER          ?= 1
#   SX_ENABLE_LOGGING         ?= 1
#   SX_ENABLE_DEVBRIDGE       ?= 0
#   SX_ENABLE_PROFILES        ?= 0
#   SX_ENABLE_CRASHGUARD      ?= 0
#   SX_ENABLE_BINARY_ANALYSIS ?= 0
#   SX_ENABLE_COROUTINES      ?= 0
#   SX_ENABLE_TRACER          ?= 0
#   SX_ENABLE_WATCH           ?= 0
#   SX_DOBBY_PREBUILT_DIR           path containing $(TARGET_ARCH_ABI)/libdobby.a
#
# Note: For full static Dobby hooking support on Android, CMake is recommended
# (third_party/dobby ships a native CMakeLists.txt). With ndk-build, either
# prebuild libdobby.a per ABI and set SX_DOBBY_PREBUILT_DIR, or build with
# SX_ENABLE_HOOKS=0 to use VTableHook + full reflection/dumper without inline
# hooking.
# =============================================================================

_SX_SAVED_LOCAL_PATH := $(LOCAL_PATH)
SX_ROOT := $(call my-dir)/..

SX_ENABLE_DUMPER          ?= 1
SX_ENABLE_LOGGING         ?= 1
SX_ENABLE_DEVBRIDGE       ?= 0
SX_ENABLE_PROFILES        ?= 0
SX_ENABLE_CRASHGUARD      ?= 0
SX_ENABLE_BINARY_ANALYSIS ?= 0
SX_ENABLE_COROUTINES      ?= 0
SX_ENABLE_TRACER          ?= 0
SX_ENABLE_WATCH           ?= 0

ifdef SX_DOBBY_PREBUILT_DIR
SX_ENABLE_HOOKS := 1
else
SX_ENABLE_HOOKS ?= 0
endif

# Optional prebuilt Dobby static library per ABI: $(SX_DOBBY_PREBUILT_DIR)/$(TARGET_ARCH_ABI)/libdobby.a
ifdef SX_DOBBY_PREBUILT_DIR
include $(CLEAR_VARS)
LOCAL_PATH := $(SX_DOBBY_PREBUILT_DIR)/$(TARGET_ARCH_ABI)
LOCAL_MODULE := dobby_static
LOCAL_SRC_FILES := libdobby.a
LOCAL_EXPORT_C_INCLUDES := $(SX_ROOT)/third_party/dobby/include
include $(PREBUILT_STATIC_LIBRARY)
endif

include $(CLEAR_VARS)

LOCAL_PATH := $(SX_ROOT)
LOCAL_MODULE := SxIL2CPP_v2

LOCAL_C_INCLUDES := \
    $(SX_ROOT) \
    $(SX_ROOT)/include

LOCAL_EXPORT_C_INCLUDES := \
    $(SX_ROOT) \
    $(SX_ROOT)/include

# Paths MUST be relative to LOCAL_PATH ($(SX_ROOT)) so ndk-build never double-prefixes $(LOCAL_PATH).
LOCAL_SRC_FILES := \
    src/Platform/DynLib.cpp \
    src/Platform/Env.cpp \
    src/Platform/ModuleWatcher.cpp \
    src/Platform/Paths.cpp \
    src/Platform/SafeMem.cpp \
    src/Core/Bindings.cpp \
    src/Core/CacheRegistry.cpp \
    src/Core/Exports.cpp \
    src/Core/GcHandle.cpp \
    src/Core/Initializer.cpp \
    src/Core/Log.cpp \
    src/Core/RuntimeLayout.cpp \
    src/Core/ThreadGuard.cpp \
    src/Core/UnityDispatcher.cpp \
    src/Memory/Patch.cpp \
    src/API/Assembly.cpp \
    src/API/Class.cpp \
    src/API/Domain.cpp \
    src/API/Event.cpp \
    src/API/Exception.cpp \
    src/API/Field.cpp \
    src/API/Image.cpp \
    src/API/MetadataIndex.cpp \
    src/API/Method.cpp \
    src/API/NameClassifier.cpp \
    src/API/Object.cpp \
    src/API/Property.cpp \
    src/API/Query.cpp \
    src/API/Type.cpp \
    src/System/Delegate.cpp \
    src/System/Diagnostics.cpp \
    src/System/Enum.cpp \
    src/System/Math.cpp \
    src/System/String.cpp \
    src/Unity/Engine.cpp \
    src/Unity/Lifecycle.cpp \
    src/Unity/Physics.cpp \
    src/Unity/Rendering.cpp \
    src/Unity/Screen.cpp \
    src/Unity/Services.cpp \
    src/Unity/UnityObject.cpp \
    src/Inspector/ObjectInspector.cpp \
    src/Inspector/ObjectScanner.cpp \
    src/Hooking/Hook.cpp \
    src/Hooking/HookHub.cpp \
    src/Hooking/Quiescence.cpp \
    src/Hooking/SmartRouter.cpp \
    src/Hooking/VTableHook.cpp

ifeq ($(SX_ENABLE_DUMPER),1)
LOCAL_SRC_FILES += \
    src/Dumper/AdvancedDumper.cpp \
    src/Dumper/DumperEngine.cpp \
    src/Dumper/DumperPipeline.cpp \
    src/Dumper/JsonDumper.cpp \
    src/Dumper/NormalDumper.cpp
endif

ifeq ($(SX_ENABLE_PROFILES),1)
LOCAL_SRC_FILES += \
    src/Core/Profile.cpp
endif

ifeq ($(SX_ENABLE_CRASHGUARD),1)
LOCAL_SRC_FILES += \
    src/Diagnostics/CrashGuard.cpp
endif

ifeq ($(SX_ENABLE_DEVBRIDGE),1)
LOCAL_SRC_FILES += \
    src/DevBridge/DevBridge.cpp
endif

ifeq ($(SX_ENABLE_BINARY_ANALYSIS),1)
LOCAL_SRC_FILES += \
    src/Binary/ExportRecovery.cpp \
    src/Binary/GlobalMetadata.cpp \
    src/Binary/ImageView.cpp \
    src/Binary/Pattern.cpp \
    src/Binary/XRefEngine.cpp
endif

ifeq ($(SX_ENABLE_COROUTINES),1)
LOCAL_SRC_FILES += \
    src/Unity/Coroutine.cpp
endif

ifeq ($(SX_ENABLE_TRACER),1)
LOCAL_SRC_FILES += \
    src/Diagnostics/Tracer.cpp
endif

ifeq ($(SX_ENABLE_WATCH),1)
LOCAL_SRC_FILES += \
    src/Diagnostics/Watch.cpp
endif

_SX_FEATURE_DEFINES := \
    -DSX_ENABLE_HOOKS=$(SX_ENABLE_HOOKS) \
    -DSX_ENABLE_DUMPER=$(SX_ENABLE_DUMPER) \
    -DSX_ENABLE_LOGGING=$(SX_ENABLE_LOGGING) \
    -DSX_ENABLE_DEVBRIDGE=$(SX_ENABLE_DEVBRIDGE) \
    -DSX_ENABLE_PROFILES=$(SX_ENABLE_PROFILES) \
    -DSX_ENABLE_CRASHGUARD=$(SX_ENABLE_CRASHGUARD) \
    -DSX_ENABLE_BINARY_ANALYSIS=$(SX_ENABLE_BINARY_ANALYSIS) \
    -DSX_ENABLE_COROUTINES=$(SX_ENABLE_COROUTINES) \
    -DSX_ENABLE_TRACER=$(SX_ENABLE_TRACER) \
    -DSX_ENABLE_WATCH=$(SX_ENABLE_WATCH)

LOCAL_CPPFLAGS := \
    -std=c++20 -fexceptions -frtti -Wall -Wextra -fPIC \
    $(_SX_FEATURE_DEFINES)

# Propagate feature defines and required NDK system libs to downstream consumer modules
# so public headers never drift from the compiled static archive (ODR-safe).
LOCAL_EXPORT_CPPFLAGS := \
    -std=c++20 \
    $(_SX_FEATURE_DEFINES)

ifdef SX_DOBBY_PREBUILT_DIR
LOCAL_STATIC_LIBRARIES += dobby_static
endif

LOCAL_EXPORT_LDLIBS := -llog -ldl

include $(BUILD_STATIC_LIBRARY)

LOCAL_PATH := $(_SX_SAVED_LOCAL_PATH)
