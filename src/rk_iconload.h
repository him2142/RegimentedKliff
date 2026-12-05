#pragma once
// Loads the game's own inventory icon for an item key, on a worker thread, straight from the game packages
// (ui/texture/icon/itemicon_*.dds in package 0012). Only the requested icon is read and decoded; a small cache
// keeps the last ones. Nothing is bundled with the mod.
#include <cstdint>
#include <string>
#include <vector>

namespace rkicon {

enum class State { None, Loading, Ready, Missing };

void Init(const std::string& gameDir, void (*log)(const char* fmt, ...));
void Shutdown();
// Asks for an icon (cheap, call every frame). Returns its state; when Ready, rgba/w/h point at the cached image,
// valid until the next call to Get from the same thread.
State Get(uint32_t itemKey, const uint8_t** rgba, int* w, int* h);

} // namespace rkicon
