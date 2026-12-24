// NNUE tests: incremental accumulators equal a full scalar evaluation from scratch.
#include <cstdio>
#include "../nnue/nnue.h"
using namespace omni;

static int reference(const Position& p) {
    using namespace nnue;
    static i32 acc[2][HIDDEN];
    for (int c = 0; c < 2; c++) {
        for (int i = 0; i < HIDDEN; i++) acc[c][i] = Net.ftB[i];
        for (Square s = 0; s < 64; s++)
            if (p.board[s] != NO_PIECE) for (int i = 0; i < HIDDEN; i++) acc[c][i] += Net.ftW[feature(c, p.king_sq(c), p.board[s], s)][i];
    }
    i64 sum = 0;
    const int ob = output_bucket(popcount(p.occ()));
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < HIDDEN; i++) {
            i64 v = acc[p.stm ^ k][i];
            v = v < 0 ? 0 : v > QA ? QA : v;
            sum += v * v * Net.outW[ob][k * HIDDEN + i];
        }
    return int((sum / QA + Net.outB[ob]) * SCALE / (QA * QB));
}

int main() {
    zobrist::init();
    if (!nnue::load_embedded()) {
        // No network in this build: test the arithmetic with pseudo-random weights.
        Rng r(99);
        for (auto& a : nnue::Net.ftW) for (i16& w : a) w = i16(int(r.below(101)) - 50);
        for (i16& w : nnue::Net.ftB) w = i16(int(r.below(101)) - 20);
        for (auto& a : nnue::Net.outW) for (i16& w : a) w = i16(int(r.below(255)) - 127);
        for (i32& w : nnue::Net.outB) w = i32(r.below(2000));
        std::puts("no embedded network, using random weights");
    }
    static nnue::Accumulators acc;
    Rng rng(4242);
    int fails = 0, evals = 0;
    for (int g = 0; g < 200; g++) {
        Position st[128];
        st[0] = Position::startpos();
        acc.reset(st[0]);
        int d = 0;
        for (int step = 0; step < 400; step++) {
            // Random walk through the tree: descend, take back, null move, evaluate sometimes.
            const u32 a = rng.below(10);
            if (a < 3 && d > 0) { acc.pop(); d--; }
            else if (a == 3 && !st[d].in_check() && d < 100) { st[d + 1] = st[d]; st[d + 1].make_null(); acc.push_null(); d++; }
            else if (d < 100) {
                MoveList l;
                st[d].generate(l);
                if (!l.n) { if (d) { acc.pop(); d--; } continue; }
                DirtyPieces dp;
                st[d + 1] = st[d];
                st[d + 1].make(l.m[rng.below(u32(l.n))], &dp);
                acc.push(st[d + 1], dp);
                d++;
            }
            if (rng.below(3) == 0) {
                evals++;
                const int x = acc.evaluate(st[d]), y = reference(st[d]);
                if (x != y) { if (fails++ < 5) std::printf("mismatch %d vs %d: %s\n", x, y, st[d].fen().c_str()); }
            }
        }
    }
    std::printf("%s: %d evaluations, %d mismatches (%s)\n", fails ? "NNUE TESTS FAILED" : "nnue tests passed", evals, fails, nnue::simd_name());
    return fails != 0;
}
