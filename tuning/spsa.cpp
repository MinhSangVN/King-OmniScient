// OmniScient SPSA tuner.
//
// spsa --engine bin/omniscient-tune --openings opening/suite.epd [--tc 2+0.02 | --nodes 8000]
//      [--iterations 2000] [--pairs 1] [--concurrency 2] [--params LmrQuietBase,LmrQuietDiv,...]
//      [--state tuning/state.json] [--rate 0.03] [--seed n]
//
// Simultaneous Perturbation Stochastic Approximation (Spall). Every iteration perturbs all
// parameters at once by +-c_k*step, plays theta+ against theta- with colours reversed and moves
// theta along the measured direction. Parameter names, ranges and steps come from src/params.h.
// Results are proposals only: they must pass an SPRT against the current values.
#include <atomic>
#include <cstdio>
#include <mutex>
#include <set>
#include <thread>
#include "../benchmark/arena.h"
#include "../src/params.h"
using namespace omni;
using namespace omni::arena;

struct Param { std::string name; double value, start, lo, hi, step; };

int main(int argc, char** argv) {
    zobrist::init();
    std::string engine = "bin/omniscient-tune", openings = "opening/suite.epd", only, state = "tuning/state.json";
    EngineSpec spec;
    int iters = 1000, pairs = 1, conc = 2;
    double rate = 0.03;
    u64 seed = 7;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--engine") engine = v;
        else if (k == "--openings") openings = v;
        else if (k == "--tc") { size_t q = v.find('+'); spec.baseMs = std::stod(v.substr(0, q)) * 1000; spec.incMs = q == std::string::npos ? 0 : std::stod(v.substr(q + 1)) * 1000; }
        else if (k == "--nodes") spec.nodes = std::stoull(v);
        else if (k == "--iterations") iters = std::stoi(v);
        else if (k == "--pairs") pairs = std::stoi(v);
        else if (k == "--concurrency") conc = std::stoi(v);
        else if (k == "--params") only = v;
        else if (k == "--state") state = v;
        else if (k == "--rate") rate = std::stod(v);
        else if (k == "--seed") seed = std::stoull(v);
        else { fprintf(stderr, "unknown argument %s\n", k.c_str()); return 1; }
    }
    if (!spec.nodes && !spec.baseMs) spec.nodes = 8000;
    std::set<std::string> want;
    std::istringstream is(only);
    for (std::string t; std::getline(is, t, ',');) want.insert(t);
    std::vector<Param> P;
#define X(n, d, lo, hi, st) if (want.empty() || want.count(#n)) P.push_back({#n, double(d), double(d), double(lo), double(hi), double(st)});
    OMNI_PARAMS(X)
#undef X
    std::vector<std::string> op = load_openings(openings);
    if (op.empty() || P.empty()) { fprintf(stderr, "no openings or parameters\n"); return 1; }
    printf("tuning %zu parameters, %d iterations of %d game pair(s)\n", P.size(), iters, pairs);
    spec.cmd = engine;
    spec.options = {{"Hash", "8"}};

    // Spall's gain sequences, normalised so that `step` is the perturbation and `rate` the
    // learning rate at the last iteration.
    const double alpha = 0.602, gamma = 0.101, A = 0.1 * iters;
    std::mutex mu;
    std::atomic<int> next{0};
    double sum = 0;
    int finished = 0, wdl[3] = {};
    Adjudication adj;
    adj.winScore = 500;
    adj.winCount = 4;
    adj.drawPly = 60;

    auto save = [&](int k) {
        FILE* f = fopen(state.c_str(), "w");
        if (!f) return;
        fprintf(f, "{\n  \"iterations_done\": %d,\n  \"iterations_planned\": %d,\n  \"games\": %d,\n  \"limit\": \"%s\",\n  \"parameters\": {\n", k, iters, 2 * pairs * k,
                spec.nodes ? (std::to_string(spec.nodes) + " nodes").c_str() : (std::to_string(int(spec.baseMs)) + "+" + std::to_string(int(spec.incMs)) + " ms").c_str());
        for (size_t i = 0; i < P.size(); i++)
            fprintf(f, "    \"%s\": {\"start\": %g, \"value\": %.2f}%s\n", P[i].name.c_str(), P[i].start, P[i].value, i + 1 < P.size() ? "," : "");
        fprintf(f, "  }\n}\n");
        fclose(f);
    };
    auto worker = [&](int id) {
        EngineProcess a(spec), b(spec);
        Rng rng(seed * 7919 + u64(id));
        while (true) {
            const int k = next++;
            if (k >= iters) break;
            const double ck = std::pow(double(iters) / (k + 1), gamma), ak = rate * std::pow((A + iters) / (A + k + 1), alpha);
            std::vector<int> d(P.size());
            {
                std::lock_guard lk(mu);
                for (size_t i = 0; i < P.size(); i++) {
                    d[i] = rng.next() & 1 ? 1 : -1;
                    const double c = std::max(ck * P[i].step, 0.5);
                    auto put = [&](EngineProcess& e, double v) {
                        v = std::clamp(v, P[i].lo, P[i].hi);
                        // Stochastic rounding keeps small steps of coarse integer parameters visible.
                        e.option(P[i].name, std::to_string(int(std::floor(v + rng.unit()))));
                    };
                    put(a, P[i].value + d[i] * c);
                    put(b, P[i].value - d[i] * c);
                }
            }
            double s = 0;  // points of theta+ minus points of theta-
            int local[3] = {};
            for (int p = 0; p < pairs; p++) {
                const std::string& fen = op[rng.below(u32(op.size()))];
                const double g1 = play_game(a, b, fen, adj).white, g2 = 1 - play_game(b, a, fen, adj).white;
                s += (2 * g1 - 1) + (2 * g2 - 1);
                local[int(g1 * 2)]++;
                local[int(g2 * 2)]++;
            }
            std::lock_guard lk(mu);
            for (size_t i = 0; i < P.size(); i++) {
                const double c = std::max(ck * P[i].step, 0.5);
                // Update in units of the perturbation, so parameters of any scale move alike.
                P[i].value = std::clamp(P[i].value + ak * c * s * d[i], P[i].lo, P[i].hi);
            }
            sum += s;
            for (int i = 0; i < 3; i++) wdl[i] += local[i];
            if (++finished % 50 == 0) {
                printf("iteration %d/%d  W/D/L of theta+ %d/%d/%d\n", finished, iters, wdl[2], wdl[1], wdl[0]);
                fflush(stdout);
                save(finished);
            }
        }
    };
    std::vector<std::thread> t;
    for (int i = 0; i < conc; i++) t.emplace_back(worker, i);
    for (auto& x : t) x.join();
    save(finished);
    for (auto& p : P) printf("%-18s %8g -> %.1f\n", p.name.c_str(), p.start, p.value);
}
