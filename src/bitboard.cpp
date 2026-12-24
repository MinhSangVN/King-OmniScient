#include "bitboard.h"

namespace omni {

Bitboard PawnAtt[2][64], KnightAtt[64], KingAtt[64], Between[64][64], Line[64][64];
Slider RookS[64], BishopS[64];
static Bitboard RookTable[102400], BishopTable[5248];

static Bitboard slow_slide(Square s, Bitboard occ, const int (*dirs)[2]) {
    Bitboard out = 0;
    for (int d = 0; d < 4; d++) {
        int f = file_of(s) + dirs[d][0], r = rank_of(s) + dirs[d][1];
        while (f >= 0 && f < 8 && r >= 0 && r < 8) {
            Bitboard b = bb(make_square(f, r));
            out |= b;
            if (occ & b) break;
            f += dirs[d][0];
            r += dirs[d][1];
        }
    }
    return out;
}

static const int RookDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
static const int BishopDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};

static void init_slider(Slider* sl, Bitboard* table, const int (*dirs)[2]) {
#if !defined(__BMI2__)
    Rng rng(0x0A11CE5ULL);
    static Bitboard occs[4096], refs[4096];
    static int epoch[4096];
    int attempt = 0;
    for (int& e : epoch) e = 0;
#endif
    for (Square s = 0; s < 64; s++) {
        Bitboard edges = ((RANK_1 | RANK_8) & ~rank_bb(rank_of(s))) | ((FILE_A | FILE_H) & ~file_bb(file_of(s)));
        Slider& m = sl[s];
        m.mask = slow_slide(s, 0, dirs) & ~edges;
        m.table = table;
        int bits = popcount(m.mask);
#if defined(__BMI2__)
        Bitboard sub = 0;
        do {
            m.table[m.index(sub)] = slow_slide(s, sub, dirs);
            sub = (sub - m.mask) & m.mask;
        } while (sub);
#else
        m.shift = 64 - bits;
        int n = 0;
        Bitboard sub = 0;
        do {
            occs[n] = sub;
            refs[n++] = slow_slide(s, sub, dirs);
            sub = (sub - m.mask) & m.mask;
        } while (sub);
        for (bool ok = false; !ok;) {
            do m.magic = rng.next() & rng.next() & rng.next();
            while (popcount((m.mask * m.magic) >> 56) < 6);
            attempt++;
            ok = true;
            for (int i = 0; i < n && ok; i++) {
                size_t idx = m.index(occs[i]);
                if (epoch[idx] != attempt) {
                    epoch[idx] = attempt;
                    m.table[idx] = refs[i];
                } else if (m.table[idx] != refs[i]) ok = false;
            }
        }
#endif
        table += size_t(1) << bits;
    }
}

void init_bitboards() {
    static bool done = false;
    if (done) return;
    done = true;
    auto step = [](Square s, int df, int dr) -> Bitboard {
        int f = file_of(s) + df, r = rank_of(s) + dr;
        return f >= 0 && f < 8 && r >= 0 && r < 8 ? bb(make_square(f, r)) : 0;
    };
    for (Square s = 0; s < 64; s++) {
        PawnAtt[WHITE][s] = step(s, 1, 1) | step(s, -1, 1);
        PawnAtt[BLACK][s] = step(s, 1, -1) | step(s, -1, -1);
        for (int a = -2; a <= 2; a++)
            for (int b = -2; b <= 2; b++) {
                if (abs(a * b) == 2) KnightAtt[s] |= step(s, a, b);
                if ((a || b) && abs(a) <= 1 && abs(b) <= 1) KingAtt[s] |= step(s, a, b);
            }
    }
    init_slider(RookS, RookTable, RookDirs);
    init_slider(BishopS, BishopTable, BishopDirs);
    for (Square a = 0; a < 64; a++)
        for (Square b = 0; b < 64; b++) {
            Between[a][b] = bb(b);
            if (a == b) continue;
            if (rook_attacks(a, 0) & bb(b)) {
                Between[a][b] |= rook_attacks(a, bb(b)) & rook_attacks(b, bb(a));
                Line[a][b] = (rook_attacks(a, 0) & rook_attacks(b, 0)) | bb(a) | bb(b);
            } else if (bishop_attacks(a, 0) & bb(b)) {
                Between[a][b] |= bishop_attacks(a, bb(b)) & bishop_attacks(b, bb(a));
                Line[a][b] = (bishop_attacks(a, 0) & bishop_attacks(b, 0)) | bb(a) | bb(b);
            }
        }
}

}  // namespace omni
