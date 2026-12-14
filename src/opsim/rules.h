// Shared rule switch for simulation and save/load behavior; see CLAUDE.md.
#pragma once
#include <cstdlib>

namespace opsim {
// Unset, empty or 0 selects the rebuild's rules; 1 restores original Outpost 1.51 behavior.
inline bool originalRulesRequested() { const char* v = std::getenv("OUTPOST_ORIGINAL_RULES"); return v && *v && *v != '0'; }
}
