// winhost/news.h - the "Outpost Times" newspaper (dialog kind 0x14, C_1040_237e, template 4047): shows the advisor
// messages the simulation queued on subsystem 0x2b (SimContext::advice).
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include "opgfx/reslib.h"

namespace news {
// Headline = string 0x757 + id, story = the id's string set (FUN_1010_0538); %P/%p = player name, %C/%c = colonyName.
std::string headline(int id, const std::string& player, const std::string& colonyName);
std::string story(int id, const std::string& player, const std::string& colonyName);
// Modal newspaper page over owner (684a.bmp, asset 460). Returns when OK is pressed.
void showNewspaper(HWND owner, opgfx::ResLib& lib, int id, const std::string& player, const std::string& colonyName);

// Subsystem 0x37 end-of-turn news (FUN_1008_a1f0): text, picture asset and the frame command of the matching movie
// (FUN_1008_ab80). once-only kinds (9, 0xb, 0xe, 0x14, 0x21) are tracked in *onceFlags (Sub37 +0x416..).
struct NewsItem { std::string text; int picture = 0; int command = 0; bool show = true; };
NewsItem newsItem(int kind, int count, const std::string& colonyName, bool* onceFlags /*[5]*/);
// The "Update" message window (C_1040_8ddc, title string 1436) with an optional picture (bitmap or animated .flc).
void showUpdate(HWND owner, opgfx::ResLib& lib, const std::string& text, int pictureAsset);
}
