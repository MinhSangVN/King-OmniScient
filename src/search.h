// OmniScient - search: worker threads, histories, time management.
#pragma once
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <thread>
#include <vector>
#include "../nnue/nnue.h"
#include "params.h"
#include "position.h"
#include "tt.h"

namespace omni {

using Clock = std::chrono::steady_clock;

struct Limits {
    i64 time[2] = {0, 0}, inc[2] = {0, 0}, movetime = 0;
    int movestogo = 0, depth = MAX_PLY - 1, mate = 0;
    u64 nodes = 0;      // hard node limit
    u64 softNodes = 0;  // stop between iterations
    bool infinite = false, ponder = false;
    std::vector<Move> searchmoves;
};

struct RootMove {
    explicit RootMove(Move m = MOVE_NONE) : move(m) {}
    Move move;
    int score = -SCORE_INF, prev = -SCORE_INF, avg = SCORE_NONE;
    int tbWdl = SCORE_NONE;  // tablebase value of a tablebase root, -2 .. 2
    int seldepth = 0;
    u64 nodes = 0;
    bool lower = false, upper = false;
    std::vector<Move> pv;
};

struct Options {
    int hashMb = 16, threads = 1, multiPv = 1, moveOverhead = 20, skill = 20, limitElo = 3000;
    bool limitStrength = false, useNnue = true, showWdl = false;
    int syzygyProbeDepth = 1;
    std::string syzygyPath;
};

using PieceTo = i16[12][64];

// Search-statistics tables of one thread.
struct Histories {
    i16 main[2][2][2][4096];         // colour, from attacked?, to attacked?, from-to
    i16 capture[12][64][7];          // piece, to, victim
    PieceTo cont[12][64];            // previous piece-to -> piece-to
    i16 pawn[512][12][64];           // pawn structure -> piece-to
    Move counter[12][64];
    i16 corrPawn[2][16384], corrMinor[2][16384], corrNonPawn[2][2][16384];
    i16 corrCont[12][64][12][64];
    i16 corrCont4[12][64][12][64];
    i16 low[4][4096];                // near the root: ply, from-to
    void clear();
};

struct Stack {
    Position pos;
    int ply;
    Move move, excluded, killer;
    int piece;                // piece that made `move`
    int eval;                 // corrected static eval, SCORE_NONE in check
    int cutoffs;
    int reduction;
    int doubleExt;
    int count;                // number of the move being searched
    bool ttPv, ttHit;
    PieceTo* cont;            // continuation table selected by `move`
};

struct SharedState {
    TranspositionTable tt;
    std::atomic<bool> stop{false}, ponder{false};
    Options opt;
};

class Engine;

class Worker {
public:
    Worker(SharedState& s, int id_) : sh(s), id(id_), h(std::make_unique<Histories>()), acc(std::make_unique<nnue::Accumulators>()) { h->clear(); }
    void new_game() { h->clear(); lastScore = SCORE_NONE; }
    void set_position(const Position& root, const std::vector<u64>& gameKeys);
    // Iterative deepening. The callback (if any) receives each finished iteration.
    void run(const Limits& lim, Engine* master);
    int evaluate_root(const Position& p);  // static evaluation, for tools
    int qsearch_root(const Position& p);   // quiescence score, for data filtering

    u64 node_count() const { return nodes.load(std::memory_order_relaxed); }
    u64 tb_count() const { return tbHits.load(std::memory_order_relaxed); }

    SharedState& sh;
    int id;
    std::vector<RootMove> roots;
    int completedDepth = 0;
    bool dataMode = false;  // self-play: raw network scale, no strength options

private:
    friend class Engine;
    template <bool PV> int search(Stack* ss, int alpha, int beta, int depth, bool cut);
    template <bool PV> int qsearch(Stack* ss, int alpha, int beta);
    int raw_eval(const Position& p);
    int corrected(const Stack* ss, int raw) const;
    int correction(const Stack* ss) const;
    void update_correction(const Stack* ss, int diff, int depth);
    void update_quiet(Stack* ss, Move m, int bonus);
    void update_cont(Stack* ss, int pc, Square to, int bonus);
    int cont_score(const Stack* ss, int pc, Square to) const;
    bool is_draw(const Stack* ss) const;
    bool upcoming_repetition(const Stack* ss) const;
    int draw_score() const { return int(node_count() & 2) - 1; }
    void do_move(Stack* ss, Move m);
    void do_null(Stack* ss);
    void undo(bool null);
    bool check_stop();
    void count_node() { nodes.store(nodes.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }

    std::unique_ptr<Histories> h;
    std::unique_ptr<nnue::Accumulators> acc;
    std::atomic<u64> nodes{0}, tbHits{0};
    std::vector<u64> keys;  // game history followed by the current line
    Stack stackMem[MAX_PLY + 12];
    Move pvTable[MAX_PLY + 2][MAX_PLY + 2];
    int pvLen[MAX_PLY + 2];
    int rootDepth = 0, selDepth = 0, pvIdx = 0, rootDelta = 1, nmpMinPly = 0;
    Limits lim;
    i64 softMs = 0, hardMs = 0;
    Clock::time_point start;
    bool stopped = false;
    int lastScore = SCORE_NONE;  // from the previous move, for time management
    friend struct MovePicker;
};

class Engine {
public:
    Engine();
    ~Engine();
    void set_threads(int n);
    void set_hash(int mb) { wait(); sh.opt.hashMb = mb; sh.tt.resize(size_t(mb), sh.opt.threads); }
    void new_game();
    void go(const Position& pos, const std::vector<u64>& keys, const Limits& lim, bool silent = false);
    void stop() { sh.ponder = false; sh.stop = true; }
    void ponderhit();
    void wait() { if (driver.joinable()) driver.join(); }
    u64 total_nodes() const;
    u64 total_tb() const;
    void report(const Worker& w, int depth, int multi) const;

    SharedState sh;
    std::vector<std::unique_ptr<Worker>> workers;
    Move best, ponderMove;
    int bestScore = 0;
    bool silent = false;
    Clock::time_point startTime;
private:
    friend class Worker;
    std::thread driver;
};

void init_search();
// Win/draw/loss model (per mille), fitted on self-play data.
void wdl_model(int score, int& w, int& d, int& l);

}  // namespace omni
