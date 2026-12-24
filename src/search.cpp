#include "search.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>
#include "evaluate.h"
#include "syzygy.h"

namespace omni {

static int LmrQuiet[MAX_PLY][64], LmrNoisy[MAX_PLY][64];

void init_search() {
    for (int d = 1; d < MAX_PLY; d++)
        for (int m = 1; m < 64; m++) {
            const double x = std::log(double(d)) * std::log(double(m));
            LmrQuiet[d][m] = int(P::LmrQuietBase + 1024.0 * 1024.0 * x / P::LmrQuietDiv);
            LmrNoisy[d][m] = int(P::LmrNoisyBase + 1024.0 * 1024.0 * x / P::LmrNoisyDiv);
        }
}

void wdl_model(int score, int& w, int& d, int& l) {
    auto win = [](double s) { return 1.0 / (1.0 + std::exp((190.0 - s) / 95.0)); };
    w = int(1000 * win(score));
    l = int(1000 * win(-score));
    d = 1000 - w - l;
}

// ------------------------------------------------------------------ histories
static constexpr int HIST_MAX = 16384, CORR_MAX = 1024, CORR_MASK = 16383;

static inline void gravity(i16& e, int bonus, int limit = HIST_MAX) {
    bonus = std::clamp(bonus, -limit, limit);
    e = i16(e + bonus - e * std::abs(bonus) / limit);
}

void Histories::clear() {
    std::memset((void*)this, 0, sizeof *this);
    for (auto& a : cont) for (auto& b : a) for (auto& c : b) for (i16& v : c) v = -300;
}

static inline i16& main_entry(Histories& h, const Position& p, Move m) {
    const Bitboard t = on(F_THREAT_HIST) ? p.threats : 0;
    return h.main[p.stm][t >> m.from() & 1][t >> m.to() & 1][m.from_to()];
}
static inline i16& capture_entry(Histories& h, const Position& p, Move m) {
    return h.capture[p.board[m.from()]][m.to()][m.is_capture() ? p.captured_type(m) : NO_TYPE];
}

int Worker::cont_score(const Stack* ss, int pc, Square to) const {
    if (!on(F_CONTHIST)) return 0;
    return (*(ss - 1)->cont)[pc][to] + (*(ss - 2)->cont)[pc][to] + (*(ss - 4)->cont)[pc][to] / 2;
}
void Worker::update_cont(Stack* ss, int pc, Square to, int bonus) {
    for (int i : {1, 2, 4, 6}) {
        if ((ss - i)->move) gravity((*(ss - i)->cont)[pc][to], i >= 4 ? bonus / 2 : bonus);
        if (ss->pos.in_check() && i == 2) break;
    }
}
void Worker::update_quiet(Stack* ss, Move m, int bonus) {
    const Position& p = ss->pos;
    const int pc = p.board[m.from()];
    gravity(main_entry(*h, p, m), bonus);
    if (trial(3) && ss->ply < 4) gravity(h->low[ss->ply][m.from_to()], bonus);
    gravity(h->pawn[p.pawnKey & 511][pc][m.to()], bonus);
    update_cont(ss, pc, m.to(), bonus);
}

// ------------------------------------------------------------------ evaluation
int Worker::raw_eval(const Position& p) {
    int v = nnue::Loaded && sh.opt.useNnue ? acc->evaluate(p) : classical_eval(p);
    if (!dataMode && on(F_MATERIAL_SCALE)) {
        // Keep material on the board while pushing for a win, trade when defending.
        const int mat = 3 * popcount(p.byType[KNIGHT] | p.byType[BISHOP]) + 5 * popcount(p.byType[ROOK]) +
                        9 * popcount(p.byType[QUEEN]) + popcount(p.byType[PAWN]) / 2;
        v = v * (P::MatScaleBase + P::MatScaleMul * mat) / 1024;
        if (sh.opt.limitStrength || sh.opt.skill < 20) {
            // Position-dependent noise, stable within one search.
            const int lvl = sh.opt.limitStrength ? std::clamp((sh.opt.limitElo - 1000) / 110, 0, 19) : sh.opt.skill;
            const int amp = (20 - lvl) * 12;
            v += int((p.key * 0x9E3779B97F4A7C15ULL) >> 48) % (2 * amp + 1) - amp;
        }
    }
    return std::clamp(v, -SCORE_TB_WIN_IN_MAX + 1, SCORE_TB_WIN_IN_MAX - 1);
}

int Worker::correction(const Stack* ss) const {
    if (!on(F_CORRHIST)) return 0;
    const Position& p = ss->pos;
    const int us = p.stm;
    int c = P::CorrPawn * h->corrPawn[us][p.pawnKey & CORR_MASK] + P::CorrMinor * h->corrMinor[us][p.minorKey & CORR_MASK] +
            P::CorrNonPawn * (h->corrNonPawn[0][us][p.nonPawnKey[0] & CORR_MASK] + h->corrNonPawn[1][us][p.nonPawnKey[1] & CORR_MASK]);
    if ((ss - 1)->move && (ss - 2)->move)
        c += P::CorrCont * h->corrCont[(ss - 2)->piece][(ss - 2)->move.to()][(ss - 1)->piece][(ss - 1)->move.to()];
    if (trial(2) && (ss - 1)->move && (ss - 4)->move)
        c += P::CorrCont * h->corrCont4[(ss - 4)->piece][(ss - 4)->move.to()][(ss - 1)->piece][(ss - 1)->move.to()];
    return c / 1024;
}
int Worker::corrected(const Stack* ss, int raw) const {
    // Shrink towards a draw as the fifty-move counter runs up.
    const int v = raw * (212 - ss->pos.rule50) / 212 + correction(ss);
    return std::clamp(v, -SCORE_TB_WIN_IN_MAX + 1, SCORE_TB_WIN_IN_MAX - 1);
}
void Worker::update_correction(const Stack* ss, int diff, int depth) {
    const Position& p = ss->pos;
    const int us = p.stm, b = std::clamp(diff * depth / 8, -CORR_MAX / 4, CORR_MAX / 4);
    gravity(h->corrPawn[us][p.pawnKey & CORR_MASK], b, CORR_MAX);
    gravity(h->corrMinor[us][p.minorKey & CORR_MASK], b, CORR_MAX);
    gravity(h->corrNonPawn[0][us][p.nonPawnKey[0] & CORR_MASK], b, CORR_MAX);
    gravity(h->corrNonPawn[1][us][p.nonPawnKey[1] & CORR_MASK], b, CORR_MAX);
    if ((ss - 1)->move && (ss - 2)->move)
        gravity(h->corrCont[(ss - 2)->piece][(ss - 2)->move.to()][(ss - 1)->piece][(ss - 1)->move.to()], b, CORR_MAX);
    if (trial(2) && (ss - 1)->move && (ss - 4)->move)
        gravity(h->corrCont4[(ss - 4)->piece][(ss - 4)->move.to()][(ss - 1)->piece][(ss - 1)->move.to()], b, CORR_MAX);
}

// ------------------------------------------------------------------ move picker
struct MovePicker {
    enum Stage { TT, GEN_NOISY_, GOOD_NOISY, KILLER, GEN_QUIET_, QUIET, BAD_NOISY, EV_GEN, EV_ALL, DONE };
    const Worker& w;
    const Stack* ss;
    const Position& p;
    Move ttMove, killer;
    int stage, seeMargin;
    bool noisyOnly, skipQuiets = false;
    MoveList l;
    int sc[MAX_MOVES];
    int cur = 0, badN = 0, badCur = 0;
    Move bad[64];

    MovePicker(const Worker& w_, const Stack* s, Move tt, bool noisyOnly_, int seeThr)
        : w(w_), ss(s), p(s->pos), ttMove(tt), killer(on(F_KILLER) ? s->killer : MOVE_NONE), seeMargin(seeThr), noisyOnly(noisyOnly_) {
        stage = ttMove ? TT : p.in_check() ? EV_GEN : GEN_NOISY_;
    }

    void score_noisy() {
        for (int i = 0; i < l.n; i++) {
            Move m = l.m[i];
            int v = m.is_capture() ? SeeValue[p.captured_type(m)] * 16 : 0;
            if (m.is_promo()) v += m.promo_type() == QUEEN ? 14000 : -20000;
            sc[i] = v + capture_entry(*w.h, p, m);
        }
    }
    void score_quiets() {
        const int us = p.stm;
        const Move cm = on(F_COUNTER) && (ss - 1)->move ? w.h->counter[(ss - 1)->piece][(ss - 1)->move.to()] : MOVE_NONE;
        const Square ek = p.king_sq(us ^ 1);
        const Bitboard occ = p.occ();
        const Bitboard chk[6] = {PawnAtt[us ^ 1][ek], KnightAtt[ek], bishop_attacks(ek, occ), rook_attacks(ek, occ), queen_attacks(ek, occ), 0};
        const Bitboard danger[6] = {0, p.pawnThreats, p.pawnThreats, p.minorThreats, p.rookThreats, 0};
        for (int i = 0; i < l.n; i++) {
            const Move m = l.m[i];
            const int pc = p.board[m.from()], pt = type_of(pc);
            int v = main_entry(*w.h, p, m) + w.cont_score(ss, pc, m.to());
            if (on(F_CONTHIST)) v += (*(ss - 6)->cont)[pc][m.to()] / 2;
            if (on(F_PAWNHIST)) v += w.h->pawn[p.pawnKey & 511][pc][m.to()];
            if (trial(3) && ss->ply < 4) v += 8 * w.h->low[ss->ply][m.from_to()] / (1 + ss->ply);
            if (m == cm) v += 6000;
            if (danger[pt] & bb(m.from())) v += P::ThreatEscape * (pt == QUEEN ? 2 : 1);
            if (danger[pt] & bb(m.to())) v -= P::ThreatEscape * (pt == QUEEN ? 2 : 1);
            if ((chk[pt] & bb(m.to())) && p.see_ge(m, -75)) v += P::CheckBonus;
            if (m.is_promo()) v -= 20000;
            sc[i] = v;
        }
    }
    Move select() {
        int b = cur;
        for (int i = cur + 1; i < l.n; i++) if (sc[i] > sc[b]) b = i;
        std::swap(l.m[cur], l.m[b]);
        std::swap(sc[cur], sc[b]);
        return l.m[cur++];
    }
    Move next() {
        switch (stage) {
            case TT:
                stage = p.in_check() ? EV_GEN : GEN_NOISY_;
                return ttMove;
            case GEN_NOISY_:
                p.generate(l, GEN_NOISY);
                score_noisy();
                stage = GOOD_NOISY;
                [[fallthrough]];
            case GOOD_NOISY:
                while (cur < l.n) {
                    const Move m = select();
                    if (m == ttMove) continue;
                    // The better a capture did historically, the more material it may lose.
                    if (!p.see_ge(m, noisyOnly ? seeMargin : -sc[cur - 1] / 48)) {
                        if (!noisyOnly && badN < 64) bad[badN++] = m;
                        continue;
                    }
                    return m;
                }
                if (noisyOnly) { stage = DONE; return MOVE_NONE; }
                stage = KILLER;
                [[fallthrough]];
            case KILLER:
                stage = GEN_QUIET_;
                if (!skipQuiets && killer && killer != ttMove && !killer.is_noisy() && p.is_legal(killer)) return killer;
                [[fallthrough]];
            case GEN_QUIET_:
                if (!skipQuiets) {
                    l.n = cur = 0;
                    p.generate(l, GEN_QUIET);
                    score_quiets();
                }
                stage = QUIET;
                [[fallthrough]];
            case QUIET:
                while (!skipQuiets && cur < l.n) {
                    const Move m = select();
                    if (m != ttMove && m != killer) return m;
                }
                stage = BAD_NOISY;
                [[fallthrough]];
            case BAD_NOISY:
                while (badCur < badN) return bad[badCur++];
                stage = DONE;
                return MOVE_NONE;
            case EV_GEN:
                p.generate(l);
                for (int i = 0; i < l.n; i++) {
                    const Move m = l.m[i];
                    const int pc = p.board[m.from()];
                    sc[i] = m.is_noisy() ? 1000000 + (m.is_capture() ? SeeValue[p.captured_type(m)] * 16 : 0) - type_of(pc) + capture_entry(*w.h, p, m) / 8
                                         : main_entry(*w.h, p, m) + (*(ss - 1)->cont)[pc][m.to()];
                }
                stage = EV_ALL;
                [[fallthrough]];
            case EV_ALL:
                while (cur < l.n) {
                    const Move m = select();
                    if (m == ttMove || (skipQuiets && !m.is_noisy())) continue;
                    return m;
                }
                stage = DONE;
                [[fallthrough]];
            default: return MOVE_NONE;
        }
    }
};

// ------------------------------------------------------------------ make / unmake
void Worker::set_position(const Position& root, const std::vector<u64>& gameKeys) {
    keys = gameKeys;
    if (keys.empty() || keys.back() != root.key) keys.push_back(root.key);
    keys.reserve(keys.size() + MAX_PLY + 16);
    std::memset((void*)stackMem, 0, sizeof stackMem);
    for (int i = 0; i < MAX_PLY + 12; i++) {
        stackMem[i].ply = i - 8;
        stackMem[i].eval = SCORE_NONE;
        stackMem[i].cont = &h->cont[0][0];
    }
    stackMem[8].pos = root;
}
void Worker::do_move(Stack* ss, Move m) {
    count_node();
    sh.tt.prefetch(ss->pos.key_after(m));
    ss->move = m;
    ss->piece = ss->pos.board[m.from()];
    ss->cont = &h->cont[ss->piece][m.to()];
    Stack* n = ss + 1;
    n->pos = ss->pos;
    DirtyPieces dp;
    n->pos.make(m, &dp);
    if (nnue::Loaded && sh.opt.useNnue) acc->push(n->pos, dp);
    keys.push_back(n->pos.key);
}
void Worker::do_null(Stack* ss) {
    count_node();
    ss->move = MOVE_NONE;
    ss->piece = 0;
    ss->cont = &h->cont[0][0];
    Stack* n = ss + 1;
    n->pos = ss->pos;
    n->pos.make_null();
    sh.tt.prefetch(n->pos.key);
    if (nnue::Loaded && sh.opt.useNnue) acc->push_null();
    keys.push_back(n->pos.key);
}
void Worker::undo(bool) {
    if (nnue::Loaded && sh.opt.useNnue) acc->pop();
    keys.pop_back();
}

bool Worker::is_draw(const Stack* ss) const {
    const Position& p = ss->pos;
    if (p.rule50 >= 100) {
        if (!p.in_check()) return true;
        MoveList l;
        p.generate(l);
        return l.n > 0;
    }
    if (p.insufficient_material()) return true;
    const int n = int(keys.size()) - 1, lim2 = std::min<int>(p.rule50, n);
    int reps = 0;
    for (int i = 4; i <= lim2; i += 2)
        if (keys[n - i] == p.key) {
            if (i < ss->ply) return true;   // repeated inside the search tree
            if (++reps == 2) return true;   // genuine threefold
        }
    return false;
}
bool Worker::upcoming_repetition(const Stack* ss) const {
    const Position& p = ss->pos;
    const int n = int(keys.size()) - 1, lim2 = std::min({int(p.rule50), n, ss->ply - 1});
    if (lim2 < 3) return false;
    const Bitboard occ = p.occ();
    for (int i = 3; i <= lim2; i += 2)
        if (cuckoo_lookup(p.key ^ keys[n - i], occ)) return true;
    return false;
}

bool Worker::check_stop() {
    if (stopped) return true;
    if (sh.stop.load(std::memory_order_relaxed)) return stopped = true;
    const u64 n = node_count();
    if (lim.nodes && n >= lim.nodes) return stopped = true;
    if (id == 0 && hardMs && (n & 1023) == 0 && !sh.ponder.load(std::memory_order_relaxed)) {
        const i64 ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        if (ms >= hardMs) { sh.stop = true; return stopped = true; }
    }
    return false;
}

// ------------------------------------------------------------------ quiescence
template <bool PV>
int Worker::qsearch(Stack* ss, int alpha, int beta) {
    const Position& p = ss->pos;
    if (PV) { pvLen[ss->ply] = 0; selDepth = std::max(selDepth, ss->ply); }
    if (check_stop()) return 0;
    if (on(F_CUCKOO) && alpha < 0 && upcoming_repetition(ss)) {
        alpha = draw_score();
        if (alpha >= beta) return alpha;
    }
    if (is_draw(ss)) return draw_score();
    const bool inCheck = p.in_check();
    if (ss->ply >= MAX_PLY - 1) return inCheck ? 0 : corrected(ss, raw_eval(p));

    TTData tt = sh.tt.probe(p.key, ss->ply, p.rule50);
    if (tt.move && !p.is_legal(tt.move)) tt.move = MOVE_NONE;
    const bool ttPv = PV || (tt.hit && tt.pv);
    if (!PV && tt.hit && tt.score != SCORE_NONE && (tt.bound & (tt.score >= beta ? BOUND_LOWER : BOUND_UPPER))) return tt.score;

    int best = -SCORE_INF, raw = SCORE_NONE, futility = -SCORE_INF;

    if (!inCheck) {
        raw = tt.hit && tt.eval != SCORE_NONE ? tt.eval : raw_eval(p);
        best = ss->eval = corrected(ss, raw);
        if (tt.hit && tt.score != SCORE_NONE && !is_decisive(tt.score) && (tt.bound & (tt.score > best ? BOUND_LOWER : BOUND_UPPER))) best = tt.score;
        if (best >= beta) {
            if (!is_decisive(best)) best = (best + beta) / 2;
            if (!tt.hit) sh.tt.store(p.key, ss->ply, MOVE_NONE, SCORE_NONE, raw, 0, BOUND_NONE, false);
            return best;
        }
        alpha = std::max(alpha, best);
        futility = ss->eval + P::QsFutility;
    } else ss->eval = SCORE_NONE;

    MovePicker mp(*this, ss, tt.move && (inCheck || tt.move.is_noisy()) ? tt.move : MOVE_NONE, true, P::SeeQsearch);
    Move bestMove, m;
    int mc = 0;
    while ((m = mp.next())) {
        mc++;
        if (!is_loss(best)) {
            if (inCheck) {
                if (!m.is_noisy() && mc > 1) mp.skipQuiets = true;
                if (!m.is_noisy() && mc > 2) continue;
            } else {
                if (on(F_QS_FUTILITY) && futility <= alpha && !m.is_promo() && !p.see_ge(m, 1)) {
                    best = std::max(best, futility);
                    continue;
                }
                if (mc > 3 - trial(4) && !p.gives_check(m) && (ss - 1)->move && m.to() != (ss - 1)->move.to()) continue;
            }
        }
        do_move(ss, m);
        const int s = -qsearch<PV>(ss + 1, -beta, -alpha);
        undo(false);
        if (stopped) return 0;
        if (s > best) {
            best = s;
            if (s > alpha) {
                bestMove = m;
                if (PV) {
                    pvTable[ss->ply][0] = m;
                    std::copy_n(pvTable[ss->ply + 1], pvLen[ss->ply + 1], pvTable[ss->ply] + 1);
                    pvLen[ss->ply] = pvLen[ss->ply + 1] + 1;
                }
                if (s >= beta) break;
                alpha = s;
            }
        }
    }
    if (inCheck && best == -SCORE_INF) return mated_in(ss->ply);
    if (best >= beta && !is_decisive(best)) best = (best * 3 + beta) / 4;

    sh.tt.store(p.key, ss->ply, bestMove, best, raw, 0, best >= beta ? BOUND_LOWER : BOUND_UPPER, ttPv);
    return best;
}

// ------------------------------------------------------------------ main search
template <bool PV>
int Worker::search(Stack* ss, int alpha, int beta, int depth, bool cut) {
    if (depth <= 0) return qsearch<PV>(ss, alpha, beta);
    const Position& p = ss->pos;
    const int ply = ss->ply, us = p.stm;
    const bool root = PV && ply == 0;
    const bool inCheck = p.in_check();
    const Move excluded = ss->excluded;
    depth = std::min(depth, MAX_PLY - 1);

    if (PV) { pvLen[ply] = 0; selDepth = std::max(selDepth, ply); }
    if (check_stop()) return 0;

    if (!root) {
        if (on(F_CUCKOO) && alpha < 0 && !excluded && upcoming_repetition(ss)) {
            alpha = draw_score();
            if (alpha >= beta) return alpha;
        }
        if (is_draw(ss)) return draw_score();
        if (ply >= MAX_PLY - 1) return inCheck ? 0 : corrected(ss, raw_eval(p));
        if (on(F_MATE_DIST)) {
            alpha = std::max(alpha, mated_in(ply));
            beta = std::min(beta, mate_in(ply + 1));
            if (alpha >= beta) return alpha;
        }
    }
    (ss + 1)->excluded = MOVE_NONE;
    (ss + 2)->cutoffs = 0;
    (ss + 2)->killer = MOVE_NONE;
    ss->doubleExt = root ? 0 : (ss - 1)->doubleExt;

    // --- transposition table
    TTData tt = excluded ? TTData{} : sh.tt.probe(p.key, ply, p.rule50);
    if (tt.move && !p.is_legal(tt.move)) tt.move = MOVE_NONE;
    if (root) tt.move = roots[pvIdx].move;
    const bool ttNoisy = tt.move && tt.move.is_noisy();
    if (!excluded) ss->ttPv = PV || (tt.hit && tt.pv);
    ss->ttHit = tt.hit;

    if (!PV && !excluded && on(F_TT_CUTOFF) && tt.hit && tt.depth >= depth + (tt.score > beta) && tt.score != SCORE_NONE &&
        (tt.bound & (tt.score >= beta ? BOUND_LOWER : BOUND_UPPER)) && (cut == (tt.score >= beta) || depth > 6)) {
        if (tt.move && !ttNoisy && tt.score >= beta) update_quiet(ss, tt.move, std::min(P::HistBonusMul * depth, P::HistBonusMax) / 2);
        if (trial(7) && tt.score >= beta && (ss - 1)->move && !(ss - 1)->move.is_noisy() && (ss - 1)->count <= 3)
            update_cont(ss - 1, (ss - 1)->piece, (ss - 1)->move.to(), -std::min(P::HistMalusMul * depth, P::HistMalusMax));
        if (p.rule50 < 90) return tt.score;
    }

    // --- tablebases
    int maxScore = SCORE_INF, best = -SCORE_INF;
    if (!root && !excluded && syzygy::Largest && popcount(p.occ()) <= syzygy::Largest &&
        (popcount(p.occ()) < syzygy::Largest || depth >= sh.opt.syzygyProbeDepth) && p.rule50 == 0 && !p.castling) {
        int wdl;
        if (syzygy::probe_wdl(p, wdl)) {
            tbHits.fetch_add(1, std::memory_order_relaxed);
            const int s = wdl > 1 ? SCORE_TB_WIN - ply : wdl < -1 ? -SCORE_TB_WIN + ply : wdl;
            const Bound b = wdl > 1 ? BOUND_LOWER : wdl < -1 ? BOUND_UPPER : BOUND_EXACT;
            if (b == BOUND_EXACT || (b == BOUND_LOWER ? s >= beta : s <= alpha)) {
                sh.tt.store(p.key, ply, MOVE_NONE, s, SCORE_NONE, std::min(MAX_PLY - 1, depth + 6), b, ss->ttPv);
                return s;
            }
            if (PV) {
                if (b == BOUND_LOWER) best = s, alpha = std::max(alpha, s);
                else maxScore = s;
            }
        }
    }

    // --- static evaluation
    int raw = SCORE_NONE, eval = SCORE_NONE;
    bool improving = false;
    const int corr = inCheck ? 0 : std::abs(correction(ss));
    if (inCheck) ss->eval = SCORE_NONE;
    else if (excluded) eval = ss->eval;
    else {
        if (tt.hit && tt.eval != SCORE_NONE) raw = tt.eval;
        else {
            raw = raw_eval(p);
            if (!tt.hit) sh.tt.store(p.key, ply, MOVE_NONE, SCORE_NONE, raw, 0, BOUND_NONE, ss->ttPv);
        }
        eval = ss->eval = corrected(ss, raw);
        if (tt.hit && tt.score != SCORE_NONE && !is_decisive(tt.score) && (tt.bound & (tt.score > eval ? BOUND_LOWER : BOUND_UPPER))) eval = tt.score;
    }
    if (!inCheck) {
        const int past = (ss - 2)->eval != SCORE_NONE ? (ss - 2)->eval : (ss - 4)->eval;
        improving = past != SCORE_NONE && ss->eval > past;
        // Quiet move that visibly changed the evaluation: teach the butterfly table.
        if (!excluded && !root && (ss - 1)->move && !(ss - 1)->move.is_noisy() && (ss - 1)->eval != SCORE_NONE) {
            const int b = std::clamp(-10 * ((ss - 1)->eval + ss->eval), -1500, 1300);
            gravity(main_entry(*h, (ss - 1)->pos, (ss - 1)->move), b);
        }
    }
    const bool oppWorse = !inCheck && (ss - 1)->eval != SCORE_NONE && ss->eval > -(ss - 1)->eval;

    // Hindsight: the parent reduced this node a lot; correct the depth if evals disagree.
    if (on(F_HINDSIGHT) && !root && !excluded && (ss - 1)->reduction >= 3072 && !oppWorse && !inCheck) depth++;
    else if (on(F_HINDSIGHT) && !root && !excluded && depth >= 2 && (ss - 1)->reduction >= 1024 && !inCheck && (ss - 1)->eval != SCORE_NONE &&
             ss->eval + (ss - 1)->eval > 170) depth--;

    // --- whole-node pruning
    if (!PV && !inCheck && !excluded) {
        if (on(F_RAZOR) && depth <= 4 && eval + P::RazorBase + P::RazorMul * depth * depth / 2 < alpha && std::abs(alpha) < 2000) {
            const int s = qsearch<false>(ss, alpha, alpha + 1);
            if (s <= alpha || depth == 1) return s;
        }
        if (on(F_RFP) && depth <= P::RfpDepth && !is_decisive(eval) && !is_loss(beta) && (!tt.move || ttNoisy || !ss->ttPv) &&
            eval - (P::RfpMargin * depth - P::RfpImproving * improving - 25 * oppWorse + corr / 2) >= beta)
            return beta + (eval - beta) / 3;
        if (on(F_NULL_MOVE) && (ss - 1)->move && (cut || !trial(0)) && eval >= beta && depth >= 2 && ply >= nmpMinPly && !is_loss(beta) &&
            ss->eval >= beta + P::NmpMargin - P::NmpDepthSlope * depth && p.non_pawn(us)) {
            const int r = (P::NmpBase + P::NmpDepthMul * depth) / 1024 + std::min((eval - beta) / P::NmpEvalDiv, 3) + improving;
            do_null(ss);
            ss->reduction = 0;
            int s = -search<false>(ss + 1, -beta, -beta + 1, depth - r, !cut);
            undo(true);
            if (stopped) return 0;
            if (s >= beta) {
                if (is_win(s)) s = beta;
                if (nmpMinPly || depth < 14) return s;
                nmpMinPly = ply + 3 * (depth - r) / 4;  // verification search
                const int v = search<false>(ss, beta - 1, beta, depth - r, false);
                nmpMinPly = 0;
                if (v >= beta) return s;
                if (stopped) return 0;
            }
        }
    }
    // Internal iterative reduction: without a TT move ordering is poor, search cheaper first.
    if (on(F_IIR) && !excluded && !inCheck && depth >= 4 && (PV || cut) && (!tt.move || tt.depth < depth - 4)) depth--;

    // ProbCut: a good capture that beats beta by a margin at reduced depth.
    const int pcBeta = beta + P::ProbcutMargin - P::ProbcutImp * improving;
    if (on(F_PROBCUT) && !PV && !inCheck && !excluded && depth >= 5 && !is_decisive(beta) &&
        !(tt.hit && tt.score != SCORE_NONE && tt.depth >= depth - 3 && tt.score < pcBeta)) {
        MovePicker mp(*this, ss, ttNoisy && p.see_ge(tt.move, pcBeta - ss->eval) ? tt.move : MOVE_NONE, true, pcBeta - ss->eval);
        Move m;
        while ((m = mp.next())) {
            do_move(ss, m);
            ss->reduction = 0;
            int s = -qsearch<false>(ss + 1, -pcBeta, -pcBeta + 1);
            if (s >= pcBeta) s = -search<false>(ss + 1, -pcBeta, -pcBeta + 1, depth - 4, !cut);
            undo(false);
            if (stopped) return 0;
            if (s >= pcBeta) {
                sh.tt.store(p.key, ply, m, s, raw, depth - 3, BOUND_LOWER, ss->ttPv);
                return is_decisive(s) ? s : s - (pcBeta - beta);
            }
        }
    }

    // Cheap variant for a deep enough lower bound far above beta.
    if (trial(1) && !PV && !excluded && tt.hit && (tt.bound & BOUND_LOWER) && tt.depth >= depth - 4 && tt.score != SCORE_NONE &&
        tt.score >= beta + 400 && !is_decisive(beta) && !is_decisive(tt.score)) return beta + 400;

    // --- move loop
    MovePicker mp(*this, ss, tt.move, false, 0);
    Move m, bestMove, quiets[64], noisies[32];
    int mc = 0, nq = 0, nn = 0, alphaRaises = 0;
    const int origAlpha = alpha;
    while ((m = mp.next())) {
        if (m == excluded) continue;
        if (root && std::none_of(roots.begin() + pvIdx, roots.end(), [&](const RootMove& r) { return r.move == m; })) continue;
        ss->count = ++mc;
        const bool noisy = m.is_noisy();
        const int pc = p.board[m.from()];
        const int hist = noisy ? capture_entry(*h, p, m) : main_entry(*h, p, m) + cont_score(ss, pc, m.to());
        const u64 before = node_count();
        int r = noisy ? LmrNoisy[depth][std::min(mc, 63)] : LmrQuiet[depth][std::min(mc, 63)];

        // --- shallow move pruning
        if (!root && !is_loss(best) && p.non_pawn(us)) {
            const int lmrDepth = std::max(0, depth - 1 - (r - hist * 1024 / P::LmrHist) / 1024);
            if (!noisy) {
                if (on(F_LMP) && mc >= (P::LmpBase + depth * depth) / (2 - improving)) mp.skipQuiets = true;
                if (on(F_FUTILITY) && !inCheck && lmrDepth <= P::FpDepth &&
                    ss->eval + P::FpBase + P::FpMul * lmrDepth + hist / P::FpHist <= alpha) {
                    const int f = ss->eval + P::FpBase + P::FpMul * lmrDepth;
                    if (!is_decisive(best) && best < f && f <= alpha) best = f;
                    mp.skipQuiets = true;
                    continue;
                }
                if (on(F_HIST_PRUNE) && lmrDepth <= 5 && hist < -P::HistPrune * depth) continue;
                if (on(F_SEE_PRUNE) && !p.see_ge(m, -P::SeeQuiet * lmrDepth * lmrDepth)) continue;
            } else if (on(F_SEE_PRUNE) && mp.stage >= MovePicker::BAD_NOISY && !p.see_ge(m, -P::SeeNoisy * depth - hist / 40)) continue;
        }

        // --- extensions
        int ext = 0;
        if (on(F_SINGULAR) && !root && m == tt.move && !excluded && ply < 2 * rootDepth && depth >= P::SeDepth - 1 + ss->ttPv && tt.depth >= depth - 3 &&
            (tt.bound & BOUND_LOWER) && !is_decisive(tt.score)) {
            const int sBeta = tt.score - (P::SeMargin + 28 * (ss->ttPv && !PV)) * depth / 16;
            ss->excluded = m;
            const int s = search<false>(ss, sBeta - 1, sBeta, (depth - 1) / 2, cut);
            ss->excluded = MOVE_NONE;
            if (stopped) return 0;
            if (s < sBeta) {
                ext = 1;
                if (on(F_MULTI_EXT) && !PV && s < sBeta - P::SeDouble && ss->doubleExt < 16) {
                    ext = 2 + (!noisy && s < sBeta - P::SeTriple);
                    ss->doubleExt++;
                }
            } else if (sBeta >= beta && !is_decisive(sBeta)) return sBeta;  // multi-cut
            else if (on(F_MULTI_EXT)) {
                if (tt.score >= beta) ext = -2 - !PV;
                else if (cut) ext = -2;
            }
        }
        do_move(ss, m);
        const bool givesCheck = (ss + 1)->pos.in_check();
        if (on(F_CHECK_EXT) && !ext && givesCheck && PV && depth <= 6 && p.see_ge(m, 0)) ext = 1;
        const int nd = depth - 1 + ext;
        int s = 0;

        // --- late move reductions, principal variation search
        if (on(F_LMR) && depth >= 2 && mc > 1 + root) {
            if (cut) r += P::LmrCut + 700 * !tt.move;
            if (PV) r -= P::LmrPv * (1 + (beta - alpha) * 2 / std::max(rootDelta, 1)) / 2;
            if (ss->ttPv) r -= P::LmrTtPv + 600 * (tt.hit && tt.score != SCORE_NONE && tt.score > alpha);
            if (givesCheck) r -= P::LmrCheck;
            if (improving) r -= P::LmrImproving;
            if (ttNoisy) r += P::LmrTtNoisy;
            if ((ss + 1)->cutoffs > 3) r += P::LmrCutoffs;
            if (m == ss->killer) r -= P::LmrKiller;
            r -= hist * 1024 / (noisy ? P::LmrNoisyHist : P::LmrHist);
            r -= corr * 8;
            r += alphaRaises * 400;
            const int rd = std::clamp(nd - r / 1024, 1, nd + (PV || trial(5)));
            ss->reduction = r;
            s = -search<false>(ss + 1, -alpha - 1, -alpha, rd, true);
            ss->reduction = 0;
            if (s > alpha && rd < nd) {
                const int nd2 = nd + (s > best + P::LmrDeeper + 2 * nd) - (s < best + P::LmrShallower);
                if (nd2 > rd) s = -search<false>(ss + 1, -alpha - 1, -alpha, nd2, !cut);
                if (!noisy) update_cont(ss, pc, m.to(), s <= alpha ? -std::min(P::HistMalusMul * depth, P::HistMalusMax) : s >= beta ? std::min(P::HistBonusMul * depth, P::HistBonusMax) : 0);
            }
        } else if (!PV || mc > 1) s = -search<false>(ss + 1, -alpha - 1, -alpha, nd - (!tt.move && cut && depth >= 6), !cut);
        if (PV && (mc == 1 || s > alpha)) {
            ss->reduction = 0;
            s = -search<true>(ss + 1, -beta, -alpha, nd, false);
        }
        undo(false);
        if (stopped) return 0;

        if (root) {
            RootMove& rm = *std::find_if(roots.begin(), roots.end(), [&](const RootMove& x) { return x.move == m; });
            rm.nodes += node_count() - before;
            if (mc == 1 || s > alpha) {
                rm.score = s;
                rm.avg = rm.avg == SCORE_NONE ? s : (rm.avg + s) / 2;
                rm.seldepth = selDepth;
                rm.lower = s >= beta;
                rm.upper = s <= alpha;
                rm.pv.assign(1, m);
                rm.pv.insert(rm.pv.end(), pvTable[1], pvTable[1] + pvLen[1]);
            } else rm.score = -SCORE_INF;
        }
        if (s > best) {
            best = s;
            if (s > alpha) {
                bestMove = m;
                if (PV && !root) {
                    pvTable[ply][0] = m;
                    std::copy_n(pvTable[ply + 1], pvLen[ply + 1], pvTable[ply] + 1);
                    pvLen[ply] = pvLen[ply + 1] + 1;
                }
                if (s >= beta) { ss->cutoffs += ext < 2 || PV; break; }
                alpha = s;
                alphaRaises++;
                if (depth > 3 && depth < 12 && !is_decisive(s)) depth--;
            }
        }
        if (m != bestMove) {
            if (noisy) { if (nn < 32) noisies[nn++] = m; }
            else if (nq < 64) quiets[nq++] = m;
        }
    }
    if (!mc) return excluded ? alpha : inCheck ? mated_in(ply) : 0;

    if (bestMove) {
        const int bonus = std::min(P::HistBonusMul * depth - P::HistBonusOff, P::HistBonusMax);
        const int malus = std::min(P::HistMalusMul * depth - P::HistMalusOff, P::HistMalusMax);
        if (!bestMove.is_noisy()) {
            ss->killer = bestMove;
            if ((ss - 1)->move) h->counter[(ss - 1)->piece][(ss - 1)->move.to()] = bestMove;
            // A shallow immediate cutoff carries little information.
            if (depth > 2 || nq > 0) update_quiet(ss, bestMove, bonus + 100 * (eval != SCORE_NONE && eval <= alpha));
            for (int i = 0; i < nq; i++) update_quiet(ss, quiets[i], -malus * 32 / (32 + i));
        } else gravity(capture_entry(*h, p, bestMove), std::min(P::CapBonusMul * depth, 1600));
        for (int i = 0; i < nn; i++) gravity(capture_entry(*h, p, noisies[i]), -std::min(P::CapMalusMul * depth, 1400));
    } else if (!root && !excluded && (ss - 1)->move && !(ss - 1)->move.is_noisy()) {
        // Fail low: the opponent's previous quiet move was good.
        const int b = std::min(110 * depth, 1200);
        update_cont(ss - 1, (ss - 1)->piece, (ss - 1)->move.to(), b);
        gravity(main_entry(*h, (ss - 1)->pos, (ss - 1)->move), b / 2);
    }
    if (trial(6) && !PV && best >= beta && !is_decisive(best) && !is_decisive(beta)) best = (best * depth + beta) / (depth + 1);
    best = std::min(best, maxScore);
    if (best <= origAlpha && !root) ss->ttPv = ss->ttPv || ((ss - 1)->ttPv && depth > 3);
    if (!excluded && !(root && pvIdx)) {
        const Bound b = best >= beta ? BOUND_LOWER : PV && bestMove ? BOUND_EXACT : BOUND_UPPER;
        sh.tt.store(p.key, ply, bestMove, best, raw, depth, b, ss->ttPv);
        if (!inCheck && !(bestMove && bestMove.is_noisy()) && !is_decisive(best) &&
            !(b == BOUND_LOWER && best <= ss->eval) && !(b == BOUND_UPPER && best >= ss->eval))
            update_correction(ss, best - ss->eval, depth);
    }
    return best;
}

// ------------------------------------------------------------------ iterative deepening
void Worker::run(const Limits& limits, Engine* master) {
    lim = limits;
    stopped = false;
    nodes = 0;
    tbHits = 0;
    completedDepth = 0;
    nmpMinPly = 0;
    start = master ? master->startTime : Clock::now();
    Stack* ss = stackMem + 8;
    const Position& root = ss->pos;
    if (nnue::Loaded && sh.opt.useNnue) acc->reset(root);

    // Time budget.
    softMs = hardMs = 0;
    if (id == 0) {
        const i64 over = sh.opt.moveOverhead;
        if (lim.movetime) softMs = hardMs = std::max<i64>(1, lim.movetime - over);
        else if (lim.time[root.stm]) {
            const i64 t = std::max<i64>(1, lim.time[root.stm] - over), inc = lim.inc[root.stm];
            if (lim.movestogo) {
                const int mtg = std::min(lim.movestogo, 50);
                softMs = std::min<i64>(t * 9 / 10, t / (mtg + 2) + inc * P::TmInc / 100);
                hardMs = std::min<i64>(t * 9 / 10, softMs * 4);
            } else {
                softMs = t * P::TmBase / 1000 + inc * P::TmInc / 100;
                hardMs = std::min<i64>(t * 7 / 10, softMs * 5);
                softMs = std::min(softMs * 6 / 10, hardMs);
            }
            softMs = std::max<i64>(softMs, 1);
            hardMs = std::max<i64>(hardMs, 1);
        }
    }
    const bool timed = softMs && !lim.movetime;

    if (roots.empty()) {
        MoveList l;
        root.generate(l);
        for (Move m : l) roots.emplace_back(m);
    }
    const int multi = std::min<int>(master ? sh.opt.multiPv : 1, int(roots.size()));
    int stability = 0, evalStable = 0;
    Move prevBest;
    int prevScore = lastScore;

    for (rootDepth = 1; rootDepth <= lim.depth && !stopped; rootDepth++) {
        for (RootMove& r : roots) r.prev = r.score;
        for (pvIdx = 0; pvIdx < multi && !stopped; pvIdx++) {
            selDepth = 0;
            int alpha = -SCORE_INF, beta = SCORE_INF, fails = 0;
            const int avg = roots[pvIdx].avg;
            int delta = P::AspDelta + (avg != SCORE_NONE ? avg * avg / 14000 : 0);
            if (on(F_ASPIRATION) && rootDepth >= 4 && avg != SCORE_NONE && !is_decisive(avg)) {
                alpha = std::max(avg - delta, -SCORE_INF);
                beta = std::min(avg + delta, SCORE_INF);
            }
            while (true) {
                rootDelta = beta - alpha;
                const int s = search<true>(ss, alpha, beta, std::max(1, rootDepth - fails), false);
                std::stable_sort(roots.begin() + pvIdx, roots.end(), [](const RootMove& a, const RootMove& b) { return a.score > b.score; });
                if (stopped) break;
                if (s <= alpha) {
                    beta = (alpha + beta) / 2;
                    alpha = std::max(s - delta, -SCORE_INF);
                    fails = 0;
                } else if (s >= beta) {
                    beta = std::min(s + delta, SCORE_INF);
                    fails = std::min(fails + 1, 3);
                } else break;
                delta += delta * P::AspWiden / 100 + 2;
                if (delta > 1200) alpha = -SCORE_INF, beta = SCORE_INF;
            }
            std::stable_sort(roots.begin(), roots.begin() + pvIdx + 1, [](const RootMove& a, const RootMove& b) { return a.score > b.score; });
        }
        if (stopped) {
            // Keep the previous result unless the aborted iteration produced a usable move.
            if (roots[0].score == -SCORE_INF) {
                std::stable_sort(roots.begin(), roots.end(), [](const RootMove& a, const RootMove& b) { return std::max(a.score, a.prev) > std::max(b.score, b.prev); });
                roots[0].score = std::max(roots[0].score, roots[0].prev);
            }
            break;
        }
        completedDepth = rootDepth;
        if (id == 0 && master && !master->silent)
            for (int i = 0; i < multi; i++) master->report(*this, rootDepth, i);

        const int score = roots[0].score;
        if (lim.mate && is_win(score) && (SCORE_MATE - score + 1) / 2 <= lim.mate) break;
        if (lim.softNodes && node_count() >= lim.softNodes) break;
        stability = roots[0].move == prevBest ? stability + 1 : 0;
        evalStable = prevScore != SCORE_NONE && std::abs(score - prevScore) < 12 ? evalStable + 1 : 0;
        if (id == 0 && timed) {
            const i64 ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
            const double frac = double(roots[0].nodes) / double(std::max<u64>(1, node_count()));
            double f = (P::TmNodeBase - P::TmNodeMul * frac) / 100.0;
            f *= 1.25 - 0.055 * std::min(stability, 9);
            f *= 1.12 - 0.035 * std::min(evalStable, 6);
            if (prevScore != SCORE_NONE) f *= std::clamp(1.0 + (prevScore - score) * 0.006, 0.85, 1.45);
            if (roots.size() == 1) f *= 0.15;
            if (double(ms) > double(softMs) * f || ms * 10 > hardMs * 9) {
                if (!sh.ponder) break;  // keep thinking on the opponent's time
            }
        }
        prevBest = roots[0].move;
        prevScore = score;
    }
    lastScore = roots.empty() ? SCORE_NONE : roots[0].score;
}

int Worker::evaluate_root(const Position& p) {
    set_position(p, {});
    if (nnue::Loaded && sh.opt.useNnue) acc->reset(p);
    return raw_eval(p);
}
int Worker::qsearch_root(const Position& p) {
    set_position(p, {});
    if (nnue::Loaded && sh.opt.useNnue) acc->reset(p);
    stopped = false;
    lim = Limits{};
    hardMs = 0;
    return qsearch<true>(stackMem + 8, -SCORE_INF, SCORE_INF);
}

// ------------------------------------------------------------------ engine
Engine::Engine() {
    sh.tt.resize(size_t(sh.opt.hashMb));
    set_threads(1);
}
Engine::~Engine() { stop(); wait(); }
void Engine::set_threads(int n) {
    wait();
    sh.opt.threads = n;
    workers.clear();
    for (int i = 0; i < n; i++) workers.push_back(std::make_unique<Worker>(sh, i));
}
void Engine::new_game() {
    wait();
    sh.tt.clear(sh.opt.threads);
    for (auto& w : workers) w->new_game();
}
u64 Engine::total_nodes() const { u64 n = 0; for (auto& w : workers) n += w->node_count(); return n; }
u64 Engine::total_tb() const { u64 n = 0; for (auto& w : workers) n += w->tb_count(); return n; }
void Engine::ponderhit() {
    startTime = Clock::now();
    workers[0]->start = startTime;
    sh.ponder = false;
}

void Engine::report(const Worker& w, int depth, int i) const {
    const RootMove& r = w.roots[i];
    const i64 ms = std::max<i64>(1, std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - startTime).count());
    const u64 n = total_nodes();
    std::ostringstream o;
    int s = r.score == -SCORE_INF ? r.prev : r.score;
    if (r.tbWdl != SCORE_NONE && std::abs(s) < SCORE_MATE_IN_MAX) s = r.tbWdl == 2 ? 20000 : r.tbWdl == -2 ? -20000 : 0;
    o << "info depth " << depth << " seldepth " << r.seldepth << " multipv " << i + 1 << " score ";
    if (std::abs(s) >= SCORE_MATE_IN_MAX) o << "mate " << (s > 0 ? (SCORE_MATE - s + 1) / 2 : -(SCORE_MATE + s) / 2);
    else o << "cp " << s;
    if (sh.opt.showWdl) { int a, b, c; wdl_model(s, a, b, c); o << " wdl " << a << " " << b << " " << c; }
    o << " nodes " << n << " nps " << n * 1000 / u64(ms) << " hashfull " << sh.tt.hashfull() << " tbhits " << total_tb() << " time " << ms << " pv";
    for (Move m : r.pv) o << ' ' << w.stackMem[8].pos.uci(m);
    std::cout << o.str() << std::endl;
}

void Engine::go(const Position& pos, const std::vector<u64>& keys, const Limits& limits, bool quiet) {
    wait();
    startTime = Clock::now();
    silent = quiet;
    sh.stop = false;
    sh.ponder = limits.ponder;
    sh.tt.new_search();
    best = ponderMove = MOVE_NONE;
    Limits lim = limits;
    if (sh.opt.limitStrength || sh.opt.skill < 20) {
        const int lvl = sh.opt.limitStrength ? std::clamp((sh.opt.limitElo - 1000) / 110, 0, 19) : sh.opt.skill;
        const u64 cap = u64(200.0 * std::pow(1.45, lvl));
        lim.nodes = lim.nodes ? std::min(lim.nodes, cap) : cap;
    }
    std::vector<RootMove> rm;
    MoveList l;
    pos.generate(l);
    for (Move m : l)
        if (lim.searchmoves.empty() || std::find(lim.searchmoves.begin(), lim.searchmoves.end(), m) != lim.searchmoves.end()) rm.emplace_back(m);
    if (rm.empty()) {
        if (!silent) std::cout << "info depth 0 score " << (pos.in_check() ? "mate 0" : "cp 0") << "\nbestmove (none)" << std::endl;
        return;
    }
    syzygy::filter_root(pos, rm);
    for (auto& w : workers) { w->set_position(pos, keys); w->roots = rm; }

    driver = std::thread([this, lim] {
        std::vector<std::thread> helpers;
        for (size_t i = 1; i < workers.size(); i++) helpers.emplace_back([this, i, lim] { workers[i]->run(lim, this); });
        workers[0]->run(lim, this);
        while ((lim.infinite || sh.ponder) && !sh.stop) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        sh.stop = true;
        for (auto& t : helpers) t.join();
        // Best-thread vote weighted by depth and score.
        Worker* b = workers[0].get();
        if (workers.size() > 1 && sh.opt.multiPv == 1 && !lim.nodes) {
            int lo = SCORE_INF;
            for (auto& w : workers) if (w->completedDepth) lo = std::min(lo, w->roots[0].score);
            auto votes = [&](Move m) {
                i64 v = 0;
                for (auto& w : workers) if (w->completedDepth && w->roots[0].move == m) v += i64(w->roots[0].score - lo + 14) * w->completedDepth;
                return v;
            };
            for (auto& w : workers) {
                if (!w->completedDepth) continue;
                const int ws = w->roots[0].score, bs = b->roots[0].score;
                if (is_win(bs) ? ws > bs : is_win(ws) || votes(w->roots[0].move) > votes(b->roots[0].move)) b = w.get();
            }
        }
        best = b->roots[0].move;
        bestScore = b->roots[0].score;
        if (b->roots[0].pv.size() > 1) ponderMove = b->roots[0].pv[1];
        if (!silent) {
            report(*b, std::max(1, b->completedDepth), 0);
            const Position& p = b->stackMem[8].pos;
            std::string s = "bestmove " + p.uci(best);
            if (ponderMove) {
                Position q = p;
                q.make(best);
                if (q.is_legal(ponderMove)) s += " ponder " + q.uci(ponderMove);
            }
            std::cout << s << std::endl;
        }
    });
}

template int Worker::search<true>(Stack*, int, int, int, bool);
template int Worker::search<false>(Stack*, int, int, int, bool);
template int Worker::qsearch<true>(Stack*, int, int);
template int Worker::qsearch<false>(Stack*, int, int);

}  // namespace omni
