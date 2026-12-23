// OmniScient training data formats.
//
// Games on disk ("OSG1" files): the start position followed by 4 bytes per move, which stores a
// self-play position in about 4 bytes instead of 32. The trainer replays the games, applies its
// filters and expands accepted positions to 32-byte records in memory.
#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../src/position.h"

namespace omni {

struct PackedPos {      // 32 bytes
    u64 occ;
    u8 pieces[16];      // 4 bits per occupied square, in square order
    i16 score;          // side to move relative
    u8 result;          // white: 0 loss, 1 draw, 2 win
    u8 stm;
    u8 castling;
    u8 rule50;
    u16 fullmove;
};
static_assert(sizeof(PackedPos) == 32);

enum OpeningSource : u8 { SRC_RANDOM = 0, SRC_BOOK = 1, SRC_ENDGAME = 2, SRC_IMBALANCE = 3, SRC_NB = 4 };

struct GameHeader {     // followed by `plies` x GameMove
    PackedPos start;    // start.result = final result, start.score unused
    u16 plies;
    u8 source;          // OpeningSource
    u8 generation;      // network generation that produced the game
    u32 pad;
};
static_assert(sizeof(GameHeader) == 40);
struct GameMove { u16 move; i16 score; };  // score of the searched position, side to move relative

inline PackedPos pack(const Position& p, int score, int result) {
    PackedPos o{};
    o.occ = p.occ();
    int i = 0;
    for (Bitboard b = o.occ; b; i++) o.pieces[i >> 1] |= u8(p.board[pop_lsb(b)] << (4 * (i & 1)));
    o.score = i16(score);
    o.result = u8(result);
    o.stm = p.stm;
    o.castling = p.castling;
    o.rule50 = u8(p.rule50);
    o.fullmove = p.fullmove;
    return o;
}
inline Position unpack(const PackedPos& o) {
    Position p{};
    std::memset(p.board, NO_PIECE, 64);
    int i = 0;
    for (Bitboard b = o.occ; b; i++) p.board[pop_lsb(b)] = (o.pieces[i >> 1] >> (4 * (i & 1))) & 15;
    p.stm = o.stm;
    p.castling = o.castling;
    p.rule50 = o.rule50;
    p.fullmove = o.fullmove;
    p.ep = NO_SQ;
    p.refresh();
    return p;
}

// Calls fn(header, moves) for each complete game; returns false if the file is not readable.
template <class F>
bool for_each_game(const std::string& path, F&& fn) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    setvbuf(f, nullptr, _IOFBF, 1 << 20);
    char magic[8];
    bool ok = std::fread(magic, 1, 8, f) == 8 && !std::memcmp(magic, "OSG1\0\0\0\0", 8);
    GameHeader h;
    std::vector<GameMove> mv;
    while (ok && std::fread(&h, sizeof h, 1, f) == 1) {
        mv.resize(h.plies);
        if (std::fread(mv.data(), sizeof(GameMove), h.plies, f) != h.plies) break;  // truncated tail
        fn(h, mv);
    }
    std::fclose(f);
    return ok;
}

}  // namespace omni
