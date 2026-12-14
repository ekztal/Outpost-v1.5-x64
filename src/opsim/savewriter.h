// opsim/savewriter.h - write a World as an .OPS file in the format of the save it was loaded from
#pragma once
#include <string>
#include "savefile.h"
#include "world.h"
namespace opsim {
std::string serializeWorld(const World& w, const SaveFile& source, bool preserveHiddenDeposits = !originalRulesRequested());
// The section layout of a version-4 save as Game_SaveToFile writes it (subsystems 01-07, 14-16, then 08, 09, 0a,
// 0c..13, 17, 0b): the `source` for writing a world built by New Game.
SaveFile freshSaveLayout();
// Marks (GameState::modelled) the subsystem sections of a loaded file that this state writes back byte-identically;
// those are then saved from the state (so in-game changes to cargo, satellites, AI builders... are kept).
void captureModelledSections(World& w, const SaveFile& source);
bool saveWorld(const World& w, const SaveFile& source, const std::string& path, std::string* err = nullptr,
               bool preserveHiddenDeposits = !originalRulesRequested());
}
