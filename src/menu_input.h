#pragma once
// Controller / keyboard state handed to the Wings screen each frame.
namespace wui
{
    // Button bits (same values as XInput's wButtons).
    enum : unsigned
    {
        kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008,
        kPagePrev = 0x100000, kPageNext = 0x200000,
        kTileLeft = 0x400000, kTileRight = 0x800000,
        kMenu = 0x0010, kView = 0x0020, kL3 = 0x0040, kR3 = 0x0080,
        kLB = 0x0100, kRB = 0x0200, kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000,
    };
    struct Input
    {
        unsigned down = 0;          // buttons held this frame
        float lx = 0, ly = 0;       // left stick, deadzoned, -1..1 (up = +)
        float lt = 0, rt = 0;       // triggers 0..1
        float dt = 1.f / 60.f;
        bool  keyboard = false;     // last input came from the keyboard
    };
}
