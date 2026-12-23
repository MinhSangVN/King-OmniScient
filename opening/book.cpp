#include "book.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace omni {
static bool by_key(const BookEntry& a, const BookEntry& b) { return a.key != b.key ? a.key < b.key : a.weight > b.weight; }
bool Book::load(const std::string& path) {
    entries.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8];
    u64 n = 0;
    bool ok = std::fread(magic, 1, 8, f) == 8 && !std::memcmp(magic, "OMNIBK01", 8) && std::fread(&n, 8, 1, f) == 1 && n < (1u << 26);
    if (ok) {
        entries.resize(n);
        ok = std::fread(entries.data(), sizeof(BookEntry), n, f) == n;
    }
    std::fclose(f);
    if (!ok) entries.clear();
    return ok;
}
bool Book::save(const std::string& path, std::vector<BookEntry> e) {
    std::sort(e.begin(), e.end(), by_key);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    u64 n = e.size();
    std::fwrite("OMNIBK01", 1, 8, f);
    std::fwrite(&n, 8, 1, f);
    std::fwrite(e.data(), sizeof(BookEntry), n, f);
    return std::fclose(f) == 0;
}
std::vector<BookEntry> Book::lookup(u64 key) const {
    auto it = std::lower_bound(entries.begin(), entries.end(), key, [](const BookEntry& a, u64 k) { return a.key < k; });
    std::vector<BookEntry> v;
    for (; it != entries.end() && it->key == key; ++it) v.push_back(*it);
    return v;
}
Move Book::pick(const Position& p, Rng& rng) const {
    std::vector<BookEntry> v = lookup(p.key);
    u32 sum = 0;
    for (auto& e : v) sum += p.is_legal(Move(e.move)) ? e.weight : 0;
    if (!sum) return MOVE_NONE;
    u32 r = rng.below(sum);
    for (auto& e : v) {
        if (!p.is_legal(Move(e.move))) continue;
        if (r < e.weight) return Move(e.move);
        r -= e.weight;
    }
    return MOVE_NONE;
}
}  // namespace omni
