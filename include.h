#pragma once

// =============================================================================
// SxIL2CPP_v2 — Single Drop-In Public Header
// =============================================================================
// Usage:
//   #include "./SxIL2CPP_v2/include.h"
//
// For faster incremental builds, include only the modular headers you need:
//   core.h, api.h, system.h, unity.h, hooks.h, inspector.h, dumper.h
// =============================================================================

#include "core.h"
#include "api.h"
#include "system.h"
#include "unity.h"
#include "inspector.h"

// Hooking (optional via SX_ENABLE_HOOKS)
#if SX_ENABLE_HOOKS
    #include "hooks.h"
#endif

// Dumper (optional via SX_ENABLE_DUMPER)
#if SX_ENABLE_DUMPER
    #include "dumper.h"
#endif

// Opt-in Binary Analysis (default 0 -> zero-overhead inline no-op stubs)
#include "include/SxIL2CPP/Binary/ImageView.hpp"
#include "include/SxIL2CPP/Binary/Pattern.hpp"
#include "include/SxIL2CPP/Binary/XRefEngine.hpp"
#include "include/SxIL2CPP/Binary/GlobalMetadata.hpp"
#include "include/SxIL2CPP/Binary/ExportRecovery.hpp"

// Opt-in Diagnostics & DevBridge (default 0 -> zero-overhead inline no-op stubs)
#include "include/SxIL2CPP/Diagnostics/CrashGuard.hpp"
#include "include/SxIL2CPP/Diagnostics/Tracer.hpp"
#include "include/SxIL2CPP/Diagnostics/Watch.hpp"
#include "include/SxIL2CPP/DevBridge/DevBridge.hpp"

// Ergonomic C#-style convenience aliases in namespace Sx
// (Sx::System::* remains fully supported alongside these aliases)
namespace Sx {

using byte = uint8_t;
using System::String;
using System::Array;
using System::ByteArray;
using System::List;
using System::Dictionary;
using System::HashSet;
using System::Queue;
using System::Stack;
using System::DateTime;
using System::TimeSpan;
using System::Guid;
using System::Decimal;
using System::ValueTuple;
using System::NativeArray;
using System::Task;
using System::AsyncOperation;
using System::Delegate;
using System::MulticastDelegate;
using System::ManagedCallback;
using System::EventSubscription;
using System::ManagedArg;

} // namespace Sx
