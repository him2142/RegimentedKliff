#pragma once
// Regimented Kliff menu, drawn the same way as the Winged Kliff / Angels and Demons menus:
// ImGui draw lists rendered by raster.cpp into a no-activate layered overlay.
// Portable (no Windows calls) so the screens can be rendered offline for previews and tests.
#include <cstdint>
#include <string>
#include <vector>
#include "menu_input.h"

struct ImDrawList;

namespace rkui {

constexpr int kSlots = 5;                 // Head, Chest, Hands, Feet, Cloak
constexpr int32_t kInherit = -1;          // Original / inherit from a broader group
constexpr int32_t kForceVanilla = -2;     // explicit Original that overrides broader groups

struct Npc { uint32_t key = 0; std::string label; bool custom = false; };

// What the host shows for the current target (see CurrentTarget).
struct View {
    int32_t slotItem[kSlots] = {-1, -1, -1, -1, -1};   // game item index per slot
    bool slotMixed[kSlots] = {};                        // Camp: groups differ
    int loaded = 0;                                     // loaded NPCs in the target
    const std::vector<Npc>* nearby = nullptr;           // Nearby NPCs tab list
    bool nov30 = true;                                  // which item index column to use
    std::string previewNpc;                             // NPC that shows the live preview ("" = none)
    bool iconReady = false, iconMissing = false;        // host state of the requested icon
    bool icons = true;                                  // 3.0.3: false = no item card
    const char* version = "";
};

struct Out {
    bool close = false;
    int mode = 0; uint32_t npcKey = 0;                  // target of the commands below
    int applySlot = -1; int32_t applyIdx = kInherit;    // apply one piece (kInherit = Original)
    std::string applySet;                               // apply matching set by name prefix
    bool reset = false, rescan = false;
    int previewSlot = -1; int32_t previewIdx = 0;       // live preview of the highlighted piece
    bool endPreview = false;
    uint32_t iconItemKey = 0;                           // item key whose icon the host should load (0 = none)
};

struct TextInput { std::string typed; int backspaces = 0; };

void OnOpen();
void CurrentTarget(int* mode, uint32_t* npcKey);       // ask before filling View
Out Frame(const wui::Input& in, const TextInput& text, const View& v, ImDrawList* dl, float W, float H);
// Where the host draws the item icon this frame (after raster::Draw). False = no icon box shown.
bool IconRect(float* x, float* y, float* w, float* h);
const char* ItemName(int32_t idx, bool nov30);

} // namespace rkui
