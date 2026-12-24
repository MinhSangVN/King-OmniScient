// OmniScient - UCI front end.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <random>
#include <sstream>
#include "../opening/book.h"
#include "evaluate.h"
#include "search.h"
#include "syzygy.h"

#ifndef OMNI_VERSION
#define OMNI_VERSION "dev"
#endif

using namespace omni;

static const char* StartFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

static const char* BenchFens[] = {
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 10",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 11",
    "r1bq1rk1/pp2bppp/2n1pn2/3p4/3P4/2NBPN2/PP3PPP/R1BQ1RK1 w - - 4 9",
    "2rq1rk1/pb1n1ppN/4p3/1pb5/3P1Pn1/P1N5/1PQ1B1PP/R1B2RK1 b - - 0 16",
    "r1bqk2r/pp2bppp/2p5/3pP3/P2Q1P2/2N1B3/1PP3PP/R4RK1 b kq - 0 13",
    "5rk1/q6p/2p3bR/1pPp1rP1/1P1Pp3/P3B1Q1/1K3P2/R7 w - - 93 90",
    "4rrk1/1p1nq3/p7/2p1P1pp/3P2bp/3Q1Bn1/PPPB4/1K2R1NR w - - 40 21",
    "r3k2r/3nnpbp/q2pp1p1/p7/Pp1PPPP1/4BNN1/1P5P/R2Q1RK1 w kq - 0 16",
    "3Qb1k1/1r2ppb1/pN1n2q1/Pp1Pp1Pr/4P2p/4BP2/4B1R1/1R5K b - - 11 40",
    "8/6pk/1p6/8/PP3p1p/5P2/4KP1q/3Q4 w - - 0 1",
    "7k/3p2pp/4q3/8/4Q3/5Kp1/P6b/8 w - - 0 1",
    "8/2p5/8/2kPKp1p/2p4P/2P5/3P4/8 w - - 0 1",
    "8/1p3pp1/7p/5P1P/2k3P1/8/2K2P2/8 w - - 0 1",
    "8/8/1P6/5pr1/8/4R3/7k/2K5 w - - 0 1",
    "8/3k4/8/8/8/4B3/4KB2/2B5 w - - 0 1",
    "6k1/6p1/6Pp/ppp5/3pn2P/1P3K2/1PP2P2/3N4 b - - 0 1",
    "r2qk2r/ppp1b1pp/2n1p3/3pP1n1/3P2b1/2PB1NN1/PP4PP/R1BQK2R w KQkq - 0 1",
};

struct Uci {
    Engine eng;
    Position pos = Position::startpos();
    std::vector<u64> keys{pos.key};
    Book book;
    bool ownBook = false;
    int bookPlies = 24;
    int gamePly = 0;
    std::vector<std::string> sans, ucis;  // moves of the current position command
    Rng rng{std::random_device{}() * 0x9E3779B97F4A7C15ULL ^ u64(Clock::now().time_since_epoch().count())};

    void id() {
        std::cout << "id name OmniScient " OMNI_VERSION "\nid author the OmniScient developers\n\n"
                  << "option name Hash type spin default 16 min 1 max 65536\n"
                  << "option name Threads type spin default 1 min 1 max 256\n"
                  << "option name Clear Hash type button\n"
                  << "option name Ponder type check default false\n"
                  << "option name MultiPV type spin default 1 min 1 max 218\n"
                  << "option name Move Overhead type spin default 20 min 0 max 5000\n"
                  << "option name Skill Level type spin default 20 min 0 max 20\n"
                  << "option name UCI_LimitStrength type check default false\n"
                  << "option name UCI_Elo type spin default 3000 min 1000 max 3000\n"
                  << "option name UCI_ShowWDL type check default false\n"
                  << "option name SyzygyPath type string default <empty>\n"
                  << "option name SyzygyProbeDepth type spin default 1 min 1 max 100\n"
                  << "option name OwnBook type check default false\n"
                  << "option name BookFile type string default <empty>\n"
                  << "option name BookPlies type spin default 24 min 0 max 80\n"
                  << "option name UseNNUE type check default true\n"
                  << "option name EvalFile type string default <embedded>\n";
#ifdef OMNI_TUNE
        std::cout << "option name DisableFeatures type spin default 0 min 0 max 67108863\noption name Experiment type spin default 0 min 0 max 2147483647\n";
#define X(n, d, lo, hi, st) std::cout << "option name " #n " type spin default " << d << " min " << lo << " max " << hi << "\n";
        OMNI_PARAMS(X)
#undef X
#endif
        std::cout << "uciok" << std::endl;
    }

    void setoption(std::istringstream& is) {
        std::string t, name, value;
        is >> t;
        while (is >> t && t != "value") name += (name.empty() ? "" : " ") + t;
        std::getline(is >> std::ws, value);
        while (!value.empty() && (value.back() == '\r' || value.back() == ' ')) value.pop_back();
        eng.wait();
        Options& o = eng.sh.opt;
        std::string key = name;
        for (char& c : key) c = char(tolower(c));
        auto num = [&](int lo, int hi) { return std::clamp(std::atoi(value.c_str()), lo, hi); };
        const bool flag = value == "true" || value == "True" || value == "1";
        if (key == "hash") eng.set_hash(num(1, 65536));
        else if (key == "threads") eng.set_threads(num(1, 256));
        else if (key == "clear hash") eng.sh.tt.clear(o.threads);
        else if (key == "ponder") {}
        else if (key == "multipv") o.multiPv = num(1, 218);
        else if (key == "move overhead") o.moveOverhead = num(0, 5000);
        else if (key == "skill level") o.skill = num(0, 20);
        else if (key == "uci_limitstrength") o.limitStrength = flag;
        else if (key == "uci_elo") o.limitElo = num(1000, 3000);
        else if (key == "uci_showwdl") o.showWdl = flag;
        else if (key == "syzygypath") {
            o.syzygyPath = value;
            syzygy::init(value);
            std::cout << "info string tablebases: up to " << syzygy::Largest << " men" << std::endl;
        } else if (key == "syzygyprobedepth") o.syzygyProbeDepth = num(1, 100);
        else if (key == "ownbook") ownBook = flag;
        else if (key == "bookplies") bookPlies = num(0, 80);
        else if (key == "bookfile") {
            if (value != "<empty>" && !value.empty())
                std::cout << "info string book " << (book.load(value) ? "loaded, entries " + std::to_string(book.size()) : "could not be loaded") << std::endl;
        } else if (key == "usennue") { o.useNnue = flag; eng.sh.tt.clear(o.threads); }
        else if (key == "evalfile") {
            std::string err;
            if (value == "<embedded>" || value.empty()) nnue::load_embedded();
            else if (nnue::load_file(value, &err)) std::cout << "info string network loaded: " << value << std::endl;
            else std::cout << "info string ERROR network " << value << ": " << err << std::endl;
            eng.sh.tt.clear(o.threads);
        }
#ifdef OMNI_TUNE
        else if (key == "disablefeatures") P::Disabled = u32(std::atoi(value.c_str()));
        else if (key == "experiment") P::Experiment = u32(std::atoi(value.c_str()));
#define X(n, d, lo, hi, st) else if (name == #n) { P::n = num(lo, hi); init_search(); }
        OMNI_PARAMS(X)
#undef X
#endif
        else std::cout << "info string unknown option " << name << std::endl;
    }

    void position(std::istringstream& is) {
        eng.wait();
        std::string t, fen;
        is >> t;
        if (t == "startpos") { fen = StartFen; is >> t; }
        else if (t == "fen") while (is >> t && t != "moves") fen += t + " ";
        else return;
        Position p;
        if (!p.set_fen(fen)) { std::cout << "info string invalid fen" << std::endl; return; }
        pos = p;
        keys.assign(1, pos.key);
        sans.clear();
        ucis.clear();
        gamePly = 2 * (pos.fullmove - 1) + pos.stm;
        while (is >> t) {
            const Move m = pos.parse_uci(t);
            if (!m) { std::cout << "info string illegal move " << t << std::endl; break; }
            sans.push_back(pos.san(m));
            ucis.push_back(pos.uci(m));
            pos.make(m);
            gamePly++;
            keys.push_back(pos.key);
        }
    }

    void go(std::istringstream& is) {
        Limits l;
        std::string t;
        bool any = false;
        while (is >> t) {
            if (t == "wtime") is >> l.time[0], any = true;
            else if (t == "btime") is >> l.time[1], any = true;
            else if (t == "winc") is >> l.inc[0];
            else if (t == "binc") is >> l.inc[1];
            else if (t == "movestogo") is >> l.movestogo;
            else if (t == "movetime") is >> l.movetime, any = true;
            else if (t == "depth") is >> l.depth, any = true;
            else if (t == "nodes") is >> l.nodes, any = true;
            else if (t == "softnodes") is >> l.softNodes, any = true;
            else if (t == "mate") is >> l.mate, any = true;
            else if (t == "infinite") l.infinite = true;
            else if (t == "ponder") l.ponder = true;
            else if (t == "perft") {
                int d = 1;
                is >> d;
                std::cout << "\nNodes searched: " << perft(pos, d, true) << std::endl;
                return;
            } else if (t == "searchmoves") while (is >> t) { if (Move m = pos.parse_uci(t)) l.searchmoves.push_back(m); }
        }
        // A clock that ran out is still a clock.
        for (i64& x : l.time) if (any && x < 0) x = 1;
        l.depth = std::clamp(l.depth, 1, MAX_PLY - 1);
        if (!any && !l.ponder) l.infinite = true;
        if (ownBook && !l.infinite && !l.ponder && l.searchmoves.empty() && gamePly < bookPlies) {
            if (Move m = book.pick(pos, rng)) {
                eng.wait();
                std::cout << "info string book move\nbestmove " << pos.uci(m) << std::endl;
                return;
            }
        }
        eng.go(pos, keys, l);
    }

    void bench(int depth) {
        const int saved = eng.sh.opt.threads;
        eng.set_threads(1);
        eng.new_game();
        u64 n = 0;
        const auto t0 = Clock::now();
        for (const char* f : BenchFens) {
            Position p;
            p.set_fen(f);
            Limits l;
            l.depth = depth;
            eng.go(p, {p.key}, l, true);
            eng.wait();
            n += eng.total_nodes();
        }
        const i64 ms = std::max<i64>(1, std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
        std::cout << n << " nodes " << n * 1000 / u64(ms) << " nps" << std::endl;
        if (saved != 1) eng.set_threads(saved);
        eng.new_game();
    }

    void show() {
        for (int r = 7; r >= 0; r--) {
            for (int f = 0; f < 8; f++) std::cout << (pos.board[make_square(f, r)] == NO_PIECE ? '.' : "PNBRQKpnbrqk"[pos.board[make_square(f, r)]]) << ' ';
            std::cout << "\n";
        }
        std::cout << "fen " << pos.fen() << "\nkey " << std::hex << pos.key << std::dec << std::endl;
        for (const BookEntry& e : book.lookup(pos.key)) std::cout << "book " << pos.san(Move(e.move)) << " weight " << e.weight << " score " << e.score << " games " << e.games << "\n";
    }
    // One-line JSON description of the current position, used by the GUI.
    void state() {
        MoveList l;
        pos.generate(l);
        int reps = 0;
        for (size_t i = 0; i + 1 < keys.size(); i++) reps += keys[i] == pos.key;
        const char* result = !l.n && pos.in_check() ? (pos.stm ? "1-0" : "0-1") : !l.n || pos.rule50 >= 100 || reps >= 2 || pos.insufficient_material() ? "1/2-1/2" : "*";
        const char* why = !l.n ? (pos.in_check() ? "checkmate" : "stalemate") : pos.rule50 >= 100 ? "fifty-move rule" : reps >= 2 ? "threefold repetition" : pos.insufficient_material() ? "insufficient material" : "";
        std::cout << "state {\"fen\":\"" << pos.fen() << "\",\"turn\":\"" << (pos.stm ? 'b' : 'w') << "\",\"check\":" << (pos.in_check() ? "true" : "false")
                  << ",\"result\":\"" << result << "\",\"reason\":\"" << why << "\",\"legal\":[";
        for (int i = 0; i < l.n; i++) std::cout << (i ? "," : "") << "\"" << pos.uci(l.m[i]) << "\"";
        std::cout << "],\"moves\":[";
        for (size_t i = 0; i < sans.size(); i++) std::cout << (i ? "," : "") << "{\"uci\":\"" << ucis[i] << "\",\"san\":\"" << sans[i] << "\"}";
        std::cout << "]}" << std::endl;
    }
    // Convert a variation from the current position to SAN without touching the search.
    void san_line(std::istringstream& is) {
        Position p = pos;
        std::string t;
        std::cout << "san";
        while (is >> t) {
            const Move m = p.parse_uci(t);
            if (!m) break;
            std::cout << ' ' << p.san(m);
            p.make(m);
        }
        std::cout << std::endl;
    }
    void eval() {
        eng.wait();
        const int s = pos.stm ? -1 : 1;
        std::cout << "classical " << s * classical_eval(pos);
        if (nnue::Loaded) {
            Options& o = eng.sh.opt;
            const bool u = o.useNnue;
            o.useNnue = true;
            eng.workers[0]->dataMode = true;
            std::cout << " nnue " << s * eng.workers[0]->evaluate_root(pos);
            eng.workers[0]->dataMode = false;
            o.useNnue = u;
        }
        std::cout << " (white's point of view)" << std::endl;
    }

    bool command(const std::string& line) {
        std::istringstream is(line);
        std::string t;
        if (!(is >> t)) return true;
        if (t == "quit") { eng.stop(); eng.wait(); return false; }
        else if (t == "stop") { eng.stop(); eng.wait(); }
        else if (t == "ponderhit") eng.ponderhit();
        else if (t == "uci") id();
        else if (t == "isready") std::cout << "readyok" << std::endl;
        else if (t == "ucinewgame") eng.new_game();
        else if (t == "setoption") setoption(is);
        else if (t == "position") position(is);
        else if (t == "go") go(is);
        else if (t == "bench") { int d = 13; is >> d; bench(d); }
        else if (t == "d") show();
        else if (t == "eval") eval();
        else if (t == "state") state();
        else if (t == "san") san_line(is);
        else if (t == "wait") eng.wait();
        else if (t == "compiler") std::cout << "simd " << nnue::simd_name() << ", network 768x" << nnue::KING_BUCKETS << " -> " << nnue::HIDDEN << "x2 -> 1x" << nnue::OUTPUT_BUCKETS << std::endl;
        else std::cout << "info string unknown command " << t << std::endl;
        return true;
    }
};

// A binary built for a newer CPU would die with SIGILL; tell the user what to run instead.
static bool cpu_ok() {
#if defined(__x86_64__)
    __builtin_cpu_init();
#if defined(__AVX512BW__)
    if (!__builtin_cpu_supports("avx512bw") || !__builtin_cpu_supports("avx512vl")) return false;
#endif
#if defined(__AVX512VNNI__)
    if (!__builtin_cpu_supports("avx512vnni")) return false;
#endif
#if defined(__AVX2__)
    if (!__builtin_cpu_supports("avx2")) return false;
#endif
#if defined(__BMI2__)
    if (!__builtin_cpu_supports("bmi2")) return false;
#endif
#if defined(__POPCNT__)
    if (!__builtin_cpu_supports("popcnt")) return false;
#endif
#endif
    return true;
}

int main(int argc, char** argv) {
    if (!cpu_ok()) {
        std::fprintf(stderr, "This OmniScient binary needs CPU features that are not available; use a build for an older x86-64 level.\n");
        return 1;
    }
    std::ios::sync_with_stdio(false);
    zobrist::init();
    init_search();
    nnue::load_embedded();
    auto u = std::make_unique<Uci>();
    std::cout << "OmniScient " OMNI_VERSION " (" << nnue::simd_name() << ", " << (nnue::Loaded ? "NNUE" : "classical") << ")" << std::endl;
    if (argc > 1) {
        // Arguments are commands separated by commas:  omniscient "position startpos, go depth 10, wait"
        std::string all;
        for (int i = 1; i < argc; i++) all += std::string(argv[i]) + " ";
        std::istringstream is(all);
        std::string c;
        while (std::getline(is, c, ',')) { u->command(c); u->eng.wait(); }
        return 0;
    }
    std::string line;
    while (std::getline(std::cin, line)) if (!u->command(line)) return 0;
    u->eng.stop();
    u->eng.wait();
}
