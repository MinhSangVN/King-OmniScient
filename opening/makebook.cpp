// OmniScient opening tools.
//
// makebook book  --lines opening/lines.tsv --out opening/omniscient.osb [--nodes 40000] [--threads 2] [--games a.pgn,b.pgn] [--extend 2]
//     Builds the move graph of all named lines, evaluates every edge with the engine, backs the
//     scores up through the graph and turns them into sampling weights. Game results (--games)
//     move the weights towards lines that scored well. Leaves are extended by engine moves.
// makebook suite --lines opening/lines.epd --out opening/suite.epd [--nodes 40000] [--max 90]
//     Keeps balanced positions for engine matches.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include "../benchmark/arena.h"
#include "../src/search.h"
#include "book.h"
using namespace omni;

struct Node {
    Position pos;
    int score = SCORE_NONE;                // own search, side to move relative
    int backed = SCORE_NONE;
    std::map<u16, int> moves;              // move -> number of named lines through it
    std::map<u16, std::pair<double, int>> results;  // move -> (points, games) for the mover
    Move engineMove;
    int visiting = 0;
};
static std::unordered_map<u64, Node> G;

static void analyse(const std::vector<Node*>& todo, u64 nodes, int threads) {
    std::atomic<size_t> next{0};
    std::vector<std::thread> t;
    for (int i = 0; i < threads; i++)
        t.emplace_back([&] {
            SharedState sh;
            sh.tt.resize(16);
            Worker w(sh, 1);
            for (size_t k; (k = next++) < todo.size();) {
                Limits l;
                l.softNodes = nodes;
                l.nodes = nodes * 8;
                sh.tt.new_search();
                w.set_position(todo[k]->pos, {});
                w.roots.clear();
                w.run(l, nullptr);
                todo[k]->score = w.roots.empty() ? (todo[k]->pos.in_check() ? -SCORE_MATE : 0) : w.roots[0].score;
                todo[k]->engineMove = w.roots.empty() ? MOVE_NONE : w.roots[0].move;
                if (k % 2000 == 0) { fprintf(stderr, "analysed %zu / %zu\n", k, todo.size()); }
            }
        });
    for (auto& x : t) x.join();
}

static int back_up(Node& n, int depth = 0) {
    if (n.backed != SCORE_NONE) return n.backed;
    if (n.visiting || depth > 80) return n.score;
    n.visiting = 1;
    int best = -SCORE_INF;
    for (auto& [mv, cnt] : n.moves) {
        Position q = n.pos;
        q.make(Move(mv));
        auto it = G.find(q.key);
        if (it != G.end()) best = std::max(best, -back_up(it->second, depth + 1));
    }
    n.visiting = 0;
    // Theory below a node counts half; the direct search guards against bad side lines.
    return n.backed = best == -SCORE_INF ? n.score : (best + n.score) / 2;
}

static void read_games(const std::string& path) {
    std::ifstream f(path);
    std::string l, result, fen, body;
    auto flush = [&] {
        if (body.empty()) return;
        Position p = Position::startpos();
        if (!fen.empty()) p.set_fen(fen);
        const double white = result == "1-0" ? 1 : result == "0-1" ? 0 : 0.5;
        std::istringstream is(body);
        int brace = 0;
        for (std::string t; is >> t;) {
            if (t.front() == '{') brace = 1;
            if (brace) { if (t.back() == '}') brace = 0; continue; }
            if (isdigit(t[0]) && t.find('.') != std::string::npos) continue;
            const Move m = p.parse_san(t);
            if (!m) break;
            auto it = G.find(p.key);
            if (it != G.end()) { auto& r = it->second.results[m.v]; r.first += p.stm ? 1 - white : white; r.second++; }
            p.make(m);
        }
        body.clear();
        fen.clear();
    };
    while (std::getline(f, l)) {
        if (!l.empty() && l[0] == '[') {
            if (!body.empty()) flush();
            size_t a = l.find('"'), b = l.rfind('"');
            const std::string v = l.substr(a + 1, b - a - 1);
            if (l.rfind("[Result ", 0) == 0) result = v;
            if (l.rfind("[FEN ", 0) == 0) fen = v;
        } else body += " " + l;
    }
    flush();
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "makebook book|suite ...\n"); return 1; }
    const std::string mode = argv[1];
    std::string lines, out, games, net;
    u64 nodes = 40000;
    int threads = 2, maxAbs = 90, extend = 2;
    for (int i = 2; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--lines") lines = v;
        else if (k == "--out") out = v;
        else if (k == "--nodes") nodes = std::stoull(v);
        else if (k == "--threads") threads = std::stoi(v);
        else if (k == "--games") games = v;
        else if (k == "--max") maxAbs = std::stoi(v);
        else if (k == "--extend") extend = std::stoi(v);
        else if (k == "--net") net = v;
        else return 1;
    }
    zobrist::init();
    init_search();
    std::string err;
    if (!net.empty() ? !nnue::load_file(net, &err) : !nnue::load_embedded()) fprintf(stderr, "using the classical evaluation %s\n", err.c_str());

    if (mode == "suite") {
        std::vector<std::string> fens = arena::load_openings(lines);
        std::vector<Node> n(fens.size());
        std::vector<Node*> todo;
        for (size_t i = 0; i < fens.size(); i++) {
            n[i].pos.set_fen(fens[i]);
            const int ply = 2 * (n[i].pos.fullmove - 1) + n[i].pos.stm;
            if (ply >= 6 && ply <= 20) todo.push_back(&n[i]);
        }
        analyse(todo, nodes, threads);
        std::ofstream o(out);
        size_t kept = 0;
        for (Node* x : todo) if (std::abs(x->score) <= maxAbs) { o << x->pos.fen() << "\n"; kept++; }
        printf("%zu candidates, %zu kept\n", todo.size(), kept);
        return 0;
    }

    std::ifstream f(lines);
    std::string l;
    std::getline(f, l);
    size_t nl = 0;
    while (std::getline(f, l)) {
        std::istringstream is(l.substr(l.rfind('\t') + 1));
        Position p = Position::startpos();
        for (std::string u; is >> u;) {
            const Move m = p.parse_uci(u);
            if (!m) break;
            Node& n = G[p.key];
            n.pos = p;
            n.moves[m.v]++;
            p.make(m);
        }
        G[p.key].pos = p;
        nl++;
    }
    printf("%zu lines, %zu positions\n", nl, G.size());
    std::istringstream gs(games);
    for (std::string g; std::getline(gs, g, ',');) read_games(g);

    std::set<u64> done;
    for (int round = 0; round <= extend; round++) {
        std::vector<Node*> todo;
        std::vector<u64> ks;
        for (auto& [k, n] : G) if (!done.count(k)) { todo.push_back(&n); ks.push_back(k); }
        analyse(todo, nodes, threads);
        done.insert(ks.begin(), ks.end());
        if (round == extend) break;
        for (u64 k : ks) {      // the engine's own continuation becomes a book candidate
            Node& n = G[k];
            if (!n.engineMove) continue;
            Position q = n.pos;
            const Move em = n.engineMove;
            n.moves[em.v] += 1;
            q.make(em);
            Node& c = G[q.key];
            c.pos = q;
        }
    }
    for (auto& [k, n] : G) back_up(n);
    std::vector<BookEntry> entries;
    for (auto& [k, n] : G) {
        struct C { u16 mv; int s; int lines; double bonus; int games; };
        std::vector<C> cs;
        int best = -SCORE_INF;
        for (auto& [mv, cnt] : n.moves) {
            Position q = n.pos;
            q.make(Move(mv));
            auto it = G.find(q.key);
            if (it == G.end()) continue;
            C c{mv, -it->second.backed, cnt, 0, 0};
            if (auto r = n.results.find(mv); r != n.results.end()) {
                // Shrunken empirical score, worth up to about +-25 cp.
                c.games = r->second.second;
                c.bonus = 50.0 * (r->second.first + 10 * 0.5) / (c.games + 10) - 25.0;
            }
            c.s += int(c.bonus);
            cs.push_back(c);
            best = std::max(best, c.s);
        }
        for (C& c : cs) {
            // Sound moves only: close to the best move and not worse for us than a small minus.
            if (c.s < best - 30 || (c.s < -70 && c.s < best)) continue;
            const double w = 1000 * std::exp((c.s - best) / 14.0) * (1 + 0.25 * std::log2(1.0 + c.lines));
            entries.push_back({k, c.mv, u16(std::clamp(w, 1.0, 65000.0)), i16(std::clamp(c.s, -30000, 30000)), u16(std::min(c.games, 65535))});
        }
    }
    if (!Book::save(out, entries)) { perror(out.c_str()); return 1; }
    printf("book: %zu positions, %zu moves -> %s\n", G.size(), entries.size(), out.c_str());
}
