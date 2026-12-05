#include "rk_iconload.h"
#include "rk_icon.h"
#include "rk_icons.inc"
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace rkicon {
namespace {

struct Image { std::vector<uint8_t> rgba; int w = 0, h = 0; };
struct Entry { State state = State::None; std::shared_ptr<Image> img; };
struct Record { uint32_t offset = 0, comp = 0, orig = 0, flags = 0; };

std::mutex g_mu;
std::condition_variable g_cv;
std::unordered_map<uint32_t, Entry> g_cache;
std::deque<uint32_t> g_queue, g_order;
std::thread g_worker;
bool g_stop = false, g_indexed = false, g_indexFailed = false;
std::string g_dir;
std::unordered_map<std::string, Record> g_files;   // itemicon_*.dds in package 0012
void (*g_log)(const char*, ...) = nullptr;
constexpr size_t kCacheMax = 48;

bool ReadFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary); if (!f) return false;
    f.seekg(0, std::ios::end); std::streamoff n = f.tellg(); if (n <= 0 || n > (1 << 28)) return false;
    out.resize((size_t)n); f.seekg(0); f.read((char*)out.data(), n); return (bool)f;
}

// Package index (Nov 2026 format): LEB128 back-referenced tries for folders and names, then 20-byte records.
bool IndexPackage() {
    std::vector<uint8_t> d;
    if (!ReadFile(g_dir + "0012\\0.pamt", d) && !ReadFile(g_dir + "0012/0.pamt", d)) { if (g_log) g_log("icons: cannot read 0012\\0.pamt"); return false; }
    size_t n = d.size();
    auto u32 = [&](size_t p, uint32_t& v) { if (p + 4 > n) return false; memcpy(&v, &d[p], 4); return true; };
    auto leb = [&](size_t& p, uint32_t& v) { v = 0; for (int s = 0; s < 35; s += 7) { if (p >= n) return false; uint8_t b = d[p++]; v |= (uint32_t)(b & 127) << s; if (b < 128) return true; } return false; };
    auto trie = [&](size_t& p, std::unordered_map<uint32_t, std::string>* out) {
        uint32_t size; if (!u32(p, size)) return false; p += 4; size_t start = p, end = p + size; if (end > n) return false;
        std::unordered_map<size_t, std::string> at;
        while (p < end) {
            size_t here = p; uint32_t back, len;
            if (!leb(p, back) || !leb(p, len) || p + len > end) return false;
            std::string s = back ? at[here - back] : std::string();
            s.append((const char*)&d[p], len); p += len;
            if (out) (*out)[(uint32_t)(here - start)] = s;
            at[here] = std::move(s);
        }
        return true;
    };
    uint32_t count; if (!u32(4, count) || count > 4096) return false;
    size_t p = 16 + (size_t)count * 12 - 4;
    std::unordered_map<uint32_t, std::string> names;
    if (!trie(p, nullptr) || !trie(p, &names)) { if (g_log) g_log("icons: package index format not recognised"); return false; }
    uint32_t folders; if (!u32(p, folders)) return false; p += 4 + (size_t)folders * 16;
    uint32_t files; if (!u32(p, files)) return false; p += 4;
    size_t end = p + (size_t)files * 20; if (end + 4 > n) return false;
    std::vector<std::string> exts; { const char* e = (const char*)&d[end + 4]; const char* stop = (const char*)d.data() + n;
        while (e < stop) { size_t l = strnlen(e, stop - e); exts.emplace_back(e, l); e += l + 1; } }
    for (uint32_t i = 0; i < files; ++i) {
        uint32_t r[5]; memcpy(r, &d[p + (size_t)i * 20], 20);
        auto it = names.find(r[0]); if (it == names.end() || it->second.compare(0, 9, "itemicon_")) continue;
        uint32_t ext = r[4] >> 24; if (ext >= exts.size() || exts[ext] != ".dds") continue;
        g_files[it->second + ".dds"] = Record{r[1], r[2], r[3], r[4]};
    }
    if (g_log) g_log("icons: indexed %zu item icons in package 0012", g_files.size());
    return !g_files.empty();
}

bool Lz4(const uint8_t* s, size_t n, std::vector<uint8_t>& out, size_t expected) {
    out.clear(); out.reserve(expected); size_t p = 0;
    while (p < n) {
        uint8_t t = s[p++]; size_t len = t >> 4;
        if (len == 15) for (uint8_t b = 255; b == 255 && p < n;) { b = s[p++]; len += b; }
        if (p + len > n || out.size() + len > expected) return false;
        out.insert(out.end(), s + p, s + p + len); p += len;
        if (p >= n) break;
        if (p + 2 > n) return false;
        size_t dist = s[p] | s[p + 1] << 8; p += 2; size_t m = t & 15;
        if (m == 15) for (uint8_t b = 255; b == 255 && p < n;) { b = s[p++]; m += b; }
        m += 4;
        if (!dist || dist > out.size() || out.size() + m > expected) return false;
        for (size_t i = 0; i < m; ++i) out.push_back(out[out.size() - dist]);
    }
    return out.size() == expected;
}

const char* FileFor(uint32_t key) {
    int lo = 0, hi = kItemIconCount - 1;
    while (lo <= hi) { int mid = (lo + hi) / 2; if (kItemIcons[mid].key == key) return kItemIcons[mid].file; if (kItemIcons[mid].key < key) lo = mid + 1; else hi = mid - 1; }
    return nullptr;
}

std::shared_ptr<Image> Load(uint32_t key) {
    const char* file = FileFor(key); if (!file) return nullptr;
    auto it = g_files.find(file); if (it == g_files.end()) return nullptr;
    const Record& r = it->second;
    char paz[32]; snprintf(paz, sizeof paz, "0012\\%u.paz", r.flags & 255);
    std::ifstream f(g_dir + paz, std::ios::binary); if (!f) return nullptr;
    std::vector<uint8_t> blob(r.comp); f.seekg(r.offset); f.read((char*)blob.data(), r.comp); if (!f) return nullptr;
    std::vector<uint8_t> dds;
    const uint32_t mode = (r.flags >> 16) & 15;
    if (r.comp == r.orig) dds.swap(blob);
    else if (mode == 2) { if (!Lz4(blob.data(), blob.size(), dds, r.orig)) return nullptr; }
    else return nullptr;
    auto img = std::make_shared<Image>();
    if (!DecodeDds(dds.data(), dds.size(), img->rgba, img->w, img->h)) return nullptr;
    return img;
}

void Worker() {
    std::unique_lock<std::mutex> lk(g_mu);
    for (;;) {
        g_cv.wait(lk, [] { return g_stop || !g_queue.empty(); });
        if (g_stop) return;
        uint32_t key = g_queue.back(); g_queue.clear();   // only the newest request matters
        lk.unlock();
        if (!g_indexed && !g_indexFailed) { if (IndexPackage()) g_indexed = true; else g_indexFailed = true; }
        std::shared_ptr<Image> img = g_indexed ? Load(key) : nullptr;
        lk.lock();
        Entry& e = g_cache[key]; e.img = img; e.state = img ? State::Ready : State::Missing;
        g_order.push_back(key);
        while (g_order.size() > kCacheMax) { g_cache.erase(g_order.front()); g_order.pop_front(); }
    }
}

} // namespace

void Init(const std::string& gameDir, void (*log)(const char*, ...)) {
    g_dir = gameDir; if (!g_dir.empty() && g_dir.back() != '\\' && g_dir.back() != '/') g_dir += '\\';
    g_log = log; g_stop = false;
    if (!g_worker.joinable()) g_worker = std::thread(Worker);
}
void Shutdown() {
    { std::lock_guard<std::mutex> lk(g_mu); g_stop = true; }
    g_cv.notify_all();
    if (g_worker.joinable()) g_worker.detach();   // never block a game thread on exit
}
State Get(uint32_t key, const uint8_t** rgba, int* w, int* h) {
    thread_local std::shared_ptr<Image> hold;
    if (!key) return State::None;
    if (!FileFor(key)) return State::Missing;
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_cache.find(key);
    if (it == g_cache.end()) {
        if (g_indexFailed) return State::Missing;
        g_cache[key].state = State::Loading; g_queue.push_back(key); g_cv.notify_one(); return State::Loading;
    }
    if (it->second.state == State::Ready) { hold = it->second.img; *rgba = hold->rgba.data(); *w = hold->w; *h = hold->h; }
    else if (it->second.state == State::Loading && std::find(g_queue.begin(), g_queue.end(), key) == g_queue.end() && g_queue.empty()) {
        // request was superseded by a newer one while it waited: ask again
        g_queue.push_back(key); g_cv.notify_one();
    }
    return it->second.state;
}

} // namespace rkicon
