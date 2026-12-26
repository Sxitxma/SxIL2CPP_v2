# =============================================================================
# SxIL2CPP_v2 — Drop-in Theos Makefile Snippet (iOS ARM64)
# =============================================================================
# Usage in your tweak's Makefile:
#
#   SXIL2CPP_DIR := SxIL2CPP_v2
#   SX_IOS_JAILBROKEN ?= 0          # 0 = Titanox (non-jailbroken, max 6 hooks)
#                                   # 1 = Jailbroken (Dobby or Substrate)
#   SX_IOS_USE_SUBSTRATE ?= 0       # 1 = ElleKit / Cydia Substrate MSHookFunction
#   include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk
#
#   TWEAK_NAME = MyTweak
#   MyTweak_FILES = Tweak.xm $(SXIL2CPP_SOURCES)
#   MyTweak_CCFLAGS += $(SXIL2CPP_CCFLAGS)
#   MyTweak_CFLAGS  += $(SXIL2CPP_CFLAGS)
#   MyTweak_LDFLAGS += $(SXIL2CPP_LDFLAGS)
# =============================================================================

SXIL2CPP_DIR              ?= SxIL2CPP_v2
SX_IOS_JAILBROKEN         ?= 0
SX_IOS_USE_SUBSTRATE      ?= 0
SX_ENABLE_HOOKS           ?= 1
SX_ENABLE_DUMPER          ?= 1
SX_ENABLE_LOGGING         ?= 1
SX_ENABLE_DEVBRIDGE       ?= 0
SX_ENABLE_PROFILES        ?= 0
SX_ENABLE_CRASHGUARD      ?= 0
SX_ENABLE_BINARY_ANALYSIS ?= 0
SX_ENABLE_COROUTINES      ?= 0
SX_ENABLE_TRACER          ?= 0
SX_ENABLE_WATCH           ?= 0

SXIL2CPP_SOURCES := \
    $(SXIL2CPP_DIR)/src/Platform/DynLib.cpp \
    $(SXIL2CPP_DIR)/src/Platform/Env.cpp \
    $(SXIL2CPP_DIR)/src/Platform/ModuleWatcher.cpp \
    $(SXIL2CPP_DIR)/src/Platform/Paths.cpp \
    $(SXIL2CPP_DIR)/src/Platform/SafeMem.cpp \
    $(SXIL2CPP_DIR)/src/Core/Bindings.cpp \
    $(SXIL2CPP_DIR)/src/Core/CacheRegistry.cpp \
    $(SXIL2CPP_DIR)/src/Core/Exports.cpp \
    $(SXIL2CPP_DIR)/src/Core/GcHandle.cpp \
    $(SXIL2CPP_DIR)/src/Core/Initializer.cpp \
    $(SXIL2CPP_DIR)/src/Core/Log.cpp \
    $(SXIL2CPP_DIR)/src/Core/RuntimeLayout.cpp \
    $(SXIL2CPP_DIR)/src/Core/ThreadGuard.cpp \
    $(SXIL2CPP_DIR)/src/Core/UnityDispatcher.cpp \
    $(SXIL2CPP_DIR)/src/Memory/Patch.cpp \
    $(SXIL2CPP_DIR)/src/API/Assembly.cpp \
    $(SXIL2CPP_DIR)/src/API/Class.cpp \
    $(SXIL2CPP_DIR)/src/API/Domain.cpp \
    $(SXIL2CPP_DIR)/src/API/Event.cpp \
    $(SXIL2CPP_DIR)/src/API/Exception.cpp \
    $(SXIL2CPP_DIR)/src/API/Field.cpp \
    $(SXIL2CPP_DIR)/src/API/Image.cpp \
    $(SXIL2CPP_DIR)/src/API/MetadataIndex.cpp \
    $(SXIL2CPP_DIR)/src/API/Method.cpp \
    $(SXIL2CPP_DIR)/src/API/NameClassifier.cpp \
    $(SXIL2CPP_DIR)/src/API/Object.cpp \
    $(SXIL2CPP_DIR)/src/API/Property.cpp \
    $(SXIL2CPP_DIR)/src/API/Query.cpp \
    $(SXIL2CPP_DIR)/src/API/Type.cpp \
    $(SXIL2CPP_DIR)/src/System/Delegate.cpp \
    $(SXIL2CPP_DIR)/src/System/Diagnostics.cpp \
    $(SXIL2CPP_DIR)/src/System/Enum.cpp \
    $(SXIL2CPP_DIR)/src/System/Math.cpp \
    $(SXIL2CPP_DIR)/src/System/String.cpp \
    $(SXIL2CPP_DIR)/src/Unity/Engine.cpp \
    $(SXIL2CPP_DIR)/src/Unity/Lifecycle.cpp \
    $(SXIL2CPP_DIR)/src/Unity/Physics.cpp \
    $(SXIL2CPP_DIR)/src/Unity/Rendering.cpp \
    $(SXIL2CPP_DIR)/src/Unity/Screen.cpp \
    $(SXIL2CPP_DIR)/src/Unity/Services.cpp \
    $(SXIL2CPP_DIR)/src/Unity/UnityObject.cpp \
    $(SXIL2CPP_DIR)/src/Inspector/ObjectInspector.cpp \
    $(SXIL2CPP_DIR)/src/Inspector/ObjectScanner.cpp \
    $(SXIL2CPP_DIR)/src/Hooking/Hook.cpp \
    $(SXIL2CPP_DIR)/src/Hooking/HookHub.cpp \
    $(SXIL2CPP_DIR)/src/Hooking/Quiescence.cpp \
    $(SXIL2CPP_DIR)/src/Hooking/SmartRouter.cpp \
    $(SXIL2CPP_DIR)/src/Hooking/VTableHook.cpp

ifeq ($(SX_ENABLE_DUMPER),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Dumper/AdvancedDumper.cpp \
    $(SXIL2CPP_DIR)/src/Dumper/DumperEngine.cpp \
    $(SXIL2CPP_DIR)/src/Dumper/DumperPipeline.cpp \
    $(SXIL2CPP_DIR)/src/Dumper/JsonDumper.cpp \
    $(SXIL2CPP_DIR)/src/Dumper/NormalDumper.cpp
endif

ifeq ($(SX_ENABLE_PROFILES),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Core/Profile.cpp
endif

ifeq ($(SX_ENABLE_CRASHGUARD),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Diagnostics/CrashGuard.cpp
endif

ifeq ($(SX_ENABLE_DEVBRIDGE),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/DevBridge/DevBridge.cpp
endif

ifeq ($(SX_ENABLE_BINARY_ANALYSIS),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Binary/ExportRecovery.cpp \
    $(SXIL2CPP_DIR)/src/Binary/GlobalMetadata.cpp \
    $(SXIL2CPP_DIR)/src/Binary/ImageView.cpp \
    $(SXIL2CPP_DIR)/src/Binary/Pattern.cpp \
    $(SXIL2CPP_DIR)/src/Binary/XRefEngine.cpp
endif

ifeq ($(SX_ENABLE_COROUTINES),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Unity/Coroutine.cpp
endif

ifeq ($(SX_ENABLE_TRACER),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Diagnostics/Tracer.cpp
endif

ifeq ($(SX_ENABLE_WATCH),1)
SXIL2CPP_SOURCES += \
    $(SXIL2CPP_DIR)/src/Diagnostics/Watch.cpp
endif

SXIL2CPP_COMMON_FLAGS := \
    -I$(SXIL2CPP_DIR) \
    -I$(SXIL2CPP_DIR)/include \
    -DSX_ENABLE_HOOKS=$(SX_ENABLE_HOOKS) \
    -DSX_ENABLE_DUMPER=$(SX_ENABLE_DUMPER) \
    -DSX_ENABLE_LOGGING=$(SX_ENABLE_LOGGING) \
    -DSX_ENABLE_DEVBRIDGE=$(SX_ENABLE_DEVBRIDGE) \
    -DSX_ENABLE_PROFILES=$(SX_ENABLE_PROFILES) \
    -DSX_ENABLE_CRASHGUARD=$(SX_ENABLE_CRASHGUARD) \
    -DSX_ENABLE_BINARY_ANALYSIS=$(SX_ENABLE_BINARY_ANALYSIS) \
    -DSX_ENABLE_COROUTINES=$(SX_ENABLE_COROUTINES) \
    -DSX_ENABLE_TRACER=$(SX_ENABLE_TRACER) \
    -DSX_ENABLE_WATCH=$(SX_ENABLE_WATCH) \
    -DSX_IOS_JAILBROKEN=$(SX_IOS_JAILBROKEN) \
    -DSX_IOS_USE_SUBSTRATE=$(SX_IOS_USE_SUBSTRATE)

SXIL2CPP_CFLAGS  := $(SXIL2CPP_COMMON_FLAGS)
SXIL2CPP_CCFLAGS := -std=c++20 -fexceptions $(SXIL2CPP_COMMON_FLAGS)
SXIL2CPP_LDFLAGS :=

ifeq ($(SX_ENABLE_HOOKS),1)
ifeq ($(SX_IOS_JAILBROKEN),0)
    # Non-jailbroken iOS (sideloaded): vendored Titanox ARM64 breakpoint/page engine (max 6 HW hooks)
    SXIL2CPP_SOURCES += \
        $(SXIL2CPP_DIR)/third_party/titanox/src/hook.c \
        $(SXIL2CPP_DIR)/third_party/titanox/src/mach_excServer.c
    SXIL2CPP_CFLAGS  += -I$(SXIL2CPP_DIR)/third_party/titanox/include
    SXIL2CPP_CCFLAGS += -I$(SXIL2CPP_DIR)/third_party/titanox/include
else
    # Jailbroken iOS: link prebuilt libdobby.a (or Substrate via dlsym when SX_IOS_USE_SUBSTRATE=1)
    ifeq ($(SX_IOS_USE_SUBSTRATE),0)
        ifeq ($(strip $(SX_DOBBY_LIB)),)
            $(error SxIL2CPP_v2: SX_IOS_JAILBROKEN=1 with SX_IOS_USE_SUBSTRATE=0 requires SX_DOBBY_LIB to point to a prebuilt libdobby.a (or set SX_IOS_USE_SUBSTRATE=1 for Substrate/ElleKit))
        endif
        SXIL2CPP_LDFLAGS += $(SX_DOBBY_LIB)
    endif
endif
endif
