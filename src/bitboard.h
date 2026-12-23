// OmniScient - bitboard primitives and sliding attack tables.
#pragma once
#include <bit>
#include "types.h"
#if defined(__BMI2__)
#include <immintrin.h>
#endif

namespace omni {

inline constexpr Bitboard FILE_A = 0x0101010101010101ULL, FILE_H = FILE_A << 7;
inline constexpr Bitboard RANK_1 = 0xFFULL, RANK_8 = RANK_1 << 56;
constexpr Bitboard bb(Square s) { return 1ULL << s; }
constexpr Bitboard file_bb(int f) { return FILE_A << f; }
constexpr Bitboard rank_bb(int r) { return RANK_1 << (8 * r); }
inline int popcount(Bitboard b) { return std::popcount(b); }
inline Square lsb(Bitboard b) { return std::countr_zero(b); }
inline Square msb(Bitboard b) { return 63 - std::countl_zero(b); }
inline Square pop_lsb(Bitboard& b) { Square s = lsb(b); b &= b - 1; return s; }
constexpr bool more_than_one(Bitboard b) { return b & (b - 1); }

constexpr Bitboard shift_up(int c, Bitboard b) { return c == WHITE ? b << 8 : b >> 8; }
constexpr Bitboard shift_east(Bitboard b) { return (b & ~FILE_H) << 1; }
constexpr Bitboard shift_west(Bitboard b) { return (b & ~FILE_A) >> 1; }
constexpr Bitboard pawn_attacks_bb(int c, Bitboard b) {
    Bitboard u = shift_up(c, b);
    return shift_east(u) | shift_west(u);
}

struct Slider {
    Bitboard mask;
    Bitboard* table;
#if !defined(__BMI2__)
    Bitboard magic;
    int shift;
#endif
    size_t index(Bitboard occ) const {
#if defined(__BMI2__)
        return _pext_u64(occ, mask);
#else
        return ((occ & mask) * magic) >> shift;
#endif
    }
};

extern Bitboard PawnAtt[2][64], KnightAtt[64], KingAtt[64];
extern Bitboard Between[64][64];  // squares strictly between, plus the target square
extern Bitboard Line[64][64];     // full line through both squares, 0 if not aligned
extern Slider RookS[64], BishopS[64];

void init_bitboards();

inline Bitboard rook_attacks(Square s, Bitboard occ) { return RookS[s].table[RookS[s].index(occ)]; }
inline Bitboard bishop_attacks(Square s, Bitboard occ) { return BishopS[s].table[BishopS[s].index(occ)]; }
inline Bitboard queen_attacks(Square s, Bitboard occ) { return rook_attacks(s, occ) | bishop_attacks(s, occ); }
inline Bitboard piece_attacks(int pt, Square s, Bitboard occ) {
    switch (pt) {
        case KNIGHT: return KnightAtt[s];
        case BISHOP: return bishop_attacks(s, occ);
        case ROOK: return rook_attacks(s, occ);
        case QUEEN: return queen_attacks(s, occ);
        case KING: return KingAtt[s];
        default: return 0;
    }
}

}  // namespace omni
