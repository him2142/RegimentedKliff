#pragma once
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include "roster_data.h"
#include "char_names.h"

namespace eng {

struct BuildRvas {
    DWORD     timestamp;
    const char* name;
    uintptr_t changeDeco;
    uintptr_t visualAdd;
    uintptr_t visualRemove;
    uintptr_t slotOf;
    uintptr_t itemCtor;
    uintptr_t itemDtor;
    uintptr_t moveUpdate;
    uintptr_t staticInfo;
    uintptr_t charInfoTable;
    uintptr_t actorMgrA;
    uintptr_t actorMgrB;
    uintptr_t coreGlobal;
};

static const BuildRvas kBuilds[] = {
    // Steam Nov 30, 2026 update (0x6B0D18E9)
    { 0x6B0D18E9u, "Nov 30", 0x2FF5F50, 0x0B16990, 0x0B16D30, 0x0B181C0, 0x275BBE0, 0x275D400, 0x4776370, 0x03EA690, 0x73F20F8, 0x73F1018, 0x73F1020, 0x73F0CD0 },
    // Steam Nov 26, 2026 update (0x6B07E5E9)
    { 0x6B07E5E9u, "Nov 26", 0x2FF6040, 0x0B16990, 0x0B16D30, 0x0B181C0, 0x275BCF0, 0x275D510, 0x4776460, 0x03EA690, 0x73F2178, 0x73F1098, 0x73F10A0, 0x73F0D50 },
};

inline const BuildRvas* FindBuild(DWORD ts) {
    for (const auto& b : kBuilds) if (b.timestamp == ts) return &b;
    return nullptr;
}

inline bool SafeRead(uintptr_t addr, void* out, size_t len) {
    if (addr < 0x10000 || addr > 0x7FFFFFFFFFFFull) return false;
    __try { memcpy(out, (const void*)addr, len); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <typename T>
inline bool SafeReadT(uintptr_t addr, T* out) { return SafeRead(addr, out, sizeof(T)); }
inline bool SafeReadPtr(uintptr_t addr, uintptr_t* out) {
    uintptr_t v = 0;
    if (!SafeReadT(addr, &v) || v < 0x10000 || v > 0x7FFFFFFFFFFFull) return false;
    *out = v;
    return true;
}

inline bool CheckPrologue(uintptr_t base, uintptr_t rva, const uint8_t* expect, size_t n) {
    uint8_t buf[32] = {};
    if (!SafeRead(base + rva, buf, n)) return false;
    return memcmp(buf, expect, n) == 0;
}

inline bool CheckPrologueOrDetoured(uintptr_t base, uintptr_t rva, const uint8_t* expect, size_t n) {
    uint8_t buf[32] = {};
    if (!SafeRead(base + rva, buf, n)) return false;
    if (memcmp(buf, expect, n) == 0) return true;
    // Allow chaining when another ASI (e.g. AngelsAndDemonsMenu / WingedKliffMenu) already detoured MoveUpdate
    return (buf[0] == 0xE9) || (buf[0] == 0xFF && buf[1] == 0x25);
}

#pragma pack(push, 1)
struct DecoEquipEntry {
    uint16_t srcWhereType;
    uint16_t srcSlotIndex;
    uint16_t equipSlotNo;
    uint16_t pad06;
    uint32_t itemKey;
    uint8_t  isEquip;
    uint8_t  isReset;
    uint16_t pad0E;
};
#pragma pack(pop)
struct DecoEquipVector { DecoEquipEntry* data; uint32_t count; uint32_t capacity; };

struct MercenaryMapBucketEntry { uint32_t low32Uid; uint32_t poolIndex; };
struct MercenaryMapBucket { uint32_t count; uint32_t pad04; MercenaryMapBucketEntry entries[31]; };
struct MercenaryMapNode { uint64_t reserved; uint64_t mercenaryUID; uint8_t* mercData; };
struct MercenaryDataMap {
    uint8_t pad00[0x10]; uint32_t bucketCount; uint32_t elementCount; uint8_t pad18[0x08];
    MercenaryMapBucket* buckets; MercenaryMapNode** nodes;
};

struct VisItem {
    uint16_t itemIdx; uint8_t mode; uint8_t pad03[5];
    uint32_t unk08; uint16_t unk0C; uint16_t pad0E;
};
inline void MakeVisItem(VisItem* v, uint16_t itemIdx) {
    memset(v, 0, sizeof(*v));
    v->itemIdx = itemIdx; v->mode = 2; v->unk08 = 0xFFFFFFFFu; v->unk0C = 0xFFFFu;
}

using VisualAdd_t    = void(*)(void* equipComp, const VisItem* vis, void* itemData);
using VisualRemove_t = void(*)(void* equipComp, const VisItem* vis);
using SlotOf_t       = uint16_t(*)(void* equipComp, uint16_t itemIdx);
using ItemCtor_t     = void*(*)(void* buf);
using ItemDtor_t     = void*(*)(void* buf);
using StaticInfo_t   = void*(*)(void* table, uint32_t charIndex);
using MoveUpdate_t   = uint64_t(*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using ChangeDeco_t   = int*(*)(void* srvMercComp, int* outErr, uint64_t uid, const DecoEquipVector* entries);

struct ObservedNpc {
    uintptr_t actor = 0;
    uintptr_t equipComp = 0;
    uint32_t  actorKey = 0;
    uint32_t  charKey = 0;
    int       group = -1;      // -1 = non-camp world NPC, 0..6 = Greymane Camp group
    bool      female = false;
    std::string label;
};

struct ScanStats {
    int totalActorsInTable = 0;
    int matchedCampNpcs = 0;
    int nearbyWorldNpcs = 0;
    int perGroupLoaded[kGrpCount] = {};
};

inline uintptr_t GetPlayerActor(uintptr_t base, const BuildRvas& rv) {
    uintptr_t g = 0, mid = 0, c = 0;
    if (!SafeReadPtr(base + rv.coreGlobal, &g)) return 0;
    if (!SafeReadPtr(g + 0x30, &mid)) return 0;
    if (!SafeReadPtr(mid + 0x50, &c)) return 0;
    return c;
}

inline uintptr_t GetEquipComp(uintptr_t actor) {
    uintptr_t sub = 0, comp = 0, owner = 0;
    if (!SafeReadPtr(actor + 0x68, &sub)) return 0;
    if (!SafeReadPtr(sub + 0x38, &comp)) return 0;
    if (!SafeReadPtr(comp + 0x08, &owner) || owner != actor) return 0;
    return comp;
}

inline bool GetActorCharKey(uintptr_t base, const BuildRvas& rv, StaticInfo_t fnStaticInfo, uintptr_t actor, uint32_t* outCharKey) {
    uintptr_t sub = 0, charComp = 0, tablePtr = 0;
    uint16_t charIdx = 0xFFFF;
    if (!SafeReadPtr(actor + 0x68, &sub)) return false;
    if (!SafeReadPtr(sub + 0x20, &charComp)) return false;
    if (!SafeReadT(charComp + 0x30, &charIdx) || charIdx == 0xFFFF) return false;
    if (!SafeReadPtr(base + rv.charInfoTable, &tablePtr)) return false;
    void* sinfo = nullptr;
    __try { sinfo = fnStaticInfo((void*)tablePtr, (uint32_t)charIdx); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (!sinfo) return false;
    uint32_t key = 0;
    if (!SafeReadT((uintptr_t)sinfo + 0x00, &key) || key == 0) return false;
    *outCharKey = key;
    return true;
}

inline bool LooksNonHumanoid(const char* nm) {
    if (!nm || !*nm) return false;
    // Skip obvious animals, mounts, monsters, objects, props
    static const char* const kSkip[] = {
        "Horse", "Riding_", "Animal", "Bird", "Crow", "Dog", "Cat", "Wolf", "Bear", "Deer",
        "Chicken", "Pig", "Cow", "Sheep", "Goat", "Fish", "Wyvern", "Dragon", "Goblin",
        "Orc", "NOM_", "NOW_", "Monster", "Wagon", "Cart", "Ship", "Boat", "Cannon", "Dummy", "Prop"
    };
    for (const char* s : kSkip) if (strstr(nm, s)) return true;
    return false;
}

inline uint32_t PeekActorTableCount(uintptr_t base, const BuildRvas& rv) {
    uintptr_t holder = 0, actorMgr = 0, actorTable = 0;
    uint32_t elemCount = 0;
    if (!SafeReadPtr(base + rv.actorMgrA, &holder)) return 0;
    if (!SafeReadPtr(holder + 0x10, &actorMgr)) return 0;
    if (!SafeReadPtr(actorMgr + 0x08, &actorTable)) return 0;
    SafeReadT(actorTable + 0x8C, &elemCount);
    return elemCount;
}

// Walks ALL loaded ClientActors in the world (camp Greymanes + all nearby humanoid NPCs!)
inline void ScanAllLoadedNpcs(
    uintptr_t base,
    const BuildRvas& rv,
    StaticInfo_t fnStaticInfo,
    const std::unordered_map<uint32_t, const CampNpcEntry*>& rosterMap,
    const std::unordered_set<uint32_t>& excludedSet,
    std::vector<ObservedNpc>& outNpcs,
    ScanStats& outStats)
{
    outNpcs.clear();
    outStats = ScanStats{};
    std::unordered_set<uintptr_t> seenActors;
    uintptr_t playerActor = GetPlayerActor(base, rv);

    uintptr_t globals[2] = { base + rv.actorMgrA, base + rv.actorMgrB };
    for (int g = 0; g < 2; ++g) {
        uintptr_t holder = 0, actorMgr = 0, actorTable = 0;
        if (!SafeReadPtr(globals[g], &holder)) continue;
        if (!SafeReadPtr(holder + 0x10, &actorMgr)) continue;
        if (!SafeReadPtr(actorMgr + 0x08, &actorTable)) continue;

        uint32_t bucketCount = 0, elemCount = 0;
        uintptr_t bucketsPtr = 0, nodesPtr = 0;
        if (!SafeReadT(actorTable + 0x88, &bucketCount)) continue;
        if (!SafeReadT(actorTable + 0x8C, &elemCount)) continue;
        if (!SafeReadPtr(actorTable + 0x98, &bucketsPtr)) continue;
        if (!SafeReadPtr(actorTable + 0xA0, &nodesPtr)) continue;
        if (bucketCount == 0 || bucketCount > 65536 || elemCount == 0) continue;

        for (uint32_t b = 0; b < bucketCount; ++b) {
            uintptr_t bAddr = bucketsPtr + (uintptr_t)b * 0x100;
            uint32_t cnt = 0;
            if (!SafeReadT(bAddr, &cnt) || cnt == 0 || cnt > 31) continue;
            for (uint32_t i = 0; i < cnt; ++i) {
                uint32_t actorKey = 0, poolIdx = 0;
                if (!SafeReadT(bAddr + 0x08 + (uintptr_t)i * 8, &actorKey)) continue;
                if (!SafeReadT(bAddr + 0x0C + (uintptr_t)i * 8, &poolIdx)) continue;
                if (poolIdx > 200000) continue;

                uintptr_t nodePtr = 0, actorPtr = 0;
                if (!SafeReadPtr(nodesPtr + (uintptr_t)poolIdx * 8, &nodePtr)) continue;
                if (!SafeReadPtr(nodePtr + 0x08, &actorPtr)) continue;
                if (actorPtr == playerActor) continue;
                if (!seenActors.insert(actorPtr).second) continue;

                uint16_t flags = 0;
                if (!SafeReadT(actorPtr + 0x5E, &flags) || (flags & 0x14u) == 0) continue;

                uintptr_t eq = GetEquipComp(actorPtr);
                if (!eq) continue;
                outStats.totalActorsInTable++;

                uint32_t charKey = 0;
                if (!GetActorCharKey(base, rv, fnStaticInfo, actorPtr, &charKey)) continue;
                if (excludedSet.count(charKey)) continue;

                ObservedNpc npc{};
                npc.actor     = actorPtr;
                npc.equipComp = eq;
                npc.actorKey  = actorKey;
                npc.charKey   = charKey;

                auto it = rosterMap.find(charKey);
                if (it != rosterMap.end()) {
                    npc.group  = it->second->group;
                    npc.female = kCampGroups[npc.group].female;
                    npc.label  = it->second->label;
                    outStats.matchedCampNpcs++;
                    if (npc.group >= 0 && npc.group < kGrpCount)
                        outStats.perGroupLoaded[npc.group]++;
                } else {
                    const char* nm = LookupCharName(charKey);
                    if (LooksNonHumanoid(nm)) continue;
                    npc.group  = -1;
                    npc.female = (nm && (strncmp(nm, "NHW_", 4) == 0 || strncmp(nm, "PHW_", 4) == 0));
                    if (nm) npc.label = nm;
                    else { char tmp[32]; snprintf(tmp, sizeof(tmp), "NPC #%u", charKey); npc.label = tmp; }
                }
                outStats.nearbyWorldNpcs++;
                outNpcs.push_back(std::move(npc));
            }
        }
    }
}

} // namespace eng
