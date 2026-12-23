// OmniScient - engine-vs-engine framework shared by the match runner and the SPSA tuner.
// Talks UCI to external processes, enforces the rules itself and keeps the clocks.
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../src/position.h"

namespace omni::arena {

using Clk = std::chrono::steady_clock;
inline double ms_since(Clk::time_point t) { return std::chrono::duration<double, std::milli>(Clk::now() - t).count(); }

struct EngineSpec {
    std::string cmd, name;
    std::vector<std::pair<std::string, std::string>> options;
    double baseMs = 0, incMs = 0;   // clock
    u64 nodes = 0;                  // or fixed nodes per move
    int depth = 0;
};

class EngineProcess {
public:
    explicit EngineProcess(const EngineSpec& s) : spec(s) { start(); }
    ~EngineProcess() { kill_now(); }
    EngineProcess(const EngineProcess&) = delete;
    void send(const std::string& s) {
        std::string l = s + "\n";
        size_t off = 0;
        while (off < l.size()) {
            ssize_t n = ::write(in, l.data() + off, l.size() - off);
            if (n <= 0) { dead = true; return; }
            off += size_t(n);
        }
    }
    bool read_line(std::string& out, double timeoutMs) {
        const auto t0 = Clk::now();
        while (true) {
            size_t p = buf.find('\n');
            if (p != std::string::npos) {
                out = buf.substr(0, p);
                buf.erase(0, p + 1);
                if (!out.empty() && out.back() == '\r') out.pop_back();
                return true;
            }
            const double left = timeoutMs - ms_since(t0);
            if (left <= 0 || dead) return false;
            pollfd f{outFd, POLLIN, 0};
            if (poll(&f, 1, int(std::ceil(left))) <= 0) return false;
            char tmp[8192];
            ssize_t n = ::read(outFd, tmp, sizeof tmp);
            if (n <= 0) { dead = true; return false; }
            buf.append(tmp, size_t(n));
        }
    }
    bool sync(double timeout = 20000) {
        send("isready");
        std::string l;
        const auto t0 = Clk::now();
        while (ms_since(t0) < timeout && read_line(l, timeout)) if (l == "readyok") return true;
        return false;
    }
    void option(const std::string& n, const std::string& v) { send("setoption name " + n + " value " + v); }
    void restart() { kill_now(); start(); }
    bool alive() const { return !dead; }
    EngineSpec spec;
private:
    int in = -1, outFd = -1;
    pid_t pid = -1;
    bool dead = false;
    std::string buf;
    void start() {
        signal(SIGPIPE, SIG_IGN);
        int a[2], b[2];
        if (pipe2(a, O_CLOEXEC) || pipe2(b, O_CLOEXEC)) { perror("pipe"); exit(1); }
        pid = fork();
        if (pid == 0) {
            dup2(a[0], 0);
            dup2(b[1], 1);
            int nul = open("/dev/null", O_WRONLY);
            dup2(nul, 2);
            std::istringstream is(spec.cmd);
            std::vector<std::string> w;
            for (std::string x; is >> x;) w.push_back(x);
            std::vector<char*> av;
            for (auto& x : w) av.push_back(x.data());
            av.push_back(nullptr);
            execvp(av[0], av.data());
            _exit(127);
        }
        close(a[0]);
        close(b[1]);
        in = a[1];
        outFd = b[0];
        dead = false;
        buf.clear();
        send("uci");
        std::string l;
        bool ok = false;
        while (read_line(l, 20000)) if (l == "uciok") { ok = true; break; }
        if (!ok) { fprintf(stderr, "engine '%s' did not answer uciok\n", spec.cmd.c_str()); exit(1); }
        for (auto& [n, v] : spec.options) option(n, v);
        sync();
    }
    void kill_now() {
        if (pid <= 0) return;
        send("quit");
        close(in);
        for (int i = 0; i < 50; i++) { if (waitpid(pid, nullptr, WNOHANG) == pid) { pid = -1; break; } usleep(2000); }
        if (pid > 0) { kill(pid, SIGKILL); waitpid(pid, nullptr, 0); }
        close(outFd);
        pid = -1;
    }
};

struct Adjudication {
    int drawPly = 80, drawCount = 8, drawScore = 8;       // full agreement for drawCount plies after drawPly
    int winCount = 6, winScore = 700;                     // both engines agree for winCount plies
    int maxPly = 500;
    bool enabled = true;
};

struct GameResult {
    double white = 0.5;  // score of white
    std::string reason, pgnMoves;
    int plies = 0;
    bool forfeit = false;
    // aggregate search statistics per colour
    double depth[2] = {0, 0}, nps[2] = {0, 0};
    int stat[2] = {0, 0};
};

inline GameResult play_game(EngineProcess& w, EngineProcess& b, const std::string& fen, const Adjudication& adj, double marginMs = 50) {
    EngineProcess* e[2] = {&w, &b};
    GameResult r;
    Position pos;
    pos.set_fen(fen);
    std::vector<u64> keys{pos.key};
    std::string moves;
    double clock[2] = {w.spec.baseMs, b.spec.baseMs};
    int drawRun = 0, winRun[2] = {0, 0};
    std::ostringstream pgn;
    auto finish = [&](double white, const std::string& why, bool forfeit = false) {
        r.white = white;
        r.reason = why;
        r.forfeit = forfeit;
        r.pgnMoves = pgn.str();
        return r;
    };
    for (EngineProcess* x : e) {
        x->send("ucinewgame");
        if (!x->sync()) x->restart();
    }
    for (int ply = 0;; ply++) {
        r.plies = ply;
        const int c = pos.stm;
        MoveList l;
        pos.generate(l);
        if (!l.n) return pos.in_check() ? finish(c ? 1.0 : 0.0, "checkmate") : finish(0.5, "stalemate");
        if (pos.rule50 >= 100) return finish(0.5, "fifty-move rule");
        if (pos.insufficient_material()) return finish(0.5, "insufficient material");
        int reps = 0;
        for (size_t i = 0; i + 1 < keys.size(); i++) reps += keys[i] == pos.key;
        if (reps >= 2) return finish(0.5, "threefold repetition");
        if (ply >= adj.maxPly) return finish(0.5, "move limit");

        EngineProcess& x = *e[c];
        x.send("position fen " + fen + (moves.empty() ? "" : " moves" + moves));
        std::ostringstream go;
        double limit = 120000;
        if (x.spec.nodes) go << "go nodes " << x.spec.nodes;
        else if (x.spec.depth) go << "go depth " << x.spec.depth;
        else {
            go << "go wtime " << i64(std::max(1.0, clock[0])) << " btime " << i64(std::max(1.0, clock[1])) << " winc " << i64(w.spec.incMs)
               << " binc " << i64(b.spec.incMs);
            limit = clock[c] + marginMs + 2000;
        }
        const auto t0 = Clk::now();
        x.send(go.str());
        std::string line, best;
        int score = 0, depth = 0;
        u64 nodes = 0;
        bool have = false;
        while (x.read_line(line, limit - ms_since(t0))) {
            if (line.rfind("bestmove", 0) == 0) {
                std::istringstream is(line);
                is >> best >> best;
                break;
            }
            if (line.rfind("info", 0) == 0 && line.find(" score ") != std::string::npos) {
                std::istringstream is(line);
                std::string t;
                bool bound = line.find("bound") != std::string::npos;
                while (is >> t && t != "pv") {
                    if (t == "depth") is >> depth;
                    else if (t == "nodes") is >> nodes;
                    else if (t == "score" && !bound) {
                        int v;
                        is >> t >> v;
                        score = t == "mate" ? (v > 0 ? 30000 - v : -30000 - v) : v;
                        have = true;
                    }
                }
            }
        }
        const double used = ms_since(t0);
        if (best.empty()) {
            const bool crash = !x.alive();
            x.restart();
            return finish(c ? 1.0 : 0.0, crash ? "engine crash" : "time forfeit (no reply)", true);
        }
        if (x.spec.baseMs) {
            clock[c] -= used;
            if (clock[c] < -marginMs) return finish(c ? 1.0 : 0.0, "time forfeit", true);
            clock[c] = std::max(clock[c], 0.0) + x.spec.incMs;
        }
        const Move m = pos.parse_uci(best);
        if (!m) return finish(c ? 1.0 : 0.0, "illegal move " + best, true);
        if (c == WHITE || ply == 0) pgn << pos.fullmove << (c ? "... " : ". ");
        char cm[96];
        if (std::abs(score) >= 29000) snprintf(cm, sizeof cm, " {%sM%d/%d %.2fs} ", score > 0 ? "+" : "-", 30000 - std::abs(score), depth, used / 1000);
        else snprintf(cm, sizeof cm, " {%+.2f/%d %.2fs} ", score / 100.0, depth, used / 1000);
        pgn << pos.san(m) << cm;
        if (ply >= 8) { r.depth[c] += depth; r.nps[c] += used > 0.5 ? double(nodes) / used * 1000 : 0; r.stat[c]++; }
        pos.make(m);
        moves += " " + best;
        keys.push_back(pos.key);

        if (adj.enabled && have) {
            const int ws = c ? -score : score;
            drawRun = std::abs(score) <= adj.drawScore ? drawRun + 1 : 0;
            winRun[0] = ws >= adj.winScore ? winRun[0] + 1 : 0;
            winRun[1] = ws <= -adj.winScore ? winRun[1] + 1 : 0;
            r.plies = ply + 1;
            if (ply >= adj.drawPly && drawRun >= adj.drawCount && pos.rule50 >= 4) return finish(0.5, "draw adjudication");
            if (winRun[0] >= adj.winCount) return finish(1.0, "win adjudication");
            if (winRun[1] >= adj.winCount) return finish(0.0, "win adjudication");
        }
    }
}

inline std::vector<std::string> load_openings(const std::string& path) {
    std::vector<std::string> v;
    std::ifstream f(path);
    for (std::string l; std::getline(f, l);) {
        if (l.empty() || l[0] == '#') continue;
        l = l.substr(0, l.find(';'));
        std::istringstream is(l);
        std::string a, b, c, d;
        is >> a >> b >> c >> d;
        std::string h, g;
        is >> h >> g;
        const bool nums = !h.empty() && isdigit(h[0]) && !g.empty() && isdigit(g[0]);
        std::string fen = a + " " + b + " " + c + " " + d + (nums ? " " + h + " " + g : " 0 1");
        Position p;
        if (p.set_fen(fen)) v.push_back(fen);
    }
    return v;
}

// --- statistics over game pairs (pentanomial model)
struct Penta {
    double n[5] = {0, 0, 0, 0, 0};  // pair score 0, 0.5, 1, 1.5, 2
    double pairs() const { return n[0] + n[1] + n[2] + n[3] + n[4]; }
    double mean() const { double s = 0; for (int i = 0; i < 5; i++) s += n[i] * i / 4; return pairs() ? s / pairs() : 0.5; }
    double var() const { double m = mean(), s = 0; for (int i = 0; i < 5; i++) s += n[i] * (i / 4.0 - m) * (i / 4.0 - m); return pairs() ? s / pairs() : 0; }
};
inline double elo_of(double s) { s = std::clamp(s, 1e-6, 1 - 1e-6); return -400 * std::log10(1 / s - 1); }
inline double score_of(double elo) { return 1 / (1 + std::pow(10, -elo / 400)); }
inline double elo_err(const Penta& p) {
    if (p.pairs() < 2) return 999;
    const double se = std::sqrt(p.var() / p.pairs()), m = p.mean();
    return (elo_of(m + 1.96 * se) - elo_of(m - 1.96 * se)) / 2;
}
// Normal-approximation generalized SPRT log-likelihood ratio for H1: elo1 against H0: elo0.
inline double llr(const Penta& p, double elo0, double elo1) {
    const double n = p.pairs(), v = p.var();
    if (n < 2 || v <= 0) return 0;
    const double s0 = score_of(elo0), s1 = score_of(elo1), m = p.mean();
    return n * (s1 - s0) * (2 * m - s0 - s1) / (2 * v);
}

}  // namespace omni::arena
