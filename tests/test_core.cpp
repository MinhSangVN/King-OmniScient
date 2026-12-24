// Core rule tests: perft, key consistency, legality of arbitrary moves, SEE, SAN round trip.
#include <cstdio>
#include <cstring>
#include "../src/position.h"
using namespace omni;

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; std::printf("FAIL %s:%d ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::puts(""); } } while (0)

struct P { const char* fen; int depth; u64 nodes; };
static const P Suite[] = {
    {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 5, 4865609},
    {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603},
    {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 6, 11030083},
    {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 5, 15833292},
    {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487},
    {"r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4, 3894594},
    {"3k4/3p4/8/K1P4r/8/8/8/8 b - - 0 1", 6, 1134888},
    {"8/8/4k3/8/2p5/8/B2P1K2/8 w - - 0 1", 6, 1038514},
    {"8/8/1k6/2b5/2pP4/8/5K2/8 b - d3 0 1", 6, 1440467},
    {"5k2/8/8/8/8/8/8/4K2R w K - 0 1", 6, 661072},
    {"3k4/8/8/8/8/8/8/R3K3 w Q - 0 1", 6, 803711},
    {"r3k2r/1b4bq/8/8/8/8/7B/R3K2R w KQkq - 0 1", 4, 1274206},
    {"r3k2r/8/3Q4/8/8/5q2/8/R3K2R b KQkq - 0 1", 4, 1720476},
    {"2K2r2/4P3/8/8/8/8/8/3k4 w - - 0 1", 6, 3821001},
    {"8/8/1P2K3/8/2n5/1q6/8/5k2 b - - 0 1", 5, 1004658},
    {"4k3/1P6/8/8/8/8/K7/8 w - - 0 1", 6, 217342},
    {"8/P1k5/K7/8/8/8/8/8 w - - 0 1", 6, 92683},
    {"K1k5/8/P7/8/8/8/8/8 w - - 0 1", 6, 2217},
    {"8/k1P5/8/1K6/8/8/8/8 w - - 0 1", 7, 567584},
    {"8/8/2k5/5q2/5n2/8/5K2/8 b - - 0 1", 4, 23527},
};

int main() {
    zobrist::init();
    for (const P& t : Suite) {
        Position p;
        CHECK(p.set_fen(t.fen), "set_fen %s", t.fen);
        u64 n = perft(p, t.depth);
        CHECK(n == t.nodes, "perft %s got %llu want %llu", t.fen, (unsigned long long)n, (unsigned long long)t.nodes);
        CHECK(p.fen() == t.fen || p.ep == NO_SQ, "fen round trip %s -> %s", t.fen, p.fen().c_str());
    }
    std::printf("perft done, %d failures\n", fails);

    // Random games: incremental state equals recomputed state; is_legal agrees with the generator.
    Rng rng(12345);
    u64 positions = 0;
    for (int g = 0; g < 300; g++) {
        Position p;
        p.set_fen(Suite[g % (sizeof Suite / sizeof *Suite)].fen);
        for (int ply = 0; ply < 160; ply++) {
            MoveList all, noisy, quiet;
            p.generate(all);
            p.generate(noisy, GEN_NOISY);
            p.generate(quiet, GEN_QUIET);
            CHECK(all.n == noisy.n + quiet.n, "split generation mismatch %s", p.fen().c_str());
            for (Move m : noisy) CHECK(m.is_noisy() || m.is_promo(), "noisy kind");
            for (Move m : quiet) CHECK(!m.is_noisy(), "quiet kind");
            if (!all.n || p.rule50 >= 100) break;
            if (ply % 4 == 0) {
                int cnt = 0;
                for (int raw = 0; raw < 65536; raw++) {
                    bool l = p.is_legal(Move(u16(raw)));
                    cnt += l;
                    if (l) CHECK(all.contains(Move(u16(raw))), "is_legal accepts %d in %s", raw, p.fen().c_str());
                }
                CHECK(cnt == all.n, "is_legal count %d vs %d %s", cnt, all.n, p.fen().c_str());
            }
            for (Move m : all) {
                Position q = p;
                bool gc = p.gives_check(m);
                q.make(m);
                CHECK(gc == q.in_check(), "gives_check %s %s", p.fen().c_str(), p.uci(m).c_str());
                CHECK(p.parse_san(p.san(m)) == m, "san %s", p.san(m).c_str());
            }
            Move m = all.m[rng.below(all.n)];
            p.make(m);
            Position r;
            r.set_fen(p.fen());
            CHECK(r.key == p.key && r.pawnKey == p.pawnKey && r.minorKey == p.minorKey &&
                  r.nonPawnKey[0] == p.nonPawnKey[0] && r.nonPawnKey[1] == p.nonPawnKey[1], "keys %s", p.fen().c_str());
            CHECK(r.threats == p.threats && r.pinned == p.pinned && r.checkers == p.checkers, "state");
            CHECK(!std::memcmp(r.board, p.board, 64), "board");
            positions++;
        }
    }
    std::printf("random walk: %llu positions, %d failures\n", (unsigned long long)positions, fails);

    struct S { const char* fen; const char* mv; int value; };
    static const S sees[] = {
        {"1k1r4/1pp4p/p7/4p3/8/P5P1/1PP4P/2K1R3 w - - 0 1", "e1e5", 100},
        {"1k1r3q/1ppn3p/p4b2/4p3/8/P2N2P1/1PP1R1BP/2K1Q3 w - - 0 1", "d3e5", -220},
        {"4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1", "e4d5", 100},
        {"4k3/8/2p5/3p4/4P3/8/8/3RK3 w - - 0 1", "e4d5", 100},
        {"4k3/8/2p5/3p4/8/8/8/3RK3 w - - 0 1", "d1d5", -410},
        {"3r1k2/3P4/8/4N3/8/8/8/4K3 w - - 0 1", "e5c6", -0},
        {"5k2/3P4/8/8/8/8/8/4K3 w - - 0 1", "d7d8q", 850},
    };
    for (const S& s : sees) {
        Position p;
        p.set_fen(s.fen);
        Move m = p.parse_uci(s.mv);
        CHECK(p.see_ge(m, s.value), "see >= %d %s", s.value, s.fen);
        CHECK(!p.see_ge(m, s.value + 1), "see < %d %s", s.value + 1, s.fen);
    }
    std::printf(fails ? "CORE TESTS FAILED (%d)\n" : "all core tests passed\n", fails);
    return fails != 0;
}
