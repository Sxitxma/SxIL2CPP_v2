#pragma once

// =============================================================================
// SxIL2CPP_v2 — Opt-In Diagnostics (CrashGuard, Tracer, Watch) Modular Header
// =============================================================================
// Drop-in usage (zero -I flags required):
//   #include "./SxIL2CPP_v2/diagnostics.h"
// =============================================================================

#include "core.h"

// Opt-in Diagnostics (default 0 -> zero-overhead inline no-op stubs)
#include "include/SxIL2CPP/Diagnostics/CrashGuard.hpp"
#include "include/SxIL2CPP/Diagnostics/Tracer.hpp"
#include "include/SxIL2CPP/Diagnostics/Watch.hpp"
