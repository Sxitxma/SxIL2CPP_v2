#pragma once

// =============================================================================
// SxIL2CPP_v2 — Opt-In Binary Analysis Modular Header
// =============================================================================
// Drop-in usage (zero -I flags required):
//   #include "./SxIL2CPP_v2/binary.h"
// =============================================================================

#include "core.h"

// Opt-in Binary Analysis (default 0 -> zero-overhead inline no-op stubs)
#include "include/SxIL2CPP/Binary/ImageView.hpp"
#include "include/SxIL2CPP/Binary/Pattern.hpp"
#include "include/SxIL2CPP/Binary/XRefEngine.hpp"
#include "include/SxIL2CPP/Binary/GlobalMetadata.hpp"
#include "include/SxIL2CPP/Binary/ExportRecovery.hpp"
