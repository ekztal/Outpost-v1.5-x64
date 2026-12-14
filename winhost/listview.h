// winhost/listview.h - the original's list / tree display framework (catalog/listview_map.md): the research topic
// pickers (report types 9 / 0x14, template 4011) and the Factory / Laboratory Master lists (types 0xd / 0xe).
#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>
#include "opgfx/dib.h"

namespace lv {

struct MasterRow { std::string colony, name, col2; int32_t cell = 0; };

struct Host {
    HWND frame = nullptr;
    std::function<POINT()> origin;                         // screen origin of the 640x480 view (sub 0x48)
    std::function<opgfx::Surface(int)> image;              // ResLibr image by index
    std::function<COLORREF(int)> pal;                      // PALETTEINDEX(n) of the game palette
    std::function<std::string(int)> str;                   // string resource
    // research (the player's ColonyTech 0x08000001)
    std::function<int(int)> techState;                     // Tech_GetState / ColonyTech_TopicState
    std::function<std::string(int)> topicName;
    std::function<int(int32_t)> labTopic;                  // Lab_GetTopic(cell) = Tile+0x20
    std::function<void(int32_t, int)> setTopic;            // Lab_SetTopic(sub3, topic, cell) + refresh the lab report
    std::function<bool(int)> discoveryFlag;                // ColonyTech+0x116[i]
    std::function<bool(int)> isQueued;                     // ColonyTech_IsQueued
    std::function<void(int)> queueAdd;                     // ColonyTech_QueueAdd
    std::function<void(int32_t)> discoveries;              // report type 0x13 for a lab cell
    // masters
    std::function<std::vector<MasterRow>(bool labs)> masterRows;
    std::function<void(int32_t)> openBuildingReport;       // Reports_TypeForTile + Reports_Open
};
void setHost(const Host& h);
void openTopicPicker(bool hotLab, int32_t labCell);       // types 0x14 (surface Hot Lab, sub 0x41) / 9 (UG lab, sub 0x31)
void openMaster(bool labs);                                // 0xe Laboratory Master / 0xd Factory Master
// Non-original: re-read the rows of every open Master (a lab's topic or a factory's product changed through its own
// report, or a turn finished the research) and rebuild its pages, keeping the open colony/lab path. The original only
// fills the master when it is opened (and when the sort radios are clicked), so an open list keeps showing the old topic.
void refreshMasters();
bool pickerOpen();
// ImageButton_ctor (1008:3bd6): exactly the image; `pressed` while held, `disabled` when disabled; WM_COMMAND(id) to the parent on release
HWND imageButton(HWND parent, int id, int x, int y, int normal, int pressed, int disabled, bool fireOnDown = false);   // fireOnDown: ImageButton_ctor isDlg 0 (WM_COMMAND on the mouse-down)

}
