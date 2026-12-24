// OmniScient label quality probe: how close do cheap search scores get to a deep search?
//
// label-quality --data x.osg [--samples 4000] [--reference 60000] [--threads 2]
//
// Samples quiet positions from self-play games, scores them with several soft node limits and
// compares each score with a deep reference search in win-probability space. Used to choose the
// node budget of self-play: positions per second against label error.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <thread>
#include "../benchmark/arena.h"
#include "../src/search.h"
#include "format.h"
using namespace omni;

int main(int argc, char** argv) {
    std::string data;
    size_t samples = 4000;
    u64 reference = 60000;
    int threads = 2;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string k = argv[i], v = argv[i + 1];
        if (k == "--data") data = v;
        else if (k == "--samples") samples = std::stoull(v);
        else if (k == "--reference") reference = std::stoull(v);
        else if (k == "--threads") threads = std::stoi(v);
        else { fprintf(stderr, "unknown argument %s\n", k.c_str()); return 1; }
    }
    zobrist::init();
    init_search();
    nnue::load_embedded();
    std::vector<Position> all;
    Rng rng(99);
    if (!for_each_game(data, [&](const GameHeader& h, const std::vector<GameMove>& mv) {
            Position p = unpack(h.start);
            for (const GameMove& g : mv) {
                const Move m(g.move);
                if (!p.is_legal(m)) break;
                if (!p.in_check() && !m.is_noisy() && std::abs(g.score) <= 3000 && rng.below(40) == 0) all.push_back(p);
                p.make(m);
            }
        })) { fprintf(stderr, "cannot read %s\n", data.c_str()); return 1; }
    for (size_t i = all.size(); i > 1; i--) std::swap(all[i - 1], all[rng.below(u32(i))]);
    if (all.size() > samples) all.resize(samples);

    const std::vector<u64> budgets = {1, 25, 50, 100, 250, 500, 1000, 2500, 5000};
    const size_t C = budgets.size() + 1;  // column 0: static evaluation
    std::vector<double> se(C), nodes(C);
    size_t used = 0;
    std::atomic<size_t> next{0};
    std::mutex mu;
    auto wp = [](int s) { return 1.0 / (1.0 + std::exp(-s / 400.0)); };
    auto work = [&] {
        SharedState sh;
        sh.tt.resize(4);
        auto w = std::make_unique<Worker>(sh, 1);
        w->dataMode = true;
        auto score = [&](const Position& p, u64 n, double& spent) {
            sh.tt.clear();
            w->new_game();
            Limits lim;
            lim.softNodes = n;
            lim.nodes = n * 6 + 200;
            w->set_position(p, {});
            w->roots.clear();
            w->run(lim, nullptr);
            spent = double(w->node_count());
            return w->roots[0].score;
        };
        for (size_t i; (i = next++) < all.size();) {
            double spent;
            const double ref = wp(score(all[i], reference, spent));
            std::vector<double> e(C), nn(C);
            e[0] = wp(w->evaluate_root(all[i])) - ref;
            for (size_t b = 0; b < budgets.size(); b++) e[b + 1] = wp(score(all[i], budgets[b], nn[b + 1])) - ref;
            std::lock_guard lk(mu);
            for (size_t c = 0; c < C; c++) se[c] += e[c] * e[c], nodes[c] += nn[c];
            used++;
        }
    };
    std::vector<std::thread> th;
    for (int i = 0; i < threads; i++) th.emplace_back(work);
    for (auto& t : th) t.join();
    printf("%zu positions, reference %llu nodes\n%-12s %12s %14s %18s\n", used, (unsigned long long)reference, "soft nodes", "mean nodes", "error (rms)", "variance removed");
    for (size_t c = 0; c < C; c++)
        printf("%-12s %12.0f %14.4f %17.1f%%\n", c ? std::to_string(budgets[c - 1]).c_str() : "static eval", nodes[c] / double(used), std::sqrt(se[c] / double(used)), 100 * (1 - se[c] / se[0]));
}
