// OmniScient - classical evaluation (generation 0 teacher).
// Terms are deliberately simple and formula-driven: tapered material, analytic piece-square
// tables, mobility, pawn structure, king safety, and a few piece-placement bonuses.
#include "evaluate.h"
#include <algorithm>

namespace omni {
namespace {

struct S {
    int mg, eg;
    constexpr S operator+(S o) const { return {mg + o.mg, eg + o.eg}; }
    constexpr S operator-(S o) const { return {mg - o.mg, eg - o.eg}; }
    constexpr S operator*(int k) const { return {mg * k, eg * k}; }
    S& operator+=(S o) { mg += o.mg; eg += o.eg; return *this; }
    S& operator-=(S o) { mg -= o.mg; eg -= o.eg; return *this; }
};

constexpr S Material[6] = {{82, 100}, {330, 295}, {350, 315}, {475, 540}, {1010, 980}, {0, 0}};
constexpr int Phase[6] = {0, 1, 1, 2, 4, 0};

constexpr int center(int f) { return f < 4 ? f : 7 - f; }  // 0 edge .. 3 centre

// Piece-square value from white's point of view, produced by formulas instead of a table dump.
constexpr S psq_formula(int pt, int s) {
    const int f = file_of(s), r = rank_of(s), cf = center(f), cr = center(r);
    switch (pt) {
        case PAWN: {
            constexpr int adv[8] = {0, 0, 2, 10, 22, 45, 80, 0}, advEg[8] = {0, 0, 4, 14, 32, 70, 125, 0};
            int mg = adv[r] + (r >= 2 ? (cf - 1) * 5 : 0) + (r == 3 && cf == 3 ? 14 : 0) - (r == 1 && cf == 3 ? 12 : 0) +
                     (r == 1 && f >= 5 ? 8 : 0);
            return {mg, advEg[r] - cf * 2};
        }
        case KNIGHT: return {-44 + 12 * cf + 11 * cr + (r >= 3 && r <= 5 ? 9 : 0) - (r == 0 ? 6 : 0), -38 + 11 * cf + 9 * cr};
        case BISHOP: return {-18 + 6 * cf + 6 * cr - (r == 0 ? 9 : 0) + (r == 1 && (f == 1 || f == 6) ? 12 : 0), -14 + 5 * cf + 4 * cr};
        case ROOK: return {-8 + 5 * cf + (r == 6 ? 18 : 0) + (r == 7 ? 6 : 0) - (r >= 2 && r <= 4 ? 7 : 0), (r >= 4 ? 7 : 0) + (r == 6 ? 9 : 0)};
        case QUEEN: return {-10 + 3 * cf + 3 * cr - (r >= 3 && r <= 5 ? 4 : 0), -28 + 11 * cf + 9 * cr};
        case KING: {
            int mg = r == 0 ? (f == 6 ? 34 : f == 7 ? 24 : f == 1 ? 32 : f == 0 ? 20 : f == 2 ? 14 : f == 5 ? -4 : -10)
                            : -22 * r - 8 * cf;
            return {std::max(mg, -90), -52 + 17 * cf + 17 * cr + (r >= 3 && r <= 5 ? 6 : 0)};
        }
    }
    return {0, 0};
}

struct Psqt {
    S v[6][64]{};
    constexpr Psqt() { for (int p = 0; p < 6; p++) for (int s = 0; s < 64; s++) v[p][s] = psq_formula(p, s) + Material[p]; }
};
constexpr Psqt PSQT;

constexpr S MobPer[6] = {{0, 0}, {5, 5}, {5, 6}, {3, 6}, {2, 5}, {0, 0}};
constexpr int MobBase[6] = {0, 4, 6, 7, 13, 0};
constexpr int PassMg[8] = {0, 2, 4, 10, 28, 55, 95, 0}, PassEg[8] = {0, 10, 16, 34, 62, 110, 175, 0};
constexpr int AttackW[6] = {0, 20, 20, 32, 52, 0};

Bitboard front_span(int c, Square s) {
    Bitboard f = file_bb(file_of(s));
    f |= shift_east(f) | shift_west(f);
    int r = rank_of(s);
    return c == WHITE ? (r == 7 ? 0 : f & (~0ULL << (8 * (r + 1)))) : (r == 0 ? 0 : f & ((1ULL << (8 * r)) - 1));
}

}  // namespace

int classical_eval(const Position& p) {
    S total{0, 0};
    int phase = 0;
    const Bitboard all = p.occ();
    const Bitboard pawnAtt[2] = {pawn_attacks_bb(WHITE, p.pieces(WHITE, PAWN)), pawn_attacks_bb(BLACK, p.pieces(BLACK, PAWN))};
    for (int c = 0; c < 2; c++) {
        S s{0, 0};
        const int them = c ^ 1;
        const Bitboard own = p.pieces(c, PAWN), opp = p.pieces(them, PAWN);
        const Square ek = p.king_sq(them), k = p.king_sq(c);
        const Bitboard zone = KingAtt[ek] | bb(ek) | shift_up(them, KingAtt[ek]);
        const Bitboard safe = ~(pawnAtt[them] | own | bb(k));
        int attackers = 0, danger = 0;

        for (Bitboard b = own; b;) {
            Square q = pop_lsb(b);
            const int r = rank_of(relative(c, q)), f = file_of(q);
            s += PSQT.v[PAWN][relative(c, q)];
            const Bitboard adj = shift_east(file_bb(f)) | shift_west(file_bb(f));
            if (!(own & adj)) s -= S{11, 14};
            if (own & file_bb(f) & front_span(c, q)) s -= S{8, 22};
            if (pawnAtt[c] & bb(q)) s += S{7, 6};
            if (!(front_span(c, q) & opp) && !(own & file_bb(f) & front_span(c, q))) {
                s += S{PassMg[r], PassEg[r]};
                Square stop = c == WHITE ? q + 8 : q - 8;
                auto dist = [](Square a, Square b2) { return std::max(abs(file_of(a) - file_of(b2)), abs(rank_of(a) - rank_of(b2))); };
                if (r >= 3) s += S{0, (dist(ek, stop) * 5 - dist(k, stop) * 2) * (r - 2)};
                if (r >= 3 && (all & bb(stop))) s -= S{6, 9 * (r - 2)};
            }
        }
        for (int pt = KNIGHT; pt <= QUEEN; pt++)
            for (Bitboard b = p.pieces(c, pt); b;) {
                Square q = pop_lsb(b);
                phase += Phase[pt];
                s += PSQT.v[pt][relative(c, q)];
                Bitboard occ = all;
                if (pt == BISHOP) occ ^= p.pieces(c, QUEEN);
                if (pt == ROOK) occ ^= p.pieces(c, QUEEN) | p.pieces(c, ROOK);
                const Bitboard a = piece_attacks(pt, q, occ | bb(q));
                s += MobPer[pt] * (popcount(a & safe) - MobBase[pt]);
                if (a & zone) { attackers++; danger += AttackW[pt] + 8 * popcount(a & zone & ~pawnAtt[them]); }
                if ((a & p.byColor[them] & ~opp) && pt < ROOK) s += S{8, 8};
                if (pt <= BISHOP && (pawnAtt[c] & bb(q)) && rank_of(relative(c, q)) >= 3 && !(front_span(c, q) & ~file_bb(file_of(q)) & opp))
                    s += pt == KNIGHT ? S{26, 16} : S{14, 8};
                if (pt == ROOK) {
                    const Bitboard f = file_bb(file_of(q));
                    if (!(f & own)) s += (f & opp) ? S{13, 8} : S{30, 12};
                }
                if (pawnAtt[them] & bb(q)) s -= S{38, 34};
            }
        if (more_than_one(p.pieces(c, BISHOP))) s += S{26, 48};
        s += PSQT.v[KING][relative(c, k)];
        // Pawn shelter.
        const Bitboard kf = file_bb(file_of(k)) | shift_east(file_bb(file_of(k))) | shift_west(file_bb(file_of(k)));
        const Bitboard shield = own & kf & (c == WHITE ? rank_bb(1) | rank_bb(2) : rank_bb(6) | rank_bb(5));
        s += S{11 * std::min(popcount(shield), 3), 0};
        if (!(own & file_bb(file_of(k)))) s -= S{20, 0};
        if (attackers >= 2) {
            if (p.pieces(c, QUEEN) == 0) danger /= 3;
            s += S{std::min(danger * danger / 110, 420), std::min(danger / 6, 60)};
        }
        if (c == WHITE) total += s; else total -= s;
    }
    phase = std::min(phase, 24);
    int eg = total.eg;
    // Drawish endings: no pawns for the stronger side, or opposite-coloured bishops only.
    const int strong = eg > 0 ? WHITE : BLACK;
    if (!p.pieces(strong, PAWN)) {
        auto np = [&](int c) { int v = 0; for (int pt = KNIGHT; pt <= QUEEN; pt++) v += popcount(p.pieces(c, pt)) * SeeValue[pt]; return v; };
        if (np(strong) - np(strong ^ 1) <= 350) eg /= 6;
    } else if (popcount(p.byType[BISHOP]) == 2 && more_than_one(p.byType[BISHOP]) && p.pieces(0, BISHOP) && p.pieces(1, BISHOP) &&
               !(p.byType[KNIGHT] | p.byType[ROOK] | p.byType[QUEEN])) {
        constexpr Bitboard dark = 0xAA55AA55AA55AA55ULL;
        if (popcount(p.byType[BISHOP] & dark) == 1) eg /= 2;
    }
    int v = (total.mg * phase + eg * (24 - phase)) / 24;
    return (p.stm == WHITE ? v : -v) + 14;
}

}  // namespace omni
