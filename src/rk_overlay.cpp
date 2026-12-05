// Regimented Kliff 3.0.x menu host. Replaces the 2.2.6 GDI+ window:
//  - a no-activate, click-through layered overlay over the game client (the game keeps focus),
//  - the menu drawn with ImGui draw lists and raster.cpp, like the Winged Kliff / Angels and Demons menus,
//  - redrawn only when something changes (input, animation, toast, icon, live data every 250 ms).
#include "menu_ui.h"
#include "rk_ui.h"
#include "rk_icon.h"
#ifndef RK_NO_ICONS
#include "rk_iconload.h"
#else
namespace rkicon { enum class State { None, Loading, Ready, Missing }; inline void Init(const std::string&, void (*)(const char*, ...)) {} inline void Shutdown() {} inline State Get(uint32_t k, const uint8_t**, int*, int*) { return k ? State::Missing : State::None; } }
#endif
#include "ui_common.h"
#include "raster.h"
#ifndef RK_NO_CINZEL
#include "font_cinzel.inc"
#endif
#include "armor_catalog.h"
#include <MinHook.h>
#include <imgui.h>
#include <xinput.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace i18n { const char* L(const char* s) { return s; } const char* Code() { return "en"; } }

namespace ui {
namespace {

MenuCallbacks g_cb{};
HANDLE g_thread = nullptr;
std::atomic<bool> g_running{false}, g_open{false};
bool g_isNov30 = true;
HWND g_ovl = nullptr;
std::atomic<HWND> g_game{nullptr};
WNDPROC g_gameProc = nullptr;   // 3.0.2: the game window's own procedure (we sit in front of it)
HWND g_subclassed = nullptr;
std::mutex g_textMu;
std::string g_typed; int g_backspaces = 0;
std::mutex g_toastMu; char g_toastMsg[256] = {}; bool g_toastNew = false;

using XInputGetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
XInputGetState_t g_origXInput = nullptr, g_rawXInput = nullptr;
void* g_xinputTarget = nullptr;
constexpr WORD kChord = XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_DPAD_LEFT;

void Log(const char* fmt, ...) {
    char line[512]; va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    char path[MAX_PATH] = {}; HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&Log, &self);
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string p(path); size_t s = p.find_last_of("\\/"); p = (s == std::string::npos ? std::string() : p.substr(0, s + 1)) + "RegimentedKliff.log";
    FILE* f = nullptr; if (fopen_s(&f, p.c_str(), "a") == 0 && f) { fprintf(f, "[%llu] menu: %s\n", (unsigned long long)GetTickCount64(), line); fclose(f); }
}

bool GameForeground() {
    HWND fg = GetForegroundWindow(); if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid); return pid == GetCurrentProcessId();
}

// Controller: while the menu is open (or the open chord is held) the game sees a released pad.
DWORD WINAPI HookXInput(DWORD user, XINPUT_STATE* st) {
    DWORD r = g_origXInput ? g_origXInput(user, st) : ERROR_DEVICE_NOT_CONNECTED;
    if (r == ERROR_SUCCESS && st && GameForeground() && (g_open.load() || (st->Gamepad.wButtons & kChord) == kChord))
        memset(&st->Gamepad, 0, sizeof st->Gamepad);
    return r;
}

// Keyboard: while the menu is open, the game window's key and click messages stop here and typed letters
// go to the list filter. 3.0.2: done by sitting in front of the game window's own procedure (no Windows hook).
LRESULT CALLBACK GameWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC next = g_gameProc;
    if (g_open.load()) {
        if (msg == WM_CHAR) {
            std::lock_guard<std::mutex> lk(g_textMu);
            if (wp == '\b') ++g_backspaces;
            else if (wp >= 32 && wp < 127 && wp != '[' && wp != ']') g_typed.push_back((char)wp);
            return 0;
        }
        if ((msg >= WM_KEYFIRST && msg <= WM_KEYLAST && wp != VK_F8) ||
            (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && msg != WM_MOUSEMOVE))
            return 0;
    }
    return next ? CallWindowProcW(next, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}
#ifdef RK_NO_SUBCLASS
void Unsubclass() {}
void Subclass(HWND) {}
#else
void Unsubclass() {
    if (g_subclassed && g_gameProc && IsWindow(g_subclassed) &&
        (WNDPROC)GetWindowLongPtrW(g_subclassed, GWLP_WNDPROC) == GameWndProc)   // only if nobody chained after us
        SetWindowLongPtrW(g_subclassed, GWLP_WNDPROC, (LONG_PTR)g_gameProc);
    g_subclassed = nullptr;
}
void Subclass(HWND game) {
    Unsubclass();
    if (!game) return;
    g_gameProc = (WNDPROC)SetWindowLongPtrW(game, GWLP_WNDPROC, (LONG_PTR)GameWndProc);
    g_subclassed = g_gameProc ? game : nullptr;
}
#endif

struct FindCtx { DWORD pid; HWND best; long area; };
BOOL CALLBACK FindGame(HWND h, LPARAM lp) {
    auto* c = (FindCtx*)lp; DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || h == g_ovl || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    // 3.0.1: other mods' overlays (layered / click-through / tool windows) in the game process are not the game
    if (GetWindowLongPtrW(h, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;
    RECT r{}; GetClientRect(h, &r); long a = (r.right - r.left) * (r.bottom - r.top);
    if (a > c->area) { c->area = a; c->best = h; }
    return TRUE;
}
HWND GameWindow() {
    // the game's own foreground window wins; otherwise the largest plain window of the process
    HWND fg = GetForegroundWindow(); DWORD pid = 0; if (fg) GetWindowThreadProcessId(fg, &pid);
    if (fg && pid == GetCurrentProcessId() && fg != g_ovl && !GetWindow(fg, GW_OWNER) &&
        !(GetWindowLongPtrW(fg, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE))) return fg;
#ifdef RK_NO_SUBCLASS
    return nullptr;
#else
    FindCtx c{GetCurrentProcessId(), nullptr, 0}; EnumWindows(FindGame, (LPARAM)&c); return c.best;
#endif
}
// 3.0.1: "NTM_MiddleCitizen_7439" -> "Middle Citizen" (internal names of unnamed NPCs)
std::string Pretty(const std::string& in) {
    if (in.find('_') == std::string::npos) return in;
    std::string out; size_t p = 0; bool first = true;
    while (p <= in.size()) {
        size_t e = in.find('_', p); if (e == std::string::npos) e = in.size();
        std::string t = in.substr(p, e - p); p = e + 1;
        bool upper = !t.empty(), digits = !t.empty();
        for (char ch : t) { if (!isupper((unsigned char)ch)) upper = false; if (!isdigit((unsigned char)ch)) digits = false; }
        bool skip = t.empty() || digits || (first && upper) || t == "Unique";
        first = false; if (skip) continue;
        for (size_t i = 0; i < t.size(); ++i) {
            if (i && isupper((unsigned char)t[i]) && islower((unsigned char)t[i - 1])) out += ' ';
            out += t[i];
        }
        out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? in : out;
}

struct Surface {
    HDC dc = nullptr; HBITMAP bmp = nullptr, old = nullptr; uint32_t* bits = nullptr; int w = 0, h = 0;
    void Release() { if (dc && old) SelectObject(dc, old); if (bmp) DeleteObject(bmp); if (dc) DeleteDC(dc); dc = nullptr; bmp = old = nullptr; bits = nullptr; w = h = 0; }
    bool Ensure(int W, int H) {
        if (W == w && H == h && dc) return true;
        Release();
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr); if (!screen) return false;
        dc = CreateCompatibleDC(screen); void* p = nullptr;
        if (dc) bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!dc || !bmp || !p) { Release(); return false; }
        old = (HBITMAP)SelectObject(dc, bmp); bits = (uint32_t*)p; w = W; h = H; return true;
    }
};

LRESULT CALLBACK OverlayProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, msg, wp, lp);
}

void BuildFonts(float s) {
    ImGuiIO& io = ImGui::GetIO(); io.Fonts->Clear();
    char win[MAX_PATH] = {}; GetWindowsDirectoryA(win, MAX_PATH);
    auto sys = [&](const char* const* files, float px) -> ImFont* {
        for (const char* const* f = files; *f; ++f) {
            std::string p = std::string(win) + "\\Fonts\\" + *f;
            if (GetFileAttributesA(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            ImFontConfig c; c.OversampleH = 2; c.OversampleV = 1;
            if (ImFont* got = io.Fonts->AddFontFromFileTTF(p.c_str(), px, &c)) return got;
        }
        ImFontConfig c; c.SizePixels = px; return io.Fonts->AddFontDefault(&c);
    };
    static const char* const kSans[] = {"segoeui.ttf", "arial.ttf", nullptr};
    static const char* const kBold[] = {"seguisb.ttf", "segoeuib.ttf", "arialbd.ttf", nullptr};
    uic::F.body = sys(kSans, 18 * s); uic::F.small = sys(kSans, 15 * s); uic::F.big = sys(kBold, 24 * s);
#ifdef RK_NO_CINZEL
    static const char* const kSerif[] = {"georgia.ttf", "pala.ttf", "times.ttf", nullptr};
    uic::F.title = sys(kSerif, 34 * s); uic::F.caps = sys(kSerif, 13 * s); uic::F.tab = sys(kSerif, 22 * s);
#else
    ImFontConfig c; c.FontDataOwnedByAtlas = false; c.OversampleH = 2; c.OversampleV = 1;
    uic::F.title = io.Fonts->AddFontFromMemoryTTF((void*)kCinzelTtf, (int)sizeof kCinzelTtf, 34 * s, &c);
    uic::F.caps = io.Fonts->AddFontFromMemoryTTF((void*)kCinzelTtf, (int)sizeof kCinzelTtf, 13 * s, &c);
    uic::F.tab = io.Fonts->AddFontFromMemoryTTF((void*)kCinzelTtf, (int)sizeof kCinzelTtf, 22 * s, &c);
#endif
    io.FontDefault = uic::F.body;
    unsigned char* px; int w, h; io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
}

bool Key(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
float Stick(SHORT v) { return v < 0 ? v / 32768.f : v / 32767.f; }
float Trigger(BYTE v) { return v < 30 ? 0.f : (v - 30) / 225.f; }

bool ReadPad(XINPUT_STATE* st) {
    XInputGetState_t fn = g_origXInput ? g_origXInput : g_rawXInput; if (!fn) return false;
    for (DWORD i = 0; i < 4; ++i) if (fn(i, st) == ERROR_SUCCESS) return true;
    return false;
}

wui::Input BuildInput(float dt, bool havePad, const XINPUT_STATE& pad, bool& keyboardMode) {
    wui::Input in; in.dt = dt;
    if (havePad) {
        in.down = pad.Gamepad.wButtons;
        in.lx = Stick(pad.Gamepad.sThumbLX); in.ly = Stick(pad.Gamepad.sThumbLY);
        if (std::sqrt(in.lx * in.lx + in.ly * in.ly) < .24f) in.lx = in.ly = 0;
        in.lt = Trigger(pad.Gamepad.bLeftTrigger); in.rt = Trigger(pad.Gamepad.bRightTrigger);
        if (in.down || in.lx || in.ly) keyboardMode = false;
    }
    unsigned k = 0;
    if (Key(VK_UP)) k |= wui::kUp;
    if (Key(VK_DOWN)) k |= wui::kDown;
    if (Key(VK_LEFT)) k |= wui::kLeft;
    if (Key(VK_RIGHT)) k |= wui::kRight;
    if (Key(VK_RETURN)) k |= wui::kA;
    if (Key(VK_ESCAPE)) k |= wui::kB;
    if (Key(VK_TAB)) k |= Key(VK_SHIFT) ? wui::kPagePrev : wui::kPageNext;
    if (Key(VK_OEM_4)) k |= wui::kTileLeft;
    if (Key(VK_OEM_6)) k |= wui::kTileRight;
    if (k) keyboardMode = true;
    in.down |= k; in.keyboard = keyboardMode;
    return in;
}

void ClearPreview() { if (g_cb.setPreview) g_cb.setPreview(0, 0, -1, 0); }

void SetOpen(bool open, const char* why) {
    if (g_open.load() == open) return;
    g_open.store(open);
    if (!open) { ClearPreview(); if (g_ovl) ShowWindow(g_ovl, SW_HIDE); }
    else { rkui::OnOpen(); { std::lock_guard<std::mutex> lk(g_textMu); g_typed.clear(); g_backspaces = 0; } if (g_cb.onRescanNow) g_cb.onRescanNow(); }
    Log("%s (%s)", open ? "opened" : "closed", why);
}

int LoadedFor(int mode, int nearby, int camp, const int* per) {
    if (mode == -2) return 1; if (mode == -1) return nearby; if (mode == 0) return camp;
    if (mode == 5) return per[kGrpWomenNamed] + per[kGrpSoldiersFemale];
    if (mode == 9) return per[kGrpResidentsMale] + per[kGrpWorkers];
    int g = mode - 3; return g >= 0 && g < kGrpCount ? per[g] : 0;
}

DWORD WINAPI UiThread(LPVOID) {
    char exe[MAX_PATH] = {}; GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe); for (int i = 0; i < 2; ++i) { size_t s = dir.find_last_of("\\/"); if (s != std::string::npos) dir.resize(s); }
    rkicon::Init(dir, Log);   // ...\Crimson Desert\ (bin64's parent)

    HMODULE xi = LoadLibraryA("xinput1_4.dll"); if (!xi) xi = LoadLibraryA("xinput1_3.dll");
    if (xi) {
        g_rawXInput = (XInputGetState_t)GetProcAddress(xi, "XInputGetState");
        if (g_rawXInput) {
            g_xinputTarget = (void*)g_rawXInput;
            MH_STATUS c = MH_CreateHook(g_xinputTarget, (void*)&HookXInput, (void**)&g_origXInput);
            MH_STATUS e = c == MH_OK ? MH_EnableHook(g_xinputTarget) : c;
            Log("controller block %s (create=%d enable=%d)", e == MH_OK ? "on" : "unavailable", (int)c, (int)e);
            if (e != MH_OK) g_origXInput = nullptr;
        }
    }

    WNDCLASSEXW wc{}; wc.cbSize = sizeof wc; wc.lpfnWndProc = OverlayProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"RegimentedKliffOverlay";
    RegisterClassExW(&wc);
    g_ovl = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            wc.lpszClassName, L"Regimented Kliff", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, wc.hInstance, nullptr);
    Log("overlay window %p", (void*)g_ovl);

    ImGui::CreateContext(); ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; io.LogFilename = nullptr; io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;
    raster::Canvas canvas; Surface surf;
    float fontScale = 0; bool shown = false, keyboardMode = false, prevF8 = Key(VK_F8);
    WORD prevPad = 0; ULONGLONG lastFrame = GetTickCount64(), lastDraw = 0, lastData = 0, busyUntil = 0, nextFind = 0;
    std::vector<rkui::Npc> nearby; rkui::View v; char previewName[96] = {}; int frames = 0; double rasterMs = 0;
    uint32_t lastIconKey = 0; rkicon::State lastIconState = rkicon::State::None;

    while (g_running.load()) {
        MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        const ULONGLONG now = GetTickCount64();
        if (now >= nextFind) {
            nextFind = now + 1000;
            HWND game = GameWindow();
            if (game != g_game.load()) {
                g_game.store(game);
                Subclass(game);
                Log("game window %p, menu keys %s", (void*)game, g_subclassed ? "on" : "off");
            }
        }
        const bool fg = GameForeground();
        XINPUT_STATE pad{}; const bool havePad = ReadPad(&pad);
        const WORD btn = havePad ? pad.Gamepad.wButtons : 0, pressed = (WORD)(btn & ~prevPad); prevPad = btn;
        const bool f8 = Key(VK_F8), f8Edge = f8 && !prevF8; prevF8 = f8;
        if (fg && (f8Edge || ((btn & kChord) == kChord && (pressed & kChord)))) SetOpen(!g_open.load(), f8Edge ? "F8" : "LB + D-pad Left");
        if (!fg && g_open.load()) SetOpen(false, "game lost focus");
        if (!g_open.load()) { shown = false; Sleep(16); continue; }

        HWND game = g_game.load(); RECT cr{}; POINT org{0, 0};
        if (!game || !GetClientRect(game, &cr) || !ClientToScreen(game, &org) || cr.right < 320 || cr.bottom < 240) { Sleep(25); continue; }
        const int W = cr.right, H = cr.bottom;
        const float scale = std::max(.5f, H / 1080.f);
        if (std::fabs(scale - fontScale) > .01f) { uic::S = scale; BuildFonts(scale); fontScale = scale; lastDraw = 0; }
        if (canvas.w != W || canvas.h != H) { canvas.Resize(W, H); lastDraw = 0; }
        if (!surf.Ensure(W, H)) { SetOpen(false, "drawing surface failed"); continue; }

        const wui::Input in = BuildInput(std::min(.1f, (now - lastFrame) / 1000.f), havePad, pad, keyboardMode);
        rkui::TextInput text;
        { std::lock_guard<std::mutex> lk(g_textMu); text.typed.swap(g_typed); text.backspaces = g_backspaces; g_backspaces = 0; }
        bool toast = false; { std::lock_guard<std::mutex> lk(g_toastMu); if (g_toastNew) { uic::Toast("%s", g_toastMsg); g_toastNew = false; toast = true; } }
        const bool input = in.down || in.lx || in.ly || in.lt > 0 || in.rt > 0 || !text.typed.empty() || text.backspaces;
        if (input || toast) busyUntil = now + 3000;   // animations, key repeat and the toast settle within this

        // Live data (presets, NPC list, counts) every 250 ms, or at once after input.
        if (input || now - lastData >= 250) {
            lastData = now;
            int mode; uint32_t key; rkui::CurrentTarget(&mode, &key);
            v = rkui::View{}; v.nov30 = g_isNov30; v.version = "3.0.3"; v.nearby = &nearby;
#ifdef RK_NO_ICONS
            v.icons = false;
#endif
            GroupPreset gp{}; if (g_cb.getPreset && !(mode == -2 && !key)) g_cb.getPreset(mode, key, &gp);
            for (int s = 0; s < kSlotCount; ++s) v.slotItem[s] = gp.itemIdx[s];
            if (mode == 0 && g_cb.getPreset)
                for (int g = 0; g < kGrpCount; ++g) { GroupPreset p{}; g_cb.getPreset(g + 3, 0, &p); for (int s = 0; s < kSlotCount; ++s) if (p.itemIdx[s] != gp.itemIdx[s]) v.slotMixed[s] = true; }
            int total = 0, camp = 0, nearN = 0, per[kGrpCount] = {}; char status[256] = {};
            if (g_cb.getLiveStats) g_cb.getLiveStats(&total, &camp, &nearN, per, status, sizeof status);
            v.loaded = LoadedFor(mode, nearN, camp, per);
            std::vector<NearbyNpcInfo> list; if (g_cb.getNearbyNpcs) g_cb.getNearbyNpcs(list);
            nearby.clear(); for (auto& n : list) nearby.push_back({n.charKey, Pretty(n.label), n.hasCustom});
            previewName[0] = 0; if (g_cb.getPreviewNpc) g_cb.getPreviewNpc(mode, key, previewName, sizeof previewName);
            v.previewNpc = Pretty(previewName);
        }
        v.iconReady = lastIconState == rkicon::State::Ready; v.iconMissing = lastIconState == rkicon::State::Missing;

        const bool due = !shown || input || now < busyUntil || now - lastDraw >= 250;
        if (!due) { Sleep(16); continue; }
        lastFrame = now;
        io.DisplaySize = ImVec2((float)W, (float)H); io.DeltaTime = in.dt > 0 ? in.dt : 1.f / 60;
        ImGui::NewFrame();
        const rkui::Out o = rkui::Frame(in, text, v, ImGui::GetBackgroundDrawList(), (float)W, (float)H);
        ImGui::Render();

        if (o.applySlot >= 0 && g_cb.onApplyPiece) g_cb.onApplyPiece(o.mode, o.npcKey, o.applySlot, o.applyIdx);
        if (!o.applySet.empty() && g_cb.onApplySet) g_cb.onApplySet(o.mode, o.npcKey, o.applySet.c_str());
        if (o.reset && g_cb.onResetTarget) g_cb.onResetTarget(o.mode, o.npcKey);
        if (o.rescan && g_cb.onRescanNow) g_cb.onRescanNow();
        if (o.endPreview) ClearPreview();
        if (o.previewSlot >= 0 && g_cb.setPreview) g_cb.setPreview(o.mode, o.npcKey, o.previewSlot, o.previewIdx);
        if (o.applySlot >= 0 || !o.applySet.empty() || o.reset) lastData = 0;
        const uint8_t* icon = nullptr; int iw = 0, ih = 0;
        rkicon::State is = rkicon::Get(o.iconItemKey, &icon, &iw, &ih);
        if (o.iconItemKey != lastIconKey || is != lastIconState) busyUntil = std::max(busyUntil, now + 600);
        lastIconKey = o.iconItemKey; lastIconState = is;
        if (o.close) { SetOpen(false, "menu"); continue; }

        const ULONGLONG r0 = GetTickCount64();
        canvas.Clear();
        unsigned char* atlas = nullptr; int aw = 0, ah = 0; io.Fonts->GetTexDataAsRGBA32(&atlas, &aw, &ah);
        raster::Draw(canvas, ImGui::GetDrawData(), atlas, aw, ah);
        float ix, iy, iwd, iht;
        if (is == rkicon::State::Ready && icon && rkui::IconRect(&ix, &iy, &iwd, &iht)) rkicon::Blit(canvas, ix, iy, iwd, iht, icon, iw, ih);
        raster::ToBGRA(canvas, surf.bits);
        rasterMs += (double)(GetTickCount64() - r0);

        POINT dst{org.x, org.y}, src{0, 0}; SIZE sz{W, H}; BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        HDC screen = GetDC(nullptr);
        BOOL ok = screen && UpdateLayeredWindow(g_ovl, screen, &dst, &sz, surf.dc, &src, 0, &bf, ULW_ALPHA);
        if (screen) ReleaseDC(nullptr, screen);
        if (ok && !shown) shown = SetWindowPos(g_ovl, HWND_TOPMOST, dst.x, dst.y, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
        lastDraw = now;
        if (++frames == 120) Log("%d frames drawn, %.1f ms per frame", frames, rasterMs / frames);
        const ULONGLONG spent = GetTickCount64() - now;
        Sleep(spent < 16 ? (DWORD)(16 - spent) : 1);
    }
    Unsubclass();
    if (g_ovl) DestroyWindow(g_ovl);
    rkicon::Shutdown();
    return 0;
}

} // namespace

void SetBuildNov30(bool isNov30) { g_isNov30 = isNov30; }
void Start(const MenuCallbacks& cb) { g_cb = cb; g_running.store(true); g_thread = CreateThread(nullptr, 0, UiThread, nullptr, 0, nullptr); }
void RequestStopAsync() { g_running.store(false); g_open.store(false); }
void Stop() { RequestStopAsync(); if (g_thread) { WaitForSingleObject(g_thread, 2000); CloseHandle(g_thread); g_thread = nullptr; } }
bool IsOpen() { return g_open.load(); }
void SetStatus(const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(g_toastMu);
    va_list ap; va_start(ap, fmt); vsnprintf(g_toastMsg, sizeof g_toastMsg, fmt, ap); va_end(ap);
    g_toastNew = true;
}

} // namespace ui
