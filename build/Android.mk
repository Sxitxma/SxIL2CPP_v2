# =============================================================================
# SxIL2CPP_v2 — Android NDK (ndk-build) Module
# =============================================================================
# Usage:
#   Include from your project's jni/Android.mk:
#     include $(LOCAL_PATH)/SxIL2CPP_v2/build/Android.mk
#   Then link in your shared library:
#     LOCAL_STATIC_LIBRARIES += SxIL2CPP_v2
#     LOCAL_LDLIBS += -llog -ldl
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

# Optional prebuilt Dobby static library per ABI: $(SX_DOBBY_PREBUILT_DIR)/$(TARGET_ARCH_ABI)/libdobby.a
ifdef SX_DOBBY_PREBUILT_DIR
include $(CLEAR_VARS)
LOCAL_MODULE := dobby_static
LOCAL_SRC_FILES := $(SX_DOBBY_PREBUILT_DIR)/$(TARGET_ARCH_ABI)/libdobby.a
LOCAL_EXPORT_C_INCLUDES := $(SX_ROOT)/third_party/dobby/include
include $(PREBUILT_STATIC_LIBRARY)
endif

include $(CLEAR_VARS)

LOCAL_MODULE := SxIL2CPP_v2

LOCAL_C_INCLUDES := \
    $(SX_ROOT) \
    $(SX_ROOT)/include

LOCAL_EXPORT_C_INCLUDES := \
    $(SX_ROOT) \
    $(SX_ROOT)/include

LOCAL_SRC_FILES := \
    $(SX_ROOT)/src/Platform/DynLib.cpp \
    $(SX_ROOT)/src/Platform/Env.cpp \
    $(SX_ROOT)/src/Platform/ModuleWatcher.cpp \
    $(SX_ROOT)/src/Platform/Paths.cpp \
    $(SX_ROOT)/src/Platform/SafeMem.cpp \
    $(SX_ROOT)/src/Core/Bindings.cpp \
    $(SX_ROOT)/src/Core/CacheRegistry.cpp \
    $(SX_ROOT)/src/Core/Exports.cpp \
    $(SX_ROOT)/src/Core/GcHandle.cpp \
    $(SX_ROOT)/src/Core/Initializer.cpp \
    $(SX_ROOT)/src/Core/Log.cpp \
    $(SX_ROOT)/src/Core/RuntimeLayout.cpp \
    $(SX_ROOT)/src/Core/ThreadGuard.cpp \
    $(SX_ROOT)/src/Core/UnityDispatcher.cpp \
    $(SX_ROOT)/src/Memory/Patch.cpp \
    $(SX_ROOT)/src/API/Assembly.cpp \
    $(SX_ROOT)/src/API/Class.cpp \
    $(SX_ROOT)/src/API/Domain.cpp \
    $(SX_ROOT)/src/API/Event.cpp \
    $(SX_ROOT)/src/API/Exception.cpp \
    $(SX_ROOT)/src/API/Field.cpp \
    $(SX_ROOT)/src/API/Image.cpp \
    $(SX_ROOT)/src/API/MetadataIndex.cpp \
    $(SX_ROOT)/src/API/Method.cpp \
    $(SX_ROOT)/src/API/NameClassifier.cpp \
    $(SX_ROOT)/src/API/Object.cpp \
    $(SX_ROOT)/src/API/Property.cpp \
    $(SX_ROOT)/src/API/Query.cpp \
    $(SX_ROOT)/src/API/Type.cpp \
    $(SX_ROOT)/src/System/Delegate.cpp \
    $(SX_ROOT)/src/System/Diagnostics.cpp \
    $(SX_ROOT)/src/System/Enum.cpp \
    $(SX_ROOT)/src/System/Math.cpp \
    $(SX_ROOT)/src/System/String.cpp \
    $(SX_ROOT)/src/Unity/Engine.cpp \
    $(SX_ROOT)/src/Unity/Lifecycle.cpp \
    $(SX_ROOT)/src/Unity/Physics.cpp \
    $(SX_ROOT)/src/Unity/Rendering.cpp \
    $(SX_ROOT)/src/Unity/Screen.cpp \
    $(SX_ROOT)/src/Unity/Services.cpp \
    $(SX_ROOT)/src/Unity/UnityObject.cpp \
    $(SX_ROOT)/src/Inspector/ObjectInspector.cpp \
    $(SX_ROOT)/src/Inspector/ObjectScanner.cpp \
    $(SX_ROOT)/src/Hooking/Hook.cpp \
    $(SX_ROOT)/src/Hooking/HookHub.cpp \
    $(SX_ROOT)/src/Hooking/Quiescence.cpp \
    $(SX_ROOT)/src/Hooking/SmartRouter.cpp \
    $(SX_ROOT)/src/Hooking/VTableHook.cpp

ifeq ($(SX_ENABLE_DUMPER),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Dumper/AdvancedDumper.cpp \
    $(SX_ROOT)/src/Dumper/DumperEngine.cpp \
    $(SX_ROOT)/src/Dumper/DumperPipeline.cpp \
    $(SX_ROOT)/src/Dumper/JsonDumper.cpp \
    $(SX_ROOT)/src/Dumper/NormalDumper.cpp
endif

ifeq ($(SX_ENABLE_PROFILES),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Core/Profile.cpp
endif

ifeq ($(SX_ENABLE_CRASHGUARD),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Diagnostics/CrashGuard.cpp
endif

ifeq ($(SX_ENABLE_DEVBRIDGE),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/DevBridge/DevBridge.cpp
endif

ifeq ($(SX_ENABLE_BINARY_ANALYSIS),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Binary/ExportRecovery.cpp \
    $(SX_ROOT)/src/Binary/GlobalMetadata.cpp \
    $(SX_ROOT)/src/Binary/ImageView.cpp \
    $(SX_ROOT)/src/Binary/Pattern.cpp \
    $(SX_ROOT)/src/Binary/XRefEngine.cpp
endif

ifeq ($(SX_ENABLE_COROUTINES),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Unity/Coroutine.cpp
endif

ifeq ($(SX_ENABLE_TRACER),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Diagnostics/Tracer.cpp
endif

ifeq ($(SX_ENABLE_WATCH),1)
LOCAL_SRC_FILES += \
    $(SX_ROOT)/src/Diagnostics/Watch.cpp
endif

LOCAL_CPPFLAGS := \
    -std=c++20 -fexceptions -frtti -Wall -Wextra -fPIC \
    -DSX_ENABLE_DUMPER=$(SX_ENABLE_DUMPER) \
    -DSX_ENABLE_LOGGING=$(SX_ENABLE_LOGGING) \
    -DSX_ENABLE_DEVBRIDGE=$(SX_ENABLE_DEVBRIDGE) \
    -DSX_ENABLE_PROFILES=$(SX_ENABLE_PROFILES) \
    -DSX_ENABLE_CRASHGUARD=$(SX_ENABLE_CRASHGUARD) \
    -DSX_ENABLE_BINARY_ANALYSIS=$(SX_ENABLE_BINARY_ANALYSIS) \
    -DSX_ENABLE_COROUTINES=$(SX_ENABLE_COROUTINES) \
    -DSX_ENABLE_TRACER=$(SX_ENABLE_TRACER) \
    -DSX_ENABLE_WATCH=$(SX_ENABLE_WATCH)

ifdef SX_DOBBY_PREBUILT_DIR
LOCAL_STATIC_LIBRARIES += dobby_static
LOCAL_CPPFLAGS += -DSX_ENABLE_HOOKS=1
else
SX_ENABLE_HOOKS ?= 0
LOCAL_CPPFLAGS += -DSX_ENABLE_HOOKS=$(SX_ENABLE_HOOKS)
endif

LOCAL_LDLIBS := -llog -ldl

include $(BUILD_STATIC_LIBRARY)
