// Regimented Kliff menu in the Winged Kliff / Angels and Demons reference layout:
// centred Cinzel tabs, a left settings tile, an angled side list, an item icon card and the hint bar.
#include "rk_ui.h"
#include "ui_common.h"
#include "armor_catalog.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

using namespace uic;
using namespace wui;

namespace rkui {
namespace {

struct Tab { int mode; const char* label; const char* title; const char* desc; };
// mode: -2 one nearby NPC, -1 every loaded NPC, 0 whole Greymane camp, 3..9 camp groups (kept from 2.2.6)
const Tab kTabs[] = {
    {-2, "NEARBY NPC",   "Nearby NPCs",   "Choose a loaded NPC to dress. Browsing names changes nothing."},
    {-1, "ALL NEARBY",   "All nearby",    "Every loaded humanoid NPC around Kliff, in any town, camp or road."},
    { 0, "CAMP",         "Greymane camp", "All 143 Greymane camp NPCs."},
    { 3, "INNER CIRCLE", "Inner circle",  "Yann, Duane, Shane and Oongka."},
    { 4, "NAIRAH",       "Nairah",        "Nairah of the inner circle."},
    { 5, "WOMEN",        "Camp women",    "Matilda, Evelyn and Joan, with the women of the camp guard."},
    { 7, "SOLDIERS",     "Soldiers",      "Greymane soldiers and guards."},
    { 9, "RESIDENTS",    "Residents",     "Camp residents, craftsmen and workers."},
};
constexpr int kTabN = int(sizeof kTabs / sizeof kTabs[0]);
const char* const kSlotNames[kSlots] = {"Head", "Chest", "Hands", "Feet", "Cloak"};

enum RowKind { kRowSlot, kRowSet, kRowReset, kRowRescan, kRowNpc };
struct Row { std::string name, value; RowKind kind; int id; };

struct State {
    int tab = 0, row[kTabN] = {}, leftTop = 0;
    int tile = 0;                         // 0 left, 1 armour list
    int listSlot = -1, listRow = 0, listTop = 0;
    std::string filter, npcFilter;
    uint32_t npcKey = 0; std::string npcName;
    int npcRow = 0;
    float rootTimer = 9, childTimer = 9, settle = 0, dt = 1.f / 60, underline = -1, underlineW = 0;
    float repeat[4] = {};
    unsigned prev = ~0u; bool lt = true, rt = true, keyboard = false;
    int previewSlot = -1; int32_t previewIdx = 0; bool previewSent = false;
    bool iconShown = false; float ix = 0, iy = 0, iw = 0, ih = 0;
} st;

int Mode() { return kTabs[st.tab].mode; }
bool Browsing() { return Mode() == -2 && st.npcKey == 0; }
bool Single() { return Mode() == -2 && st.npcKey != 0; }

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

std::vector<int> Filtered(int slot) {
    std::vector<int> out; std::string q = Lower(st.filter);
    for (int i = 0; i < kArmorCatalogCount; ++i) {
        if (kArmorCatalog[i].cat != slot) continue;
        if (!q.empty() && Lower(kArmorCatalog[i].name).find(q) == std::string::npos) continue;
        out.push_back(i);
    }
    return out;
}
std::vector<int> NpcFiltered(const View& v) {
    std::vector<int> out; if (!v.nearby) return out;
    std::string q = Lower(st.npcFilter);
    for (int i = 0; i < (int)v.nearby->size(); ++i)
        if (q.empty() || Lower((*v.nearby)[i].label).find(q) != std::string::npos) out.push_back(i);
    return out;
}

std::string SetPrefix(const char* name) {
    std::string s = name ? name : "";
    static const char* const kSuffixes[] = {" Plate Armor", " Leather Armor", " Cloth Armor", " Chain Mail", " Armor", " Helm",
        " Helmet", " Hood", " Hat", " Cap", " Circlet", " Crown", " Mask", " Headband", " Gloves", " Glove", " Gauntlets",
        " Gauntlet", " Vambraces", " Bracers", " Boots", " Boot", " Shoes", " Greaves", " Sabatons", " Sandals", " Cloak",
        " Cape", " Mantle", " Coat", " Tunic", " Robe", " Garb", " Attire", " Uniform", " Jerkin"};
    for (const char* suf : kSuffixes) {
        size_t n = strlen(suf);
        if (s.size() > n + 2 && Lower(s.substr(s.size() - n)) == Lower(suf)) { s.resize(s.size() - n); break; }
    }
    return s;
}

// ---- reference-layout drawing (same metrics as wings_ui_reference.inc) ----
std::string Fit(ImFont* f, const std::string& text, float width) {
    std::string s = text;
    if (TextRawW(f, s.c_str()) <= width) return s;
    while (!s.empty() && TextRawW(f, (s + "...").c_str()) > width) s.pop_back();
    return s + "...";
}
void Wrapped(ImDrawList* dl, ImFont* f, float x, float& y, float width, ImU32 col, const std::string& text) {
    const char* p = text.c_str();
    while (*p) {
        const char* end = f->CalcWordWrapPositionA(1.f, p, p + strlen(p), width);
        if (end == p) ++end;
        std::string line(p, end); TextRaw(dl, f, x, y, col, line.c_str(), false);
        y += f->FontSize * 1.5f; p = end; while (*p == ' ') ++p;
    }
}
float WrappedH(ImFont* f, const std::string& text, float width) {
    float h = 0; const char* p = text.c_str();
    while (*p) { const char* end = f->CalcWordWrapPositionA(1, p, p + strlen(p), width); if (end == p) ++end; h += f->FontSize * 1.5f; p = end; while (*p == ' ') ++p; }
    return h;
}
float Ease(float t) { t = std::max(0.f, std::min(1.f, t)); return 1.f - (1.f - t) * (1.f - t) * (1.f - t); }
void Unfold(ImDrawList* dl, int first, ImVec2 a, ImVec2 b, float timer) {
    float t = timer / .46f; if (t >= 1) return;
    float sx = Ease(t / .35f), sy = .006f + .994f * Ease((t - .35f) / .65f), cx = (a.x + b.x) / 2, cy = (a.y + b.y) / 2;
    for (int i = first; i < dl->VtxBuffer.Size; ++i) {
        auto& p = dl->VtxBuffer[i]; p.pos.x = cx + (p.pos.x - cx) * sx; p.pos.y = cy + (p.pos.y - cy) * sy;
        p.col = Alpha(p.col, Ease(t / .35f));
    }
}
void Panel(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    dl->AddRectFilled(V(a.x + 5 * S, a.y + 8 * S), V(b.x + 5 * S, b.y + 8 * S), IM_COL32(0, 0, 0, 95), 4 * S);
    MirrorPanel(dl, a, b);
    dl->AddRect(a, b, IM_COL32(160, 160, 160, 65), 4 * S);
}
void Tabs(ImDrawList* dl, float W) {
    ImFont* f = F.tab ? F.tab : F.body;
    float sp = 3.2f * S, pad = 30 * S, widths[kTabN], total = 0;
    for (int pass = 0; pass < 2; ++pass) {           // shrink spacing if eight tabs don't fit
        total = 0;
        for (int i = 0; i < kTabN; ++i) { widths[i] = SpacedW(f, kTabs[i].label, sp) + pad; total += widths[i] + (i ? 6 * S : 0); }
        if (total < W - 260 * S) break;
        sp = 1.6f * S; pad = 18 * S;
    }
    float x = 118 * S, y = 50 * S;   // left-aligned so the tabs stay clear of the game's camp icons (top right)
    Glyph(dl, st.keyboard ? "Shift+Tab" : "LB", x - 62 * S, y + 12 * S);
    for (int i = 0; i < kTabN; ++i) {
        Spaced(dl, f, x + pad / 2, y, i == st.tab ? kText : kTextFaint, kTabs[i].label, sp);
        if (i == st.tab) {
            float tx = x + pad / 2, tw = widths[i] - pad;
            if (st.underline < 0) { st.underline = tx; st.underlineW = tw; }
            float k = 1 - expf(-st.dt * 18); st.underline += (tx - st.underline) * k; st.underlineW += (tw - st.underlineW) * k;
        }
        x += widths[i] + 6 * S;
    }
    dl->AddRectFilled(V(st.underline, 86 * S), V(st.underline + st.underlineW, 88 * S), kGold);
    Glyph(dl, st.keyboard ? "Tab" : "RB", x + 20 * S, y + 12 * S);
}
void Rows(ImDrawList* dl, float x, float y, float width, float bottom, const std::vector<Row>& rows, int current, int& top,
          bool focus, float valueW, float rowH = 44.f) {
    if (rows.empty()) return;
    const float rh = rowH * S;
    int visible = std::max(1, std::min((int)rows.size(), (int)((bottom - y) / rh)));
    current = std::max(0, std::min(current, (int)rows.size() - 1));
    if (current < top) top = current;
    if (current >= top + visible) top = current - visible + 1;
    top = std::max(0, std::min(top, (int)rows.size() - visible));
    dl->PushClipRect(V(x + 12 * S, y), V(x + width - 12 * S, bottom), true);
    for (int i = 0; i < visible; ++i) {
        int index = top + i; float yy = y + i * rh; bool sel = index == current;
        if (sel) {
            dl->AddRectFilled(V(x + 12 * S, yy), V(x + width - 12 * S, yy + rh), IM_COL32(201, 164, 92, focus ? 25 : 7), 3 * S);
            dl->AddRect(V(x + 12 * S, yy), V(x + width - 12 * S, yy + rh), focus ? kGold : IM_COL32(120, 120, 120, 100), 3 * S);
        }
        const Row& r = rows[index];
        std::string value = Fit(F.small, r.value, valueW * S);
        float avail = width - 56 * S - (value.empty() ? 0 : TextRawW(F.small, value.c_str()) + 16 * S);
        std::string label = Fit(F.body, r.name, avail);
        TextRaw(dl, F.body, x + 28 * S, yy + (rh - F.body->FontSize) * .5f, sel ? kText : kTextDim, label.c_str(), false);
        ImU32 vc = r.value == "Equipped" || r.value == "Custom" ? kGold : kTextFaint;
        TextRaw(dl, F.small, x + width - 28 * S - TextRawW(F.small, value.c_str()), yy + (rh - F.small->FontSize) * .5f, vc, value.c_str(), false);
    }
    if ((int)rows.size() > visible) {
        float range = visible * rh, barY = y + range * top / rows.size();
        dl->AddRectFilled(V(x + width - 7 * S, barY), V(x + width - 4 * S, barY + range * visible / rows.size()), kGoldSoft, 2 * S);
    }
    dl->PopClipRect();
}
float FooterH(const std::string& sel, const std::string& desc, const std::string& ins, float w) {
    return 18 * S + WrappedH(F.body, sel, w) + 6 * S + WrappedH(F.small, desc, w) + 12 * S + WrappedH(F.small, ins, w) + 18 * S;
}
void Footer(ImDrawList* dl, float x, float y, float w, const std::string& sel, const std::string& desc, const std::string& ins) {
    dl->AddLine(V(x, y), V(x + w, y), IM_COL32(160, 160, 160, 45)); y += 14 * S;
    Wrapped(dl, F.body, x, y, w, kText, sel); y += 6 * S;
    Wrapped(dl, F.small, x, y, w, kTextDim, desc); y += 12 * S;
    Wrapped(dl, F.small, x, y, w, kTextFaint, ins);
}

// ---- rows ----
std::string SlotValue(const View& v, int slot) {
    if (v.slotMixed[slot]) return "Mixed";
    int32_t idx = v.slotItem[slot];
    if (idx == kForceVanilla) return "Original (forced)";
    if (idx < 0) return "Original";
    return ItemName(idx, v.nov30);
}
std::vector<Row> LeftRows(const View& v) {
    std::vector<Row> rows;
    if (Browsing()) {
        for (int i : NpcFiltered(v)) { const Npc& n = (*v.nearby)[i]; rows.push_back({n.label, n.custom ? "Custom" : "", kRowNpc, i}); }
        if (rows.empty()) rows.push_back({"No loaded NPCs found", "", kRowRescan, 0});
        else rows.push_back({"Rescan nearby NPCs", "", kRowRescan, 0});
        return rows;
    }
    for (int s = 0; s < kSlots; ++s) rows.push_back({kSlotNames[s], SlotValue(v, s), kRowSlot, s});
    rows.push_back({"Apply matching set", "", kRowSet, 0});
    rows.push_back({"Reset outfit", "", kRowReset, 0});
    rows.push_back({"Rescan nearby NPCs", "", kRowRescan, 0});
    return rows;
}
std::string RowDesc(const Row& r, const View& v) {
    switch (r.kind) {
    case kRowSlot: return std::string("Choose the ") + Lower(kSlotNames[r.id]) + " piece for this target. Choices save automatically. Original restores the NPC's own gear.";
    case kRowSet: return "Fill the other slots with pieces from the same set as the current Chest (or another chosen piece).";
    case kRowReset: return "Restore the target's own outfit in all five slots.";
    case kRowRescan: return "Look again for loaded NPCs and re-apply saved outfits.";
    case kRowNpc: return std::string("Edit ") + r.name + "'s outfit. Changes apply to this NPC only.";
    }
    (void)v; return "";
}
std::string RowIns(const Row& r) {
    if (r.kind == kRowSlot) return st.keyboard ? "Enter: open list. ] : list. Up/down: browse." : "A: open list. RT: focus list. Up/down: browse.";
    if (r.kind == kRowNpc) return st.keyboard ? "Type to filter. Enter: edit outfit. Tab: group." : "A: edit outfit. LB / RB: group.";
    return st.keyboard ? "Enter: apply. Tab: group." : "A: apply. X: reset. Y: matching set. LB / RB: group.";
}
std::vector<Row> ListRows(const View& v, std::vector<int>& items) {
    items = Filtered(st.listSlot);
    std::vector<Row> rows;
    int32_t cur = v.slotItem[st.listSlot];
    rows.push_back({"Original (NPC's own gear)", cur < 0 && !v.slotMixed[st.listSlot] ? "Equipped" : "", kRowSlot, -1});
    for (int i : items) {
        int32_t idx = GetArmorIdx(kArmorCatalog[i], v.nov30);
        rows.push_back({kArmorCatalog[i].name, idx == cur ? "Equipped" : "", kRowSlot, i});
    }
    return rows;
}

void CloseList(Out& o) {
    if (st.previewSent) o.endPreview = true;
    st.previewSent = false; st.previewSlot = -1;
    st.listSlot = -1; st.tile = 0; st.listRow = 0; st.listTop = 0; st.filter.clear();
}
void OpenList(int slot, const View& v) {
    st.listSlot = slot; st.tile = 1; st.childTimer = 0; st.filter.clear(); st.listTop = 0; st.settle = 0;
    std::vector<int> items; auto rows = ListRows(v, items); st.listRow = 0;
    for (int i = 0; i < (int)rows.size(); ++i) if (rows[i].value == "Equipped") { st.listRow = i; break; }
}
void SetTab(int t, Out& o) {
    t = (t + kTabN) % kTabN; if (t == st.tab) return;
    CloseList(o); st.tab = t; st.npcKey = 0; st.npcFilter.clear(); st.rootTimer = 0; st.leftTop = 0;
}

} // namespace

const char* ItemName(int32_t idx, bool nov30) {
    if (idx == kForceVanilla) return "Original (forced)";
    if (idx < 0) return "Original";
    for (int i = 0; i < kArmorCatalogCount; ++i) if ((int32_t)GetArmorIdx(kArmorCatalog[i], nov30) == idx) return kArmorCatalog[i].name;
    static char tmp[32]; snprintf(tmp, sizeof tmp, "Item #%d", idx); return tmp;
}

void OnOpen() {
    st.tile = 0; st.listSlot = -1; st.filter.clear(); st.rootTimer = 0; st.childTimer = 9; st.prev = ~0u; st.lt = st.rt = true;
    st.previewSent = false; st.previewSlot = -1; std::fill(std::begin(st.repeat), std::end(st.repeat), 0.f);
}
void CurrentTarget(int* mode, uint32_t* key) { *mode = Mode(); *key = Single() ? st.npcKey : 0; }
bool IconRect(float* x, float* y, float* w, float* h) {
    if (!st.iconShown) return false; *x = st.ix; *y = st.iy; *w = st.iw; *h = st.ih; return true;
}

Out Frame(const Input& in, const TextInput& text, const View& v, ImDrawList* dl, float W, float H) {
    Out o; st.dt = in.dt > 0 ? in.dt : 1.f / 60; st.keyboard = in.keyboard; st.iconShown = false;
    unsigned held = in.down;
    if (in.ly > .55f) held |= kUp;
    if (in.ly < -.55f) held |= kDown;
    unsigned pressed = held & ~st.prev, nav = pressed & (kUp | kDown | kLeft | kRight);
    const unsigned dirs[] = {kUp, kDown, kLeft, kRight};
    for (int d = 0; d < 4; ++d) {
        if (held & dirs[d]) { float old = st.repeat[d]; st.repeat[d] += st.dt; if (st.repeat[d] > .36f && (int)((old - .36f) / .07f) != (int)((st.repeat[d] - .36f) / .07f)) nav |= dirs[d]; }
        else st.repeat[d] = 0;
    }
    bool lt = in.lt > .6f, rt = in.rt > .6f;
    int pageDir = (pressed & (kRB | kPageNext) ? 1 : 0) - (pressed & (kLB | kPagePrev) ? 1 : 0);
    bool left = (lt && !st.lt) || (pressed & kTileLeft), right = (rt && !st.rt) || (pressed & kTileRight);
    st.prev = held; st.lt = lt; st.rt = rt;

    // typing filters the open list (armour) or the NPC list
    std::string* filter = st.listSlot >= 0 && st.tile == 1 ? &st.filter : Browsing() ? &st.npcFilter : nullptr;
    if (filter) {
        bool changed = false;
        for (int i = 0; i < text.backspaces && !filter->empty(); ++i) { filter->pop_back(); changed = true; }
        for (char c : text.typed) if (c >= 32 && c < 127 && filter->size() < 32) { filter->push_back(c); changed = true; }
        if (changed) { if (filter == &st.filter) { st.listRow = 0; st.listTop = 0; st.settle = 0; } else { st.row[st.tab] = 0; st.leftTop = 0; } }
    }

    if (pageDir) { SetTab(st.tab + pageDir, o); nav = pressed = 0; }
    else if (left != right) { st.tile = right && st.listSlot >= 0 ? 1 : 0; nav = pressed = 0; }
    if (pressed & kB) {
        if (st.listSlot >= 0) CloseList(o);
        else if (Single()) { st.npcKey = 0; st.rootTimer = 0; }
        else o.close = true;
        pressed = nav = 0;
    }
    CurrentTarget(&o.mode, &o.npcKey);

    auto rows = LeftRows(v); int& row = st.row[st.tab];
    row = std::max(0, std::min(row, (int)rows.size() - 1));
    if (st.tile == 0) {
        int before = row;
        if (nav & kUp) row = (row + (int)rows.size() - 1) % rows.size();
        if (nav & kDown) row = (row + 1) % rows.size();
        if (Browsing() && (nav & (kLeft | kRight))) row = std::max(0, std::min((int)rows.size() - 1, row + (nav & kRight ? 10 : -10)));
        if (before != row && st.listSlot >= 0) CloseList(o);
        const Row& r = rows[row];
        if (pressed & kA) {
            if (r.kind == kRowSlot) OpenList(r.id, v);
            else if (r.kind == kRowNpc) { const Npc& n = (*v.nearby)[r.id]; st.npcKey = n.key; st.npcName = n.label; st.rootTimer = 0; st.row[st.tab] = 1; st.npcFilter.clear(); }
            else if (r.kind == kRowRescan) o.rescan = true;
            else if (r.kind == kRowReset) o.reset = true;
            else if (r.kind == kRowSet) {
                for (int s : {1, 0, 2, 3, 4}) if (v.slotItem[s] >= 0) { o.applySet = SetPrefix(ItemName(v.slotItem[s], v.nov30)); break; }
            }
        }
        if (!Browsing() && (pressed & kX)) o.reset = true;
        if (!Browsing() && (pressed & kY)) for (int s : {1, 0, 2, 3, 4}) if (v.slotItem[s] >= 0) { o.applySet = SetPrefix(ItemName(v.slotItem[s], v.nov30)); break; }
    }
    CurrentTarget(&o.mode, &o.npcKey);

    // armour list
    std::vector<int> items; std::vector<Row> list;
    if (st.listSlot >= 0) {
        list = ListRows(v, items);
        st.listRow = std::max(0, std::min(st.listRow, (int)list.size() - 1));
        if (st.tile == 1) {
            int before = st.listRow;
            if (nav & kUp) st.listRow = (st.listRow + (int)list.size() - 1) % list.size();
            if (nav & kDown) st.listRow = (st.listRow + 1) % list.size();
            if (nav & kLeft) st.listRow = std::max(0, st.listRow - 10);
            if (nav & kRight) st.listRow = std::min((int)list.size() - 1, st.listRow + 10);
            if (before != st.listRow) st.settle = 0;
            const Row& r = list[st.listRow];
            if (pressed & kA) { o.applySlot = st.listSlot; o.applyIdx = r.id < 0 ? kInherit : (int32_t)GetArmorIdx(kArmorCatalog[r.id], v.nov30); st.previewSent = false; }
            if ((pressed & kY) && r.id >= 0) o.applySet = SetPrefix(kArmorCatalog[r.id].name);
        }
        st.settle += st.dt;
        // live preview: one NPC, after the highlight has rested for a quarter second. Head is held back.
        const Row& r = list[st.listRow];
        int32_t want = r.id < 0 ? kInherit : (int32_t)GetArmorIdx(kArmorCatalog[r.id], v.nov30);
        bool canPreview = st.listSlot != 0 && !v.previewNpc.empty();
        if (canPreview && st.settle >= .25f && o.applySlot < 0 && (!st.previewSent || st.previewIdx != want || st.previewSlot != st.listSlot)) {
            o.previewSlot = st.listSlot; o.previewIdx = want; st.previewSent = true; st.previewSlot = st.listSlot; st.previewIdx = want;
        }
        if (r.id >= 0 && v.icons) o.iconItemKey = kArmorCatalog[r.id].key;
    }

    st.rootTimer += st.dt; st.childTimer += st.dt;
    Tabs(dl, W);
    std::string ver = std::string("Regimented Kliff ") + (v.version ? v.version : "");
    TextRaw(dl, F.small, 64 * S, 122 * S, kTextFaint, ver.c_str(), false);

    // left tile
    {
        const float x = 64 * S, y = 150 * S, width = 420 * S, inner = width - 56 * S;
        rows = LeftRows(v); row = std::max(0, std::min(row, (int)rows.size() - 1));
        const Row& cur = rows[row];
        std::string title = Single() ? st.npcName : kTabs[st.tab].title;
        std::string desc = Browsing() ? (st.npcFilter.empty() ? kTabs[st.tab].desc : "Filter: " + st.npcFilter + "_")
                          : Single() ? "One NPC. Changes apply to this NPC only."
                          : std::string(kTabs[st.tab].desc) + " " + std::to_string(v.loaded) + " loaded now.";
        std::string full = cur.name + (cur.value.empty() ? "" : " : " + cur.value);
        std::string d = RowDesc(cur, v), ins = RowIns(cur);
        float header = 51 * S + WrappedH(F.title, title, inner) + 12 * S + WrappedH(F.small, desc, inner) + 18 * S;
        float footer = FooterH(full, d, ins, inner);
        int visible = std::max(1, std::min((int)rows.size(), (int)((H - 104 * S - y - header - footer) / (44 * S))));
        ImVec2 a = V(x, y), b = V(x + width, y + header + visible * 44 * S + footer); int first = dl->VtxBuffer.Size;
        Panel(dl, a, b); if (st.tile == 0) dl->AddRect(a, b, kGold, 4 * S, 0, 1.3f * S);
        ImFont* cap = F.caps ? F.caps : F.small;
        Spaced(dl, cap, x + 28 * S, y + 25 * S, kTextFaint, Single() ? "NPC OUTFIT" : kTabs[st.tab].label, 2 * S);
        if (Single()) { const char* back = st.keyboard ? "Esc: NPC list" : "B: NPC list"; TextRaw(dl, F.small, b.x - 28 * S - TextRawW(F.small, back), y + 25 * S, kGoldSoft, back, false); }
        else { std::string count = std::to_string(row + 1) + " / " + std::to_string(rows.size()); TextRaw(dl, F.small, b.x - 28 * S - TextRawW(F.small, count.c_str()), y + 25 * S, kTextFaint, count.c_str(), false); }
        float ty = y + 51 * S; Wrapped(dl, F.title, x + 28 * S, ty, inner, kText, title); ty += 12 * S;
        Wrapped(dl, F.small, x + 28 * S, ty, inner, Browsing() && !st.npcFilter.empty() ? kGold : kTextDim, desc);
        Rows(dl, x, y + header, width, b.y - footer, rows, row, st.leftTop, st.tile == 0, 210);
        Footer(dl, x + 28 * S, b.y - footer, inner, full, d, ins);
        Unfold(dl, first, a, b, st.rootTimer);
    }

    // armour list (angled, like the wing list) and the icon card
    if (st.listSlot >= 0) {
        const float x = 510 * S, y0 = 150 * S, width = 440 * S, inner = width - 56 * S;
        const Row& r = list[st.listRow];
        std::string title = std::string(kSlotNames[st.listSlot]) + " armor";
        std::string desc = !st.filter.empty() ? "Filter: " + st.filter + "_"
            : st.listSlot == 0 ? "Head pieces are not previewed yet. A applies the piece to the target."
            : v.previewNpc.empty() ? "No NPC nearby to preview on. A applies the piece to the target."
            : "Previewing on " + v.previewNpc + ". A applies the piece to the whole target.";
        std::string full = r.name, detail = std::to_string((int)items.size()) + " pieces" + (st.filter.empty() ? "" : " match") +
            ". " + (r.value == "Equipped" ? "This is the saved choice." : "Not applied yet.");
        std::string ins = st.keyboard ? "Type to filter. Up/down: browse. Enter: apply. Esc: back. [ : left." : "Up/down: browse. A: apply. Y: matching set. B: back. LT: left.";
        float header = 51 * S + WrappedH(F.title, title, inner) + 12 * S + WrappedH(F.small, desc, inner) + 18 * S;
        float footer = FooterH(full, detail, ins, inner), rh = 44 * S;
        int visible = std::max(1, std::min((int)list.size(), (int)((H - 104 * S - y0 - header - footer) / rh)));
        float bottom = y0 + header + visible * rh + footer;
        ImVec2 a = V(x, y0), b = V(x + width, bottom); int start = dl->VtxBuffer.Size;
        Panel(dl, a, b); if (st.tile == 1) dl->AddRect(a, b, kGold, 4 * S, 0, 1.3f * S);
        dl->PushClipRect(V(x + 12 * S, y0 + 10 * S), V(x + width - 12 * S, bottom - 8 * S), true);
        ImFont* cap = F.caps ? F.caps : F.small;
        Spaced(dl, cap, x + 28 * S, y0 + 25 * S, kTextFaint, "ARMOR LIST", 2.2f * S);
        float y = y0 + 51 * S; Wrapped(dl, F.title, x + 28 * S, y, inner, kText, title); y += 12 * S;
        Wrapped(dl, F.small, x + 28 * S, y, inner, st.filter.empty() ? kTextDim : kGold, desc);
        Rows(dl, x, y0 + header, width, bottom - footer, list, st.listRow, st.listTop, st.tile == 1, 90);
        Footer(dl, x + 28 * S, bottom - footer, inner, full, detail, ins);
        dl->PopClipRect(); Unfold(dl, start, a, b, st.childTimer);
        float ease = Ease(st.childTimer / .35f), mid = (a.y + b.y) * .5f;
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            auto& p = dl->VtxBuffer[i]; float tx = std::max(0.f, std::min(1.f, (p.pos.x - a.x) / width));
            p.pos.y = mid + (p.pos.y - mid) * (1 - .10f * tx); p.pos.x = a.x + (p.pos.x - a.x) * (.9f + .1f * ease);
        }
        // icon card, flat, beside the list
        if (v.icons) {
        const float cx = 985 * S, cy = 150 * S, cw = 300 * S, box = cw - 56 * S;
        std::string name = r.id >= 0 ? r.name : "Original gear";
        float nameH = WrappedH(F.body, name, cw - 56 * S);
        ImVec2 ca = V(cx, cy), cb = V(cx + cw, cy + 51 * S + box + 18 * S + nameH + 26 * S);
        int cstart = dl->VtxBuffer.Size;
        Panel(dl, ca, cb);
        Spaced(dl, cap, cx + 28 * S, cy + 25 * S, kTextFaint, "ITEM", 2.2f * S);
        ImVec2 ba = V(cx + 28 * S, cy + 51 * S), bb = V(cx + 28 * S + box, cy + 51 * S + box);
        dl->AddRectFilled(ba, bb, IM_COL32(6, 6, 6, 255), 3 * S);
        dl->AddRect(ba, bb, IM_COL32(160, 160, 160, 45), 3 * S);
        const char* msg = r.id < 0 ? "The NPC's own outfit" : v.iconMissing ? "No icon in the game files" : v.iconReady ? nullptr : "Loading...";
        if (msg) TextRaw(dl, F.small, (ba.x + bb.x) / 2 - TextRawW(F.small, msg) / 2, (ba.y + bb.y) / 2 - F.small->FontSize / 2, kTextFaint, msg, false);
        float ny = bb.y + 18 * S; Wrapped(dl, F.body, cx + 28 * S, ny, cw - 56 * S, kText, name);
        Unfold(dl, cstart, ca, cb, st.childTimer);
        if (st.childTimer >= .46f && r.id >= 0 && v.iconReady && !v.iconMissing) {
            st.iconShown = true; st.ix = ba.x + 6 * S; st.iy = ba.y + 6 * S; st.iw = box - 12 * S; st.ih = box - 12 * S;
        }
        }
    }

    const Hint pad[] = {{"A", nullptr, st.listSlot >= 0 && st.tile == 1 ? "Apply" : "Open / apply"}, {"B", nullptr, "Back"},
                        {"X", nullptr, "Reset"}, {"Y", nullptr, "Matching set"}, {"LB", "RB", "Group"}, {"LT", "RT", "Left / right tile"}};
    const Hint keys[] = {{"Arrows", nullptr, "Browse"}, {"Enter", nullptr, "Open / apply"}, {"Esc", nullptr, "Back"},
                         {"Tab", nullptr, "Group"}, {"[", "]", "Left / right tile"}};
    const Hint npcPad[] = {{"A", nullptr, "Edit outfit"}, {"B", nullptr, "Close"}, {"LB", "RB", "Group"}};
    const Hint npcKeys[] = {{"Arrows", nullptr, "Browse"}, {"Enter", nullptr, "Edit outfit"}, {"Esc", nullptr, "Close"}, {"Tab", nullptr, "Group"}};
    if (Browsing()) DrawHintBar(dl, W, H, st.keyboard ? npcKeys : npcPad, st.keyboard ? 4 : 3);
    else DrawHintBar(dl, W, H, st.keyboard ? keys : pad, st.keyboard ? 5 : (st.listSlot >= 0 ? 6 : 5));
    DrawToast(dl, W, H, st.dt);
    return o;
}

} // namespace rkui
