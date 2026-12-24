// OmniScient self-play data generator.
//
// selfplay --out data/gen1.osg --positions 5000000 --nodes 5000 --threads 2 --generation 1
//          [--openings opening/lines.epd] [--mix 50,35,8,7] [--seed n] [--net file] [--minutes m]
//
// Each game starts from one of four sources so that the data set covers more than normal play:
//   random     start position followed by 8-9 random moves
//   book       a named opening line followed by 2-4 random moves
//   endgame    random legal placement with few pieces and pawns
//   imbalance  book position with an unbalanced exchange of material applied
// Starts that are already lost for one side are discarded.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <mutex>
#include <thread>
#include "../benchmark/arena.h"
#include "../src/search.h"
#include "../training/format.h"
using namespace omni;

static std::atomic<bool> Quit{false};
static void on_signal(int) { Quit = true; }

struct Config {
    std::string out = "data.osg", openings, net;
    u64 positions = 1000000, nodes = 5000, seed = 1;
    int threads = 1, generation = 0, minutes = 0;
    int mix[4] = {50, 35, 8, 7};
};

static bool random_moves(Position& p, Rng& rng, int n) {
    for (int i = 0; i < n; i++) {
        MoveList l;
        p.generate(l);
        if (!l.n) return false;
        p.make(l.m[rng.below(u32(l.n))]);
    }
    MoveList l;
    p.generate(l);
    return l.n > 0;
}

static bool random_endgame(Position& p, Rng& rng) {
    std::memset(p.board, NO_PIECE, 64);
    auto place = [&](int pc) {
        for (int t = 0; t < 100; t++) {
            Square s = Square(rng.below(64));
            if (p.board[s] != NO_PIECE) continue;
            if (type_of(pc) == PAWN && (rank_of(s) == 0 || rank_of(s) == 7)) continue;
            p.board[s] = u8(pc);
            return;
        }
    };
    place(make_piece(0, KING));
    place(make_piece(1, KING));
    const int pawns = 1 + int(rng.below(6)), pieces = int(rng.below(3));
    static const int choice[8] = {KNIGHT, BISHOP, BISHOP, ROOK, ROOK, ROOK, QUEEN, KNIGHT};
    for (int c = 0; c < 2; c++) {
        for (int i = std::max(0, pawns - int(rng.below(2))); i > 0; i--) place(make_piece(c, PAWN));
        for (int i = 0; i < pieces; i++) place(make_piece(c, choice[rng.below(8)]));
    }
    p.stm = u8(rng.below(2));
    p.castling = 0;
    p.ep = NO_SQ;
    p.rule50 = 0;
    p.fullmove = 40;
    std::string f = [&] { Position q = p; q.refresh(); return q.fen(); }();
    if (!p.set_fen(f)) return false;
    MoveList l;
    p.generate(l);
    return l.n > 0;
}

// Swap comparable material: B/N, R for minor+pawn(s), Q for two rooks or three minors.
static bool imbalance(Position& p, Rng& rng) {
    auto drop = [&](int c, int pt) {
        Bitboard b = p.pieces(c, pt);
        if (!b) return false;
        for (int k = int(rng.below(u32(popcount(b)))); k > 0; k--) b &= b - 1;
        Square s = lsb(b);
        p.board[s] = NO_PIECE;
        p.byType[pt] ^= bb(s);
        p.byColor[c] ^= bb(s);
        return true;
    };
    const int c = int(rng.below(2)), o = c ^ 1;
    bool ok = true;
    switch (rng.below(6)) {
        case 0: ok = drop(c, KNIGHT) && drop(o, BISHOP); break;
        case 1: ok = drop(c, ROOK) && drop(o, KNIGHT) && drop(o, PAWN); break;
        case 2: ok = drop(c, ROOK) && drop(o, BISHOP) && drop(o, PAWN); break;
        case 3: ok = drop(c, QUEEN) && drop(o, ROOK) && drop(o, ROOK); break;
        case 4: ok = drop(c, QUEEN) && drop(o, ROOK) && drop(o, BISHOP); break;
        case 5: ok = drop(c, KNIGHT) && drop(o, PAWN) && drop(o, PAWN); break;
    }
    if (!ok) return false;
    std::string f = [&] { Position q = p; q.ep = NO_SQ; q.refresh(); return q.fen(); }();
    if (!p.set_fen(f)) return false;
    MoveList l;
    p.generate(l);
    return l.n > 0;
}

int main(int argc, char** argv) {
    Config cfg;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--out") cfg.out = v;
        else if (k == "--positions") cfg.positions = std::stoull(v);
        else if (k == "--nodes") cfg.nodes = std::stoull(v);
        else if (k == "--threads") cfg.threads = std::stoi(v);
        else if (k == "--generation") cfg.generation = std::stoi(v);
        else if (k == "--openings") cfg.openings = v;
        else if (k == "--seed") cfg.seed = std::stoull(v);
        else if (k == "--net") cfg.net = v;
        else if (k == "--minutes") cfg.minutes = std::stoi(v);
        else if (k == "--mix") sscanf(v.c_str(), "%d,%d,%d,%d", cfg.mix, cfg.mix + 1, cfg.mix + 2, cfg.mix + 3);
        else { fprintf(stderr, "unknown argument %s\n", k.c_str()); return 1; }
    }
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    zobrist::init();
    init_search();
    std::string err;
    if (cfg.net == "classical") nnue::Loaded = false;
    else if (!cfg.net.empty()) { if (!nnue::load_file(cfg.net, &err)) { fprintf(stderr, "network: %s\n", err.c_str()); return 1; } }
    else nnue::load_embedded();
    std::vector<std::string> lines;
    if (!cfg.openings.empty()) lines = arena::load_openings(cfg.openings);
    if (lines.empty()) lines.push_back(Position::startpos().fen());

    FILE* out = fopen(cfg.out.c_str(), "ab");
    if (!out) { perror(cfg.out.c_str()); return 1; }
    if (ftell(out) == 0) fwrite("OSG1\0\0\0\0", 1, 8, out);
    std::mutex mu;
    std::atomic<u64> total{0}, searched{0};
    u64 games = 0, wdl[3] = {}, src[4] = {}, rejected = 0;
    const auto t0 = arena::Clk::now();
    auto lastPrint = t0;

    auto worker = [&](int id) {
        SharedState sh;
        sh.tt.resize(8);
        auto w = std::make_unique<Worker>(sh, 1);  // id != 0: no clock handling
        w->dataMode = true;
        Rng rng(cfg.seed * 1000003 + u64(id) * 7919 + u64(cfg.generation) * 104729);
        const int mixSum = cfg.mix[0] + cfg.mix[1] + cfg.mix[2] + cfg.mix[3];
        std::vector<GameMove> rec;
        while (!Quit && total < cfg.positions) {
            Position p = Position::startpos();
            int s = 0;
            for (int r = int(rng.below(u32(mixSum))); s < 3 && r >= cfg.mix[s]; s++) r -= cfg.mix[s];
            bool ok;
            if (s == SRC_RANDOM) ok = random_moves(p, rng, 8 + int(rng.below(2)));
            else if (s == SRC_ENDGAME) ok = random_endgame(p, rng);
            else {
                p.set_fen(lines[rng.below(u32(lines.size()))]);
                ok = random_moves(p, rng, 2 + int(rng.below(3)));
                if (ok && s == SRC_IMBALANCE) ok = imbalance(p, rng);
            }
            if (!ok) continue;
            p.rule50 = 0;
            const Position startPos = p;

            // Balance check with a slightly deeper search.
            sh.tt.clear();
            w->new_game();
            Limits lim;
            lim.softNodes = cfg.nodes * 2;
            lim.nodes = cfg.nodes * 10;
            w->set_position(p, {});
            w->roots.clear();
            w->run(lim, nullptr);
            searched += w->node_count();
            if (std::abs(w->roots[0].score) > (s == SRC_ENDGAME ? 500 : 300)) { std::lock_guard lk(mu); rejected++; continue; }

            lim.softNodes = cfg.nodes;
            lim.nodes = cfg.nodes * 6;
            std::vector<u64> keys{p.key};
            rec.clear();
            u64 nodes = 0;
            int result = -1, winRun = 0, drawRun = 0, ply = 0;
            while (result < 0) {
                MoveList l;
                p.generate(l);
                if (!l.n) { result = p.in_check() ? (p.stm ? 2 : 0) : 1; break; }
                int reps = 0;
                for (size_t i = 0; i + 1 < keys.size(); i++) reps += keys[i] == p.key;
                if (p.rule50 >= 100 || p.insufficient_material() || reps >= 2 || ply >= 400) { result = 1; break; }
                sh.tt.new_search();
                w->set_position(p, keys);
                w->roots.clear();
                w->run(lim, nullptr);
                nodes += w->node_count();
                const Move m = w->roots[0].move;
                const int sc = w->roots[0].score, ws = p.stm ? -sc : sc;
                rec.push_back({m.v, i16(sc)});
                winRun = std::abs(ws) >= 1800 ? (winRun * ws >= 0 ? winRun + (ws > 0 ? 1 : -1) : 0) : 0;
                drawRun = std::abs(ws) <= 8 && ply >= 70 ? drawRun + 1 : 0;
                if (is_decisive(sc)) { result = ws > 0 ? 2 : 0; break; }
                if (std::abs(winRun) >= 5) { result = ws > 0 ? 2 : 0; break; }
                if (drawRun >= 12) { result = 1; break; }
                p.make(m);
                keys.push_back(p.key);
                ply++;
            }
            GameHeader h{};
            h.start = pack(startPos, 0, result);
            h.plies = u16(rec.size());
            h.source = u8(s);
            h.generation = u8(cfg.generation);
            std::lock_guard lk(mu);
            fwrite(&h, sizeof h, 1, out);
            fwrite(rec.data(), sizeof(GameMove), rec.size(), out);
            total += rec.size();
            searched += nodes;
            games++;
            wdl[result]++;
            src[s]++;
            const double sec = arena::ms_since(t0) / 1000;
            if (arena::ms_since(lastPrint) > 30000) {
                lastPrint = arena::Clk::now();
                fflush(out);
                printf("positions %llu games %llu  %.0f pos/s  W/D/L %.1f/%.1f/%.1f%%  sources %llu/%llu/%llu/%llu rejected %llu\n", (unsigned long long)total.load(),
                       (unsigned long long)games, double(total) / sec, 100.0 * double(wdl[2]) / double(games), 100.0 * double(wdl[1]) / double(games), 100.0 * double(wdl[0]) / double(games),
                       (unsigned long long)src[0], (unsigned long long)src[1], (unsigned long long)src[2], (unsigned long long)src[3], (unsigned long long)rejected);
                fflush(stdout);
            }
            if (cfg.minutes && sec > cfg.minutes * 60) Quit = true;
        }
    };
    std::vector<std::thread> th;
    for (int i = 0; i < cfg.threads; i++) th.emplace_back(worker, i);
    for (auto& t : th) t.join();
    fclose(out);
    const double sec = arena::ms_since(t0) / 1000;
    printf("SPEED %.0f positions/s, %.2f million nodes/s, %.0f nodes per position\n", double(total) / sec, double(searched) / sec / 1e6, double(searched) / double(std::max<u64>(1, total)));
    printf("DONE positions %llu games %llu seconds %.0f nodes %llu generation %d seed %llu\n", (unsigned long long)total.load(), (unsigned long long)games, sec,
           (unsigned long long)cfg.nodes, cfg.generation, (unsigned long long)cfg.seed);
}
