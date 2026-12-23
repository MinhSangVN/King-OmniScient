// OmniScient opening book: a sorted array of (position key, move, weight) records.
#pragma once
#include <string>
#include <vector>
#include "../src/position.h"
namespace omni {
struct BookEntry {
    u64 key;
    u16 move;
    u16 weight;   // sampling weight
    i16 score;    // engine evaluation of the move, side to move relative
    u16 games;    // self-play games that used the move
};
static_assert(sizeof(BookEntry) == 16);
class Book {
public:
    bool load(const std::string& path);
    static bool save(const std::string& path, std::vector<BookEntry> e);
    // Random weighted choice among book moves; MOVE_NONE when out of book.
    Move pick(const Position& p, Rng& rng) const;
    std::vector<BookEntry> lookup(u64 key) const;
    size_t size() const { return entries.size(); }
private:
    std::vector<BookEntry> entries;
};
}  // namespace omni
