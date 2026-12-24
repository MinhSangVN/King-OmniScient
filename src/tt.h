// OmniScient - shared, lock-free transposition table.
// Clusters of three 10-byte entries fill half a cache line; torn writes are tolerated because
// every TT move is validated with Position::is_legal before use.
#pragma once
#include <cstring>
#include <thread>
#include <vector>
#include <sys/mman.h>
#include "types.h"

namespace omni {

enum Bound : u8 { BOUND_NONE = 0, BOUND_UPPER = 1, BOUND_LOWER = 2, BOUND_EXACT = 3 };

struct TTEntry {
    u16 key;
    Move move;
    i16 score;
    i16 eval;
    u8 depth;     // stored with an offset of 1 so that 0 means "empty"
    u8 genBound;  // 5 bits generation, 1 bit PV, 2 bits bound
    Bound bound() const { return Bound(genBound & 3); }
    bool pv() const { return genBound & 4; }
};
static_assert(sizeof(TTEntry) == 10);

struct TTData {
    bool hit = false;
    Move move;
    int score = SCORE_NONE, eval = SCORE_NONE, depth = -1;
    Bound bound = BOUND_NONE;
    bool pv = false;
};

class TranspositionTable {
    struct alignas(32) Cluster { TTEntry e[3]; u16 pad; };
    static_assert(sizeof(Cluster) == 32);
    Cluster* tab = nullptr;
    size_t count = 0, bytes = 0;
    u8 gen = 0;  // step of 8
    size_t index(u64 key) const { return size_t((unsigned __int128)key * count >> 64); }
    int quality(const TTEntry& e) const { return e.depth - ((gen - (e.genBound & 0xF8)) & 0xF8); }

public:
    ~TranspositionTable() { release(); }
    void release() { if (tab) munmap(tab, bytes); tab = nullptr; }
    void resize(size_t mb, int threads = 1) {
        release();
        count = mb * 1024 * 1024 / sizeof(Cluster);
        bytes = (count * sizeof(Cluster) + (2u << 20) - 1) & ~size_t((2u << 20) - 1);
        void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) { std::fprintf(stderr, "hash allocation failed\n"); std::exit(1); }
#ifdef MADV_HUGEPAGE
        madvise(p, bytes, MADV_HUGEPAGE);
#endif
        tab = static_cast<Cluster*>(p);
        clear(threads);
    }
    void clear(int threads = 1) {
        gen = 0;
        std::vector<std::thread> t;
        for (int i = 0; i < threads; i++)
            t.emplace_back([=, this] {
                size_t a = count * i / threads, b = count * (i + 1) / threads;
                std::memset((void*)(tab + a), 0, (b - a) * sizeof(Cluster));
            });
        for (auto& x : t) x.join();
    }
    void new_search() { gen += 8; }
    void prefetch(u64 key) const { __builtin_prefetch(tab + index(key)); }

    TTData probe(u64 key, int ply, int rule50) const {
        const Cluster& c = tab[index(key)];
        TTData d;
        for (const TTEntry& e : c.e)
            if (e.key == u16(key) && e.depth) {
                d.hit = true;
                d.move = e.move;
                d.eval = e.eval;
                d.depth = int(e.depth) - 1;
                d.bound = e.bound();
                d.pv = e.pv();
                int s = e.score;
                // Mate/TB scores are stored relative to the node. Refuse those that the
                // fifty-move counter may invalidate.
                if (s != SCORE_NONE) {
                    if (is_win(s)) s = s >= SCORE_MATE_IN_MAX && SCORE_MATE - s > 99 - rule50 ? SCORE_TB_WIN_IN_MAX - 1 : s - ply;
                    else if (is_loss(s)) s = s <= -SCORE_MATE_IN_MAX && SCORE_MATE + s > 99 - rule50 ? -SCORE_TB_WIN_IN_MAX + 1 : s + ply;
                }
                d.score = s;
                return d;
            }
        return d;
    }
    void store(u64 key, int ply, Move m, int score, int eval, int depth, Bound b, bool pv) {
        Cluster& c = tab[index(key)];
        TTEntry* r = &c.e[0];
        for (TTEntry& e : c.e) {
            if (e.key == u16(key) || !e.depth) { r = &e; break; }
            if (quality(e) < quality(*r)) r = &e;
        }
        if (m || r->key != u16(key)) r->move = m;
        if (b != BOUND_EXACT && r->key == u16(key) && depth + 4 + 2 * pv <= int(r->depth) - 1 && (r->genBound & 0xF8) == gen) return;
        if (score != SCORE_NONE) score += is_win(score) ? ply : is_loss(score) ? -ply : 0;
        r->key = u16(key);
        r->score = i16(score);
        r->eval = i16(eval);
        r->depth = u8(depth + 1);
        r->genBound = u8(gen | (pv << 2) | b);
    }
    int hashfull() const {
        int n = 0;
        for (size_t i = 0; i < 1000 && i < count; i++)
            for (const TTEntry& e : tab[i].e) n += e.depth && (e.genBound & 0xF8) == gen;
        return n / 3;
    }
};

}  // namespace omni
