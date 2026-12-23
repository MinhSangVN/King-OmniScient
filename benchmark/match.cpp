// OmniScient match runner: gauntlets and SPRT tests between UCI engines.
//
// match --a "cmd=bin/new name=new tc=8+0.08 option.Hash=16" --b "cmd=bin/old name=old tc=8+0.08"
//       [--b ... (gauntlet)] --openings opening/suite.epd --games 1000 --concurrency 2
//       [--sprt 0,5] [--pgn out.pgn] [--json out.json] [--event text] [--seed n] [--no-adjudication]
// Engine limits: tc=SEC+INC | nodes=N | depth=N.   Values with spaces: use '~' for a space.
#include <atomic>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <thread>
#include "arena.h"
using namespace omni;
using namespace omni::arena;

static EngineSpec parse_spec(const std::string& s) {
    EngineSpec e;
    std::istringstream is(s);
    for (std::string t; is >> t;) {
        size_t p = t.find('=');
        if (p == std::string::npos) { fprintf(stderr, "bad engine token %s\n", t.c_str()); exit(1); }
        std::string k = t.substr(0, p), v = t.substr(p + 1);
        for (std::string* x : {&k, &v}) for (char& c : *x) if (c == '~') c = ' ';
        if (k == "cmd") e.cmd = v;
        else if (k == "name") e.name = v;
        else if (k == "nodes") e.nodes = std::stoull(v);
        else if (k == "depth") e.depth = std::stoi(v);
        else if (k == "tc") {
            size_t q = v.find('+');
            e.baseMs = std::stod(v.substr(0, q)) * 1000;
            e.incMs = q == std::string::npos ? 0 : std::stod(v.substr(q + 1)) * 1000;
        } else if (k.rfind("option.", 0) == 0) e.options.push_back({k.substr(7), v});
        else { fprintf(stderr, "unknown engine key %s\n", k.c_str()); exit(1); }
    }
    if (e.name.empty()) e.name = e.cmd;
    return e;
}

int main(int argc, char** argv) {
    zobrist::init();
    EngineSpec a;
    std::vector<EngineSpec> bs;
    std::string openings, pgnPath, jsonPath, event = "OmniScient test";
    int games = 100, conc = 1;
    bool sprt = false;
    double e0 = 0, e1 = 5;
    u64 seed = 1;
    Adjudication adj;
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i];
        auto val = [&] { if (i + 1 >= argc) exit(1); return std::string(argv[++i]); };
        if (k == "--a") a = parse_spec(val());
        else if (k == "--b") bs.push_back(parse_spec(val()));
        else if (k == "--openings") openings = val();
        else if (k == "--games") games = std::stoi(val());
        else if (k == "--concurrency") conc = std::stoi(val());
        else if (k == "--pgn") pgnPath = val();
        else if (k == "--json") jsonPath = val();
        else if (k == "--event") event = val();
        else if (k == "--seed") seed = std::stoull(val());
        else if (k == "--no-adjudication") adj.enabled = false;
        else if (k == "--sprt") { std::string v = val(); sprt = true; sscanf(v.c_str(), "%lf,%lf", &e0, &e1); }
        else { fprintf(stderr, "unknown argument %s\n", k.c_str()); return 1; }
    }
    if (a.cmd.empty() || bs.empty()) { fprintf(stderr, "need --a and --b\n"); return 1; }
    std::vector<std::string> op = load_openings(openings);
    if (op.empty()) { fprintf(stderr, "no openings in '%s'\n", openings.c_str()); return 1; }
    Rng rng(seed);
    for (size_t i = op.size(); i > 1; i--) std::swap(op[i - 1], op[rng.below(u32(i))]);

    struct Tally { Penta p; int w = 0, d = 0, l = 0, forfeits = 0; std::map<std::string, int> reasons; double depth[2] = {}, nps[2] = {}; int stat[2] = {}; };
    std::vector<Tally> tally(bs.size());
    std::map<int, double> half;
    std::mutex mu;
    std::atomic<int> next{0};
    std::atomic<bool> stop{false};
    const double lower = std::log(0.05 / 0.95), upper = -lower;
    FILE* pgn = pgnPath.empty() ? nullptr : fopen(pgnPath.c_str(), "w");
    char date[32];
    time_t now = time(nullptr);
    strftime(date, sizeof date, "%Y.%m.%d", gmtime(&now));
    const auto t0 = Clk::now();
    const int total = games * int(bs.size());

    auto worker = [&] {
        std::unique_ptr<EngineProcess> ea, eb;
        int curB = -1;
        while (!stop) {
            const int g = next++;
            if (g >= total) break;
            const int opp = (g / 2) % int(bs.size());        // interleave opponents, whole pairs
            const int pairNo = g / 2 / int(bs.size());
            const bool swap = g & 1;
            const std::string& fen = op[size_t(pairNo) % op.size()];
            if (!ea) ea = std::make_unique<EngineProcess>(a);
            if (curB != opp) { eb.reset(); eb = std::make_unique<EngineProcess>(bs[size_t(opp)]); curB = opp; }
            EngineProcess &w = swap ? *eb : *ea, &b = swap ? *ea : *eb;
            GameResult r = play_game(w, b, fen, adj);
            const double sa = swap ? 1 - r.white : r.white;
            std::lock_guard lk(mu);
            Tally& t = tally[size_t(opp)];
            (sa == 1 ? t.w : sa == 0 ? t.l : t.d)++;
            t.reasons[r.reason]++;
            t.forfeits += r.forfeit;
            if (r.forfeit) fprintf(stderr, "game %d: %s loses by %s\n", g + 1, (r.white == 0 ? w : b).spec.name.c_str(), r.reason.c_str());
            for (int c = 0; c < 2; c++) { int who = c ^ int(swap); t.depth[who] += r.depth[c]; t.nps[who] += r.nps[c]; t.stat[who] += r.stat[c]; }
            const int pairId = g / 2;
            if (half.count(pairId)) { t.p.n[int(std::lround((half[pairId] + sa) * 2))]++; half.erase(pairId); }
            else half[pairId] = sa;
            if (pgn) {
                const char* res = r.white == 1 ? "1-0" : r.white == 0 ? "0-1" : "1/2-1/2";
                fprintf(pgn, "[Event \"%s\"]\n[Site \"local\"]\n[Date \"%s\"]\n[Round \"%d\"]\n[White \"%s\"]\n[Black \"%s\"]\n[Result \"%s\"]\n[FEN \"%s\"]\n[SetUp \"1\"]\n[PlyCount \"%d\"]\n[Termination \"%s\"]\n\n%s%s\n\n",
                        event.c_str(), date, g + 1, w.spec.name.c_str(), b.spec.name.c_str(), res, fen.c_str(), r.plies, r.reason.c_str(), r.pgnMoves.c_str(), res);
                fflush(pgn);
            }
            const int n = t.w + t.d + t.l;
            const double L = llr(t.p, e0, e1);
            if (n % 20 == 0 || total <= 20) {
                printf("%-16s %5d games  +%d =%d -%d  score %.1f%%  elo %+.1f +/- %.1f", bs[size_t(opp)].name.c_str(), n, t.w, t.d, t.l,
                       100 * (t.w + 0.5 * t.d) / n, elo_of((t.w + 0.5 * t.d) / n), elo_err(t.p));
                if (sprt) printf("  llr %.2f (%.2f, %.2f)", L, lower, upper);
                printf("\n");
                fflush(stdout);
            }
            if (sprt && (L >= upper || L <= lower)) stop = true;
        }
    };
    std::vector<std::thread> th;
    for (int i = 0; i < conc; i++) th.emplace_back(worker);
    for (auto& t : th) t.join();
    if (pgn) fclose(pgn);

    std::ostringstream js;
    js << "{\n  \"engine\": \"" << a.name << "\",\n  \"event\": \"" << event << "\",\n  \"date\": \"" << date << "\",\n  \"concurrency\": " << conc
       << ",\n  \"seconds\": " << int(ms_since(t0) / 1000) << ",\n  \"openings\": \"" << openings << "\",\n  \"results\": [\n";
    for (size_t i = 0; i < bs.size(); i++) {
        Tally& t = tally[i];
        const int n = std::max(1, t.w + t.d + t.l);
        const double L = llr(t.p, e0, e1), s = (t.w + 0.5 * t.d) / n;
        printf("FINAL %s vs %s: %d games +%d =%d -%d (%.2f%%) elo %+.1f +/- %.1f penta [%g %g %g %g %g] depth %.1f/%.1f nps %.0f/%.0f forfeits %d\n", a.name.c_str(),
               bs[i].name.c_str(), n, t.w, t.d, t.l, 100 * s, elo_of(s), elo_err(t.p), t.p.n[0], t.p.n[1], t.p.n[2], t.p.n[3], t.p.n[4],
               t.depth[0] / std::max(1, t.stat[0]), t.depth[1] / std::max(1, t.stat[1]), t.nps[0] / std::max(1, t.stat[0]), t.nps[1] / std::max(1, t.stat[1]), t.forfeits);
        const char* verdict = !sprt ? "none" : L >= upper ? "accepted" : L <= lower ? "rejected" : "inconclusive";
        if (sprt) printf("SPRT [%g, %g] llr %.2f -> %s\n", e0, e1, L, verdict);
        char row[1024];
        auto lim = [](const EngineSpec& e) { std::ostringstream o; if (e.nodes) o << e.nodes << " nodes"; else if (e.depth) o << "depth " << e.depth; else o << e.baseMs / 1000 << "+" << e.incMs / 1000; return o.str(); };
        snprintf(row, sizeof row,
                 "    {\"opponent\": \"%s\", \"limit\": \"%s\", \"opponent_limit\": \"%s\", \"games\": %d, \"wins\": %d, \"draws\": %d, \"losses\": %d, \"score\": %.4f, \"elo\": %.1f, \"error95\": %.1f, "
                 "\"pentanomial\": [%g, %g, %g, %g, %g], \"forfeits\": %d, \"sprt\": {\"bounds\": [%g, %g], \"llr\": %.2f, \"verdict\": \"%s\"}}%s\n",
                 bs[i].name.c_str(), lim(a).c_str(), lim(bs[i]).c_str(), t.w + t.d + t.l, t.w, t.d, t.l, s, elo_of(s), elo_err(t.p), t.p.n[0], t.p.n[1], t.p.n[2], t.p.n[3], t.p.n[4], t.forfeits,
                 e0, e1, sprt ? L : 0.0, verdict, i + 1 < bs.size() ? "," : "");
        js << row;
    }
    js << "  ]\n}\n";
    if (!jsonPath.empty()) std::ofstream(jsonPath) << js.str();
    if (sprt) return llr(tally[0].p, e0, e1) >= upper ? 0 : 2;
    return 0;
}
