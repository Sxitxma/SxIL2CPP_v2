#pragma once

// =============================================================================
// SxIL2CPP_v2 — Core & Platform Modular Header
// =============================================================================
// Drop-in usage (zero -I flags required):
//   #include "./SxIL2CPP_v2/core.h"
// =============================================================================

#include "config.h"

// Platform
#include "include/SxIL2CPP/Platform/Platform.hpp"
#include "include/SxIL2CPP/Platform/DynLib.hpp"
#include "include/SxIL2CPP/Platform/SafeMem.hpp"
#include "include/SxIL2CPP/Platform/Paths.hpp"
#include "include/SxIL2CPP/Platform/Env.hpp"
#include "include/SxIL2CPP/Platform/ModuleWatcher.hpp"

// Core
#include "include/SxIL2CPP/Core/Types.hpp"
#include "include/SxIL2CPP/Core/Result.hpp"
#include "include/SxIL2CPP/Core/Log.hpp"
#include "include/SxIL2CPP/Core/Exports.hpp"
#include "include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "include/SxIL2CPP/Core/ThreadGuard.hpp"
#include "include/SxIL2CPP/Core/GcHandle.hpp"
#include "include/SxIL2CPP/Core/Marshal.hpp"
#include "include/SxIL2CPP/Core/ICall.hpp"
#include "include/SxIL2CPP/Core/Bindings.hpp"
#include "include/SxIL2CPP/Core/Profile.hpp"
#include "include/SxIL2CPP/Core/UnityDispatcher.hpp"
#include "include/SxIL2CPP/Core/DebugChecks.hpp"
#include "include/SxIL2CPP/Core/Initializer.hpp"

// Memory
#include "include/SxIL2CPP/Memory/Patch.hpp"
