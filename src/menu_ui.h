#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
#include "roster_data.h"

namespace ui {

static constexpr int kSlotCount = 5; // 0=Head, 1=Chest, 2=Hands, 3=Feet, 4=Cloak
static const char* const kSlotNames[kSlotCount] = { "Head", "Chest", "Hands", "Feet", "Cloak" };

static constexpr int32_t kSlotInherit      = -1; // inherit from broader group (Camp / All Nearby) or vanilla
static constexpr int32_t kSlotForceVanilla = -2; // explicit reset to vanilla (overrides broader groups)

struct GroupPreset {
    int32_t itemIdx[kSlotCount] = { -1, -1, -1, -1, -1 };
};

struct NearbyNpcInfo {
    uint32_t charKey = 0;
    int      group = -1;
    bool     female = false;
    bool     hasCustom = false;
    std::string label;
};

// targetId conventions:
//  -2 = one NPC (singleCharKey), -1 = every loaded NPC, 0 = whole Greymane camp, 3..9 = camp group (targetId - 3)
struct MenuCallbacks {
    void (*onApplyPiece)(int targetId, uint32_t singleCharKey, int slot, int32_t itemIdx);
    void (*onApplySet)(int targetId, uint32_t singleCharKey, const char* setPrefix);
    void (*onResetTarget)(int targetId, uint32_t singleCharKey);
    void (*onRescanNow)();
    void (*getPreset)(int targetId, uint32_t singleCharKey, GroupPreset* outPreset);
    void (*getNearbyNpcs)(std::vector<NearbyNpcInfo>& outList);
    void (*getLiveStats)(int* outTotalActors, int* outMatchedCamp, int* outNearbyWorld, int perGroupLoaded[kGrpCount], char* statusBuf, size_t statusBufLen);
    // 3.0.0 live preview: show itemIdx (-1 = NPC's own gear) in one slot of one loaded NPC of the target.
    // slot < 0 ends the preview. getPreviewNpc names the NPC that would show it ("" = none loaded).
    void (*setPreview)(int targetId, uint32_t singleCharKey, int slot, int32_t itemIdx);
    void (*getPreviewNpc)(int targetId, uint32_t singleCharKey, char* nameBuf, size_t nameLen);
};

void SetBuildNov30(bool isNov30);
void Start(const MenuCallbacks& cb);
void Stop();
void RequestStopAsync();
bool IsOpen();
void SetStatus(const char* fmt, ...);

} // namespace ui
