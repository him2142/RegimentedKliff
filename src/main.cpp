#include <windows.h>
#include <MinHook.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <atomic>
#include <algorithm>
#include "roster_data.h"
#include "armor_catalog.h"
#include "engine.h"
#include "menu_ui.h"

namespace {

HMODULE g_selfMod = nullptr;
uintptr_t g_base = 0;
const eng::BuildRvas* g_rv = nullptr;
bool g_isNov30 = true;
std::atomic<bool> g_mhInitialized{false};
std::string g_dir;
CRITICAL_SECTION g_lock;

eng::VisualAdd_t    fnVisualAdd    = nullptr;
eng::VisualRemove_t fnVisualRemove = nullptr;
eng::SlotOf_t       fnSlotOf       = nullptr;
eng::ItemCtor_t     fnItemCtor     = nullptr;
eng::ItemDtor_t     fnItemDtor     = nullptr;
eng::StaticInfo_t   fnStaticInfo   = nullptr;
eng::MoveUpdate_t   oMoveUpdate    = nullptr;
eng::ChangeDeco_t   oChangeDeco    = nullptr;

std::unordered_map<uint32_t, const CampNpcEntry*> g_rosterMap;
std::unordered_set<uint32_t> g_excludedSet;

// Presets (protected by g_lock):
// 1. Per-group Greymane Camp presets
ui::GroupPreset g_presets[kGrpCount];
// 2. Global "All Nearby World NPCs" preset
ui::GroupPreset g_worldAllPreset;
// 3. Per-NPC individual presets (by charKey — works for ANY NPC in the entire game!)
std::unordered_map<uint32_t, ui::GroupPreset> g_npcPresets;

uint64_t g_presetGen = 1;
std::atomic<bool> g_forceRescan{true};
uint32_t g_lastTableElemCount = 0;

struct AppliedState {
    uint32_t actorKey = 0;
    uint32_t charKey = 0;
    uintptr_t equipComp = 0;
    uint64_t  gen = 0;
    ULONGLONG nextRetryMs = 0;
    int32_t   shown[ui::kSlotCount] = { -1, -1, -1, -1, -1 };
};
std::unordered_map<uintptr_t, AppliedState> g_applied;

// 3.0.0 live preview (protected by g_lock): one loaded actor shows the highlighted piece in one slot.
struct PreviewState {
    bool on = false; int target = 0; uint32_t key = 0; int slot = -1; int32_t idx = -1;
    uintptr_t actor = 0; uint32_t actorKey = 0; std::string label;
};
PreviewState g_preview;
uint64_t g_previewGen = 0;
struct SeenNpc { uintptr_t actor; uint32_t actorKey, charKey; int group; std::string label; };
std::vector<SeenNpc> g_seen;   // last scan, for choosing the preview NPC

// Snapshot of nearby loaded NPCs for the UI tab (protected by g_lock)
std::vector<ui::NearbyNpcInfo> g_nearbyUi;
eng::ScanStats g_lastStats{};
char g_engStatus[256] = "Waiting for game tick...";

void Log(const char* fmt, ...) {
    char line[512]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    FILE* f = nullptr;
    if (fopen_s(&f, (g_dir + "RegimentedKliff.log").c_str(), "a") == 0 && f) {
        fprintf(f, "[%llu] %s\n", (unsigned long long)GetTickCount64(), line);
        fclose(f);
    }
}

std::string IniPath() { return g_dir + "RegimentedKliff.ini"; }

bool PresetHasAny(const ui::GroupPreset& p) {
    for (int s = 0; s < ui::kSlotCount; ++s)
        if (p.itemIdx[s] >= 0 || p.itemIdx[s] == ui::kSlotForceVanilla) return true;
    return false;
}

void LoadIni() {
    std::string ini = IniPath();
    EnterCriticalSection(&g_lock);
    for (int g = 0; g < kGrpCount; ++g) {
        char sec[64]; snprintf(sec, sizeof(sec), "Group.%s", kCampGroups[g].id);
        for (int s = 0; s < ui::kSlotCount; ++s)
            g_presets[g].itemIdx[s] = (int32_t)GetPrivateProfileIntA(sec, ui::kSlotNames[s], -1, ini.c_str());
    }
    for (int s = 0; s < ui::kSlotCount; ++s)
        g_worldAllPreset.itemIdx[s] = (int32_t)GetPrivateProfileIntA("World.AllNearby", ui::kSlotNames[s], -1, ini.c_str());

    // Load all [NPC.<charKey>] sections
    g_npcPresets.clear();
    std::vector<char> secs(65536, 0);
    DWORD got = GetPrivateProfileSectionNamesA(secs.data(), (DWORD)secs.size(), ini.c_str());
    for (const char* p = secs.data(); p < secs.data() + got && *p; p += strlen(p) + 1) {
        if (strncmp(p, "NPC.", 4) == 0) {
            uint32_t key = (uint32_t)strtoul(p + 4, nullptr, 10);
            if (!key) continue;
            ui::GroupPreset gp{};
            for (int s = 0; s < ui::kSlotCount; ++s)
                gp.itemIdx[s] = (int32_t)GetPrivateProfileIntA(p, ui::kSlotNames[s], -1, ini.c_str());
            if (PresetHasAny(gp)) g_npcPresets[key] = gp;
        }
    }
    ++g_presetGen;
    LeaveCriticalSection(&g_lock);
}

void SaveIni() {
    std::string ini = IniPath();
    EnterCriticalSection(&g_lock);
    for (int g = 0; g < kGrpCount; ++g) {
        char sec[64]; snprintf(sec, sizeof(sec), "Group.%s", kCampGroups[g].id);
        for (int s = 0; s < ui::kSlotCount; ++s) {
            char val[32]; snprintf(val, sizeof(val), "%d", g_presets[g].itemIdx[s]);
            WritePrivateProfileStringA(sec, ui::kSlotNames[s], val, ini.c_str());
        }
    }
    for (int s = 0; s < ui::kSlotCount; ++s) {
        char val[32]; snprintf(val, sizeof(val), "%d", g_worldAllPreset.itemIdx[s]);
        WritePrivateProfileStringA("World.AllNearby", ui::kSlotNames[s], val, ini.c_str());
    }
    for (const auto& kv : g_npcPresets) {
        char sec[64]; snprintf(sec, sizeof(sec), "NPC.%u", kv.first);
        if (!PresetHasAny(kv.second)) {
            WritePrivateProfileStringA(sec, nullptr, nullptr, ini.c_str());
        } else {
            for (int s = 0; s < ui::kSlotCount; ++s) {
                char val[32]; snprintf(val, sizeof(val), "%d", kv.second.itemIdx[s]);
                WritePrivateProfileStringA(sec, ui::kSlotNames[s], val, ini.c_str());
            }
        }
    }
    LeaveCriticalSection(&g_lock);
}

bool TargetIncludesCampGroup(int targetId, int groupId) {
    if (targetId == 0) return true;
    if (targetId == 9) return (groupId == kGrpResidentsMale || groupId == kGrpWorkers);
    if (targetId == 5) return (groupId == kGrpWomenNamed || groupId == kGrpSoldiersFemale);
    return (targetId - 3) == groupId;
}

alignas(16) uint8_t g_itemDataBuf[0x400];

bool SafeVisualAdd(uintptr_t actor, uintptr_t equipComp, uint16_t itemIdx) {
    if (!fnVisualAdd || !fnItemCtor || !fnItemDtor || eng::GetEquipComp(actor) != equipComp) return false;
    eng::VisItem vis{}; eng::MakeVisItem(&vis, itemIdx);
    __try {
        memset(g_itemDataBuf, 0, sizeof(g_itemDataBuf));
        void* d = fnItemCtor(g_itemDataBuf);
        fnVisualAdd((void*)equipComp, &vis, d);
        fnItemDtor(g_itemDataBuf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool SafeVisualRemove(uintptr_t actor, uintptr_t equipComp, uint16_t itemIdx) {
    if (!fnVisualRemove || eng::GetEquipComp(actor) != equipComp) return false;
    eng::VisItem vis{}; eng::MakeVisItem(&vis, itemIdx);
    __try { fnVisualRemove((void*)equipComp, &vis); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

uint16_t SafeSlotOf(uintptr_t equipComp, uint16_t itemIdx) {
    if (!fnSlotOf) return 0xFFFFu;
    __try { return fnSlotOf((void*)equipComp, itemIdx); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0xFFFFu; }
}

void GameThreadSyncNpcs() {
    static ULONGLONG lastCheck = 0;
    static ULONGLONG lastFullScan = 0;
    ULONGLONG now = GetTickCount64();
    bool force = g_forceRescan.exchange(false);
    // Discovery requests must never create an unbounded equipment loop.
    // Keep at least 50 ms between batches, including pending work and explicit rescans.
    if ((now - lastCheck) < 50) { if (force) g_forceRescan.store(true); return; }
    if (!force && (now - lastCheck) < 1000) return;
    lastCheck = now;

    // Fast idle check: skip bucket walk only if actor count is unchanged AND a periodic 3s sweep isn't due.
    // The 3s periodic sweep guarantees newly streamed NPCs are never missed even when elemCount stays equal (1 despawn + 1 spawn).
    uint32_t curElemCount = eng::PeekActorTableCount(g_base, *g_rv);
    bool periodicDue = (now - lastFullScan) >= 3000;
    if (!force && !ui::IsOpen() && !periodicDue && curElemCount == g_lastTableElemCount && curElemCount > 0) return;
    g_lastTableElemCount = curElemCount;
    lastFullScan = now;

    std::vector<eng::ObservedNpc> npcs;
    eng::ScanStats stats{};
    eng::ScanAllLoadedNpcs(g_base, *g_rv, fnStaticInfo, g_rosterMap, g_excludedSet, npcs, stats);

    ui::GroupPreset snapGrp[kGrpCount];
    ui::GroupPreset snapWorld;
    std::unordered_map<uint32_t, ui::GroupPreset> snapNpc;
    uint64_t gen = 0;
    EnterCriticalSection(&g_lock);
    memcpy(snapGrp, g_presets, sizeof(snapGrp));
    snapWorld = g_worldAllPreset;
    snapNpc = g_npcPresets;
    gen = g_presetGen ^ (g_previewGen << 40);
    g_lastStats = stats;
    PreviewState snapPreview = g_preview;
    g_seen.clear();
    for (const auto& n : npcs) g_seen.push_back({n.actor, n.actorKey, n.charKey, n.group, n.label});

    // Build sorted unique Nearby NPC list for UI
    g_nearbyUi.clear();
    std::unordered_set<uint32_t> seenKeys;
    for (const auto& n : npcs) {
        if (!seenKeys.insert(n.charKey).second) continue;
        ui::NearbyNpcInfo info{};
        info.charKey = n.charKey; info.group = n.group; info.female = n.female; info.label = n.label;
        auto it = snapNpc.find(n.charKey);
        info.hasCustom = (it != snapNpc.end() && PresetHasAny(it->second));
        g_nearbyUi.push_back(std::move(info));
    }
    std::sort(g_nearbyUi.begin(), g_nearbyUi.end(), [](const ui::NearbyNpcInfo& a, const ui::NearbyNpcInfo& b) {
        if (a.hasCustom != b.hasCustom) return a.hasCustom > b.hasCustom;
        return _stricmp(a.label.c_str(), b.label.c_str()) < 0;
    });
    LeaveCriticalSection(&g_lock);

    int appliedOk = 0, skippedCompat = 0;
    int mutatedNpcsThisTick = 0;
    constexpr int kMaxNpcMutatesPerTick = 2; // pace VisualAdd/VisualRemove so MoveUpdate never stalls flight physics
    bool morePending = false;
    std::unordered_set<uintptr_t> liveSet;

    for (const auto& npc : npcs) {
        liveSet.insert(npc.actor);
        auto& st = g_applied[npc.actor];
        if (st.actorKey != npc.actorKey || st.charKey != npc.charKey || st.equipComp != npc.equipComp) {
            st = AppliedState{};
            st.actorKey = npc.actorKey; st.charKey = npc.charKey; st.equipComp = npc.equipComp;
        }
        // A rescan discovers actors; it does not invalidate successfully applied gear.
        if (st.gen == gen) continue;
        if (st.nextRetryMs != 0 && now < st.nextRetryMs) continue;
        if (mutatedNpcsThisTick >= kMaxNpcMutatesPerTick) { morePending = true; continue; }

        // Priority: Individual [NPC.<key>] > Camp [Group.<id>] > [World.AllNearby]
        // Both >= 0 (specific item) and kSlotForceVanilla (-2) override broader groups.
        ui::GroupPreset want = snapWorld;
        if (npc.group >= 0 && npc.group < kGrpCount) {
            for (int s = 0; s < ui::kSlotCount; ++s) {
                int32_t v = snapGrp[npc.group].itemIdx[s];
                if (v >= 0 || v == ui::kSlotForceVanilla) want.itemIdx[s] = v;
            }
        }
        auto itNpc = snapNpc.find(npc.charKey);
        if (itNpc != snapNpc.end()) {
            for (int s = 0; s < ui::kSlotCount; ++s) {
                int32_t v = itNpc->second.itemIdx[s];
                if (v >= 0 || v == ui::kSlotForceVanilla) want.itemIdx[s] = v;
            }
        }
        // Live preview overrides one slot on one actor only; ending it restores the saved choice.
        if (snapPreview.on && npc.actor == snapPreview.actor && npc.actorKey == snapPreview.actorKey &&
            snapPreview.slot >= 0 && snapPreview.slot < ui::kSlotCount)
            want.itemIdx[snapPreview.slot] = snapPreview.idx >= 0 ? snapPreview.idx : ui::kSlotForceVanilla;

        bool allOk = true;
        bool didMutate = false;
        for (int s = 0; s < ui::kSlotCount; ++s) {
            int32_t cur = st.shown[s];
            int32_t dst = (want.itemIdx[s] >= 0) ? want.itemIdx[s] : -1;
            if (cur == dst) continue;
            // Actors may stream out or replace components during a native equipment call.
            uint32_t currentKey = 0;
            if (eng::GetEquipComp(npc.actor) != npc.equipComp ||
                !eng::GetActorCharKey(g_base, *g_rv, fnStaticInfo, npc.actor, &currentKey) || currentKey != npc.charKey) {
                allOk = false; break;
            }
            // Check compatibility before removing an existing override.
            if (dst >= 0 && SafeSlotOf(npc.equipComp, (uint16_t)dst) == 0xFFFFu) {
                ++skippedCompat; continue;
            }

            didMutate = true;
            if (cur >= 0) {
                if (SafeVisualRemove(npc.actor, npc.equipComp, (uint16_t)cur)) {
                    st.shown[s] = -1;
                } else {
                    allOk = false;
                    continue;
                }
            }
            if (dst >= 0) {
                uint16_t slot = SafeSlotOf(npc.equipComp, (uint16_t)dst);
                if (slot != 0xFFFFu) {
                    if (SafeVisualAdd(npc.actor, npc.equipComp, (uint16_t)dst)) {
                        st.shown[s] = dst;
                        ++appliedOk;
                    } else {
                        allOk = false;
                    }
                } else {
                    ++skippedCompat;
                }
            }
        }
        if (didMutate) ++mutatedNpcsThisTick;
        if (allOk) {
            st.gen = gen;
            st.nextRetryMs = 0;
        } else {
            st.nextRetryMs = now + 2000; // automatic retry after 2s on failed VisualAdd/VisualRemove
        }
    }
    if (morePending) g_forceRescan.store(true);

    for (auto it = g_applied.begin(); it != g_applied.end(); )
        if (!liveSet.count(it->first)) it = g_applied.erase(it); else ++it;

    if (force || appliedOk > 0) {
        EnterCriticalSection(&g_lock);
        snprintf(g_engStatus, sizeof(g_engStatus), "Nearby=%d (Camp=%d) | applied=%d incompat=%d",
                 stats.nearbyWorldNpcs, stats.matchedCampNpcs, appliedOk, skippedCompat);
        LeaveCriticalSection(&g_lock);
        if (force) Log("sync: actors=%d nearby=%d camp=%d applied=%d incompat=%d",
                       stats.totalActorsInTable, stats.nearbyWorldNpcs, stats.matchedCampNpcs, appliedOk, skippedCompat);
    }
}

uint64_t HookMoveUpdate(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    static std::atomic<bool> inTick{false};
    if (!inTick.exchange(true)) {
        struct TickGuard { std::atomic<bool>& flag; ~TickGuard(){flag.store(false);} } guard{inTick};
        GameThreadSyncNpcs();
    }
    return oMoveUpdate(a1, a2, a3, a4, a5, a6, a7);
}

int* HookChangeDeco(void* srvMercComp, int* outErr, uint64_t uid, const eng::DecoEquipVector* entries) {
    static thread_local bool inFanOut = false;
    int* ret = oChangeDeco(srvMercComp, outErr, uid, entries);
    if (inFanOut || !outErr || *outErr != 0 || !srvMercComp || !entries || entries->count == 0) return ret;

    inFanOut = true;
    auto* map = (eng::MercenaryDataMap*)((uintptr_t)srvMercComp + 0x18);
    uint32_t bCnt = 0; uintptr_t bucketsPtr = 0, nodesPtr = 0;
    if (eng::SafeReadT((uintptr_t)&map->bucketCount, &bCnt) && bCnt > 0 && bCnt < 4096 &&
        eng::SafeReadPtr((uintptr_t)&map->buckets, &bucketsPtr) &&
        eng::SafeReadPtr((uintptr_t)&map->nodes, &nodesPtr)) {
        for (uint32_t b = 0; b < bCnt; ++b) {
            uint32_t cnt = 0; uintptr_t bAddr = bucketsPtr + (uintptr_t)b * 0x100;
            if (!eng::SafeReadT(bAddr, &cnt) || cnt == 0 || cnt > 31) continue;
            for (uint32_t i = 0; i < cnt; ++i) {
                uint32_t poolIdx = 0; uintptr_t nodePtr = 0; uint64_t otherUid = 0;
                if (!eng::SafeReadT(bAddr + 0x0C + (uintptr_t)i * 8, &poolIdx)) continue;
                if (!eng::SafeReadPtr(nodesPtr + (uintptr_t)poolIdx * 8, &nodePtr)) continue;
                if (!eng::SafeReadT(nodePtr + 0x08, &otherUid) || otherUid == uid || otherUid == 0xFFFFFFFFFFFFFFFFull) continue;
                int fanErr = 0; oChangeDeco(srvMercComp, &fanErr, otherUid, entries);
            }
        }
    }
    inFanOut = false;
    return ret;
}

// ---- UI Callbacks ----
void OnApplyPiece(int targetId, uint32_t singleCharKey, int slot, int32_t itemIdx) {
    EnterCriticalSection(&g_lock);
    if (targetId == -2 && singleCharKey != 0) {
        int32_t val = itemIdx;
        if (val < 0) {
            // If any broader preset covers this slot, explicitly force vanilla so it doesn't inherit!
            bool broader = (g_worldAllPreset.itemIdx[slot] >= 0);
            auto itR = g_rosterMap.find(singleCharKey);
            if (itR != g_rosterMap.end() && itR->second->group < kGrpCount && g_presets[itR->second->group].itemIdx[slot] >= 0)
                broader = true;
            val = broader ? ui::kSlotForceVanilla : ui::kSlotInherit;
        }
        g_npcPresets[singleCharKey].itemIdx[slot] = val;
    } else if (targetId == -1) {
        g_worldAllPreset.itemIdx[slot] = (itemIdx < 0) ? ui::kSlotInherit : itemIdx;
    } else {
        for (int g = 0; g < kGrpCount; ++g) {
            if (!TargetIncludesCampGroup(targetId, g)) continue;
            int32_t val = (itemIdx < 0) ? (g_worldAllPreset.itemIdx[slot] >= 0 ? ui::kSlotForceVanilla : ui::kSlotInherit) : itemIdx;
            g_presets[g].itemIdx[slot] = val;
        }
    }
    ++g_presetGen;
    LeaveCriticalSection(&g_lock);
    SaveIni();
    g_forceRescan.store(true);
    ui::SetStatus(itemIdx < 0 ? "Restored %s to vanilla." : "Applied %s.", ui::kSlotNames[slot]);
}

void OnApplySet(int targetId, uint32_t singleCharKey, const char* setPrefix) {
    if (!setPrefix || !*setPrefix) return;
    std::string pfx(setPrefix);
    std::transform(pfx.begin(), pfx.end(), pfx.begin(), [](unsigned char c) { return (char)tolower(c); });
    int32_t found[ui::kSlotCount] = { -1, -1, -1, -1, -1 };
    int matchedSlots = 0;
    for (int i = 0; i < kArmorCatalogCount; ++i) {
        int s = kArmorCatalog[i].cat;
        if (found[s] >= 0) continue;
        std::string nm(kArmorCatalog[i].name);
        std::transform(nm.begin(), nm.end(), nm.begin(), [](unsigned char c) { return (char)tolower(c); });
        if (nm.rfind(pfx, 0) == 0) { found[s] = (int32_t)GetArmorIdx(kArmorCatalog[i], g_isNov30); ++matchedSlots; }
    }
    EnterCriticalSection(&g_lock);
    auto ApplyInto = [&](ui::GroupPreset& dst) {
        for (int s = 0; s < ui::kSlotCount; ++s) if (found[s] >= 0) dst.itemIdx[s] = found[s];
    };
    if (targetId == -2 && singleCharKey != 0) ApplyInto(g_npcPresets[singleCharKey]);
    else if (targetId == -1) ApplyInto(g_worldAllPreset);
    else { for (int g = 0; g < kGrpCount; ++g) if (TargetIncludesCampGroup(targetId, g)) ApplyInto(g_presets[g]); }
    ++g_presetGen;
    LeaveCriticalSection(&g_lock);
    SaveIni();
    g_forceRescan.store(true);
    ui::SetStatus("Applied '%s' set (%d slots).", setPrefix, matchedSlots);
}

void OnResetTarget(int targetId, uint32_t singleCharKey) {
    EnterCriticalSection(&g_lock);
    if (targetId == -2 && singleCharKey != 0) {
        auto itR = g_rosterMap.find(singleCharKey);
        int campGrp = (itR != g_rosterMap.end() && itR->second->group < kGrpCount) ? (int)itR->second->group : -1;
        auto& dst = g_npcPresets[singleCharKey];
        for (int s = 0; s < ui::kSlotCount; ++s) {
            bool broader = (g_worldAllPreset.itemIdx[s] >= 0) || (campGrp >= 0 && g_presets[campGrp].itemIdx[s] >= 0);
            dst.itemIdx[s] = broader ? ui::kSlotForceVanilla : ui::kSlotInherit;
        }
    } else if (targetId == -1) {
        for (int s = 0; s < ui::kSlotCount; ++s) g_worldAllPreset.itemIdx[s] = ui::kSlotInherit;
    } else {
        for (int g = 0; g < kGrpCount; ++g) {
            if (!TargetIncludesCampGroup(targetId, g)) continue;
            for (int s = 0; s < ui::kSlotCount; ++s)
                g_presets[g].itemIdx[s] = (g_worldAllPreset.itemIdx[s] >= 0) ? ui::kSlotForceVanilla : ui::kSlotInherit;
        }
    }
    ++g_presetGen;
    LeaveCriticalSection(&g_lock);
    SaveIni();
    g_forceRescan.store(true);
    ui::SetStatus("Reset outfit to vanilla.");
}

bool TargetHasNpc(int targetId, uint32_t singleCharKey, const SeenNpc& n) {
    if (targetId == -2) return singleCharKey != 0 && n.charKey == singleCharKey;
    if (targetId == -1) return true;
    return n.group >= 0 && n.group < kGrpCount && TargetIncludesCampGroup(targetId, n.group);
}
// Keeps the same preview actor while it stays loaded and in the target; otherwise the first match of the last scan.
const SeenNpc* PickPreviewNpc(int targetId, uint32_t singleCharKey) {
    for (const auto& n : g_seen)
        if (n.actor == g_preview.actor && n.actorKey == g_preview.actorKey && TargetHasNpc(targetId, singleCharKey, n)) return &n;
    for (const auto& n : g_seen) if (TargetHasNpc(targetId, singleCharKey, n)) return &n;
    return nullptr;
}

void OnSetPreview(int targetId, uint32_t singleCharKey, int slot, int32_t itemIdx) {
    EnterCriticalSection(&g_lock);
    if (slot < 0 || slot >= ui::kSlotCount) {
        if (g_preview.on) { g_preview.on = false; ++g_previewGen; Log("preview: ended on %s", g_preview.label.c_str()); }
    } else if (const SeenNpc* n = PickPreviewNpc(targetId, singleCharKey)) {
        bool same = g_preview.on && g_preview.actor == n->actor && g_preview.slot == slot && g_preview.idx == itemIdx;
        if (!same) {
            g_preview.on = true; g_preview.target = targetId; g_preview.key = singleCharKey; g_preview.slot = slot; g_preview.idx = itemIdx;
            g_preview.actor = n->actor; g_preview.actorKey = n->actorKey; g_preview.label = n->label;
            ++g_previewGen;
        }
    }
    LeaveCriticalSection(&g_lock);
    g_forceRescan.store(true);
}

void OnGetPreviewNpc(int targetId, uint32_t singleCharKey, char* nameBuf, size_t nameLen) {
    if (!nameBuf || !nameLen) return;
    EnterCriticalSection(&g_lock);
    const SeenNpc* n = PickPreviewNpc(targetId, singleCharKey);
    strncpy_s(nameBuf, nameLen, n ? n->label.c_str() : "", _TRUNCATE);
    LeaveCriticalSection(&g_lock);
}

void OnRescanNow() { g_forceRescan.store(true); ui::SetStatus("Rescanning nearby NPCs..."); }

void OnGetPreset(int targetId, uint32_t singleCharKey, ui::GroupPreset* outPreset) {
    if (!outPreset) return;
    EnterCriticalSection(&g_lock);
    if (targetId == -2 && singleCharKey != 0) {
        auto it = g_npcPresets.find(singleCharKey);
        *outPreset = (it != g_npcPresets.end()) ? it->second : ui::GroupPreset{};
    } else if (targetId == -1) {
        *outPreset = g_worldAllPreset;
    } else {
        int g = (targetId >= 3 && targetId - 3 < kGrpCount) ? (targetId - 3) : kGrpSoldiersMale;
        *outPreset = g_presets[g];
    }
    LeaveCriticalSection(&g_lock);
}

void OnGetNearbyNpcs(std::vector<ui::NearbyNpcInfo>& outList) {
    EnterCriticalSection(&g_lock);
    outList = g_nearbyUi;
    LeaveCriticalSection(&g_lock);
}

void OnGetLiveStats(int* outTotalActors, int* outMatchedCamp, int* outNearbyWorld, int perGroupLoaded[kGrpCount], char* statusBuf, size_t statusBufLen) {
    EnterCriticalSection(&g_lock);
    if (outTotalActors) *outTotalActors = g_lastStats.totalActorsInTable;
    if (outMatchedCamp) *outMatchedCamp = g_lastStats.matchedCampNpcs;
    if (outNearbyWorld) *outNearbyWorld = g_lastStats.nearbyWorldNpcs;
    if (perGroupLoaded) memcpy(perGroupLoaded, g_lastStats.perGroupLoaded, sizeof(int) * kGrpCount);
    if (statusBuf && statusBufLen) strncpy_s(statusBuf, statusBufLen, g_engStatus, _TRUNCATE);
    LeaveCriticalSection(&g_lock);
}

DWORD WINAPI InitThread(LPVOID) {
    g_base = (uintptr_t)GetModuleHandleA(nullptr);
    char pathBuf[MAX_PATH] = {};
    GetModuleFileNameA(g_selfMod, pathBuf, MAX_PATH);
    std::string sp(pathBuf);
    size_t sl = sp.find_last_of("\\/");
    g_dir = (sl != std::string::npos) ? sp.substr(0, sl + 1) : ".\\";

    auto* dos = (const IMAGE_DOS_HEADER*)g_base;
    auto* nt  = (const IMAGE_NT_HEADERS64*)(g_base + dos->e_lfanew);
    DWORD ts  = nt->FileHeader.TimeDateStamp;
    g_rv = eng::FindBuild(ts);
    if (!g_rv) return 0;
    g_isNov30 = (ts == 0x6B0D18E9u);
    ui::SetBuildNov30(g_isNov30);

    FILE* f = nullptr;
    if (fopen_s(&f, (g_dir + "RegimentedKliff.log").c_str(), "w") == 0 && f) fclose(f);
    Log("Regimented Kliff 3.0.2 starting | build=%s (PE 0x%08X)", g_rv->name, ts);

    for (int i = 0; i < kCampNpcCount; ++i) g_rosterMap[kCampNpcs[i].key] = &kCampNpcs[i];
    for (int i = 0; i < kExcludedNpcCount; ++i) g_excludedSet.insert(kExcludedNpcKeys[i]);
    LoadIni();

    const uint8_t pVisAdd[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x4C, 0x89, 0x44, 0x24, 0x18 };
    const uint8_t pVisRem[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x18 };
    const uint8_t pSlotOf[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x70 };
    const uint8_t pMove[]   = { 0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x48, 0x89, 0x50 };
    const uint8_t pStatic[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x18 };
    const uint8_t pChange[] = { 0x4C, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44, 0x24, 0x18 };

    bool ok = eng::CheckPrologue(g_base, g_rv->visualAdd,    pVisAdd, sizeof(pVisAdd))
           && eng::CheckPrologue(g_base, g_rv->visualRemove, pVisRem, sizeof(pVisRem))
           && eng::CheckPrologue(g_base, g_rv->slotOf,       pSlotOf, sizeof(pSlotOf))
           && eng::CheckPrologueOrDetoured(g_base, g_rv->moveUpdate, pMove, sizeof(pMove))
           && eng::CheckPrologue(g_base, g_rv->staticInfo,   pStatic, sizeof(pStatic))
           && eng::CheckPrologueOrDetoured(g_base, g_rv->changeDeco, pChange, sizeof(pChange));
    if (!ok) { Log("ERROR: Prologue check failed for build %s; skipping hooks.", g_rv->name); return 0; }

    fnVisualAdd    = (eng::VisualAdd_t)(g_base + g_rv->visualAdd);
    fnVisualRemove = (eng::VisualRemove_t)(g_base + g_rv->visualRemove);
    fnSlotOf       = (eng::SlotOf_t)(g_base + g_rv->slotOf);
    fnItemCtor     = (eng::ItemCtor_t)(g_base + g_rv->itemCtor);
    fnItemDtor     = (eng::ItemDtor_t)(g_base + g_rv->itemDtor);
    fnStaticInfo   = (eng::StaticInfo_t)(g_base + g_rv->staticInfo);

    MH_STATUS mhInit = MH_Initialize();
    if (mhInit != MH_OK) { Log("ERROR: MH_Initialize failed (%d)", (int)mhInit); return 0; }
    g_mhInitialized.store(true);
    MH_STATUS s1 = MH_CreateHook((void*)(g_base + g_rv->moveUpdate), (void*)&HookMoveUpdate, (void**)&oMoveUpdate);
    MH_STATUS s2 = MH_CreateHook((void*)(g_base + g_rv->changeDeco), (void*)&HookChangeDeco, (void**)&oChangeDeco);
    MH_STATUS s3 = (s1 == MH_OK && s2 == MH_OK) ? MH_EnableHook(MH_ALL_HOOKS) : MH_ERROR_NOT_CREATED;
    if (s1 != MH_OK || s2 != MH_OK || s3 != MH_OK) {
        Log("ERROR: MinHook setup failed (move=%d, deco=%d, enable=%d); aborting.", (int)s1, (int)s2, (int)s3);
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
        g_mhInitialized.store(false);
        return 0;
    }
    Log("Hooks enabled (MoveUpdate=+0x%llX, ChangeDeco=+0x%llX); Worldwide NPC + Camp Outfitter ready (F8 or LB+D-Left).",
        (unsigned long long)g_rv->moveUpdate, (unsigned long long)g_rv->changeDeco);

    ui::MenuCallbacks cb{};
    cb.onApplyPiece  = OnApplyPiece;
    cb.onApplySet    = OnApplySet;
    cb.onResetTarget = OnResetTarget;
    cb.onRescanNow   = OnRescanNow;
    cb.getPreset     = OnGetPreset;
    cb.getNearbyNpcs = OnGetNearbyNpcs;
    cb.getLiveStats  = OnGetLiveStats;
    cb.setPreview    = OnSetPreview;
    cb.getPreviewNpc = OnGetPreviewNpc;
    ui::Start(cb);
    return 0;
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_selfMod = hInst;
        DisableThreadLibraryCalls(hInst);
        InitializeCriticalSection(&g_lock);
        HANDLE h = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    } else if (reason == DLL_PROCESS_DETACH) {
        // Never block (WaitForSingleObject) inside DllMain (loader-lock deadlock).
        // On process exit (lpReserved != nullptr), let the OS reclaim threads/resources safely.
        ui::RequestStopAsync();
        if (lpReserved == nullptr && g_mhInitialized.exchange(false)) {
            MH_DisableHook(MH_ALL_HOOKS);
            MH_Uninitialize();
        }
    }
    return TRUE;
}
