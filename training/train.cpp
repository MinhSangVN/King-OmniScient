// OmniScient NNUE trainer (CPU, no external dependencies).
//
// train --data a.osg[,b.osg...] --out nets/x.nnue [--epochs 30] [--batch 16384] [--lr 0.001]
//       [--lr-end 0.00002] [--wdl 0.25] [--threads 2] [--resume ckpt] [--init net.nnue] [--log log.json]
//       [--report]  (only print data set statistics)
//
// Loss: ( sigmoid(out) - target )^2,
//       target = (1 - wdl) * sigmoid(score / 400) + wdl * game result.
// Optimizer: Adam with decoupled weight decay, cosine learning-rate schedule.
// The hidden size and king bucket count come from the same compile-time options as the engine.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include "../nnue/nnue.h"
#include "format.h"
using namespace omni;
using nnue::HIDDEN;
using nnue::INPUTS;
using nnue::OUTPUT_BUCKETS;

static constexpr float K = 400.0f;
static float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// Parameters live in one flat array: ftW[INPUTS][H], ftB[H], outW[OB][2H], outB[OB].
static constexpr size_t N_FT = size_t(INPUTS) * HIDDEN, OFF_FTB = N_FT, OFF_OW = OFF_FTB + HIDDEN,
                        OFF_OB = OFF_OW + size_t(OUTPUT_BUCKETS) * 2 * HIDDEN, N_NET = OFF_OB + OUTPUT_BUCKETS;
// With king buckets the inputs are factorised: every bucket is a shared base plus its own delta.
// The base (stored behind the network) sees all positions, so buckets do not dilute the data.
// Both are merged when the network is exported.
static constexpr bool FACTOR = nnue::KING_BUCKETS > 1;
static constexpr size_t OFF_BASE = (N_NET + 15) & ~size_t(15), N_PARAM = FACTOR ? OFF_BASE + size_t(768) * HIDDEN : N_NET;
using Vec = std::vector<float>;

struct AlignedBuf {
    float* p;
    AlignedBuf() : p(static_cast<float*>(std::aligned_alloc(64, (N_PARAM * 4 + 63) & ~size_t(63)))) { zero(); }
    ~AlignedBuf() { std::free(p); }
    void zero() { std::memset(p, 0, N_PARAM * 4); }
};

struct Batch { const PackedPos* p; size_t n; };

// Forward and (optionally) backward pass; returns summed loss.
static double run_batch(const float* __restrict w, float* __restrict g, Batch b, float wdl, double* plainWdlLoss = nullptr) {
    alignas(64) float acc[2][HIDDEN], act[2][HIDDEN], back[2][HIDDEN];
    double loss = 0;
    for (size_t i = 0; i < b.n; i++) {
        const PackedPos& e = b.p[i];
        int feat[2][32], n = 0;
        Square ks[2] = {0, 0};
        u8 pcs[32], sqs[32];
        for (Bitboard o = e.occ; o; n++) {
            sqs[n] = u8(pop_lsb(o));
            pcs[n] = (e.pieces[n >> 1] >> (4 * (n & 1))) & 15;
            if (type_of(pcs[n]) == KING) ks[color_of(pcs[n])] = sqs[n];
        }
        const int persp[2] = {e.stm, e.stm ^ 1};
        for (int s = 0; s < 2; s++) {
            float* __restrict a = acc[s];
            std::memcpy(a, w + OFF_FTB, sizeof acc[s]);
            for (int k = 0; k < n; k++) {
                feat[s][k] = nnue::feature(persp[s], ks[persp[s]], pcs[k], sqs[k]);
                const float* __restrict c = w + size_t(feat[s][k]) * HIDDEN;
                if constexpr (FACTOR) {
                    const float* __restrict q = w + OFF_BASE + size_t(feat[s][k] % 768) * HIDDEN;
                    for (int j = 0; j < HIDDEN; j++) a[j] += c[j] + q[j];
                } else for (int j = 0; j < HIDDEN; j++) a[j] += c[j];
            }
            for (int j = 0; j < HIDDEN; j++) { float v = std::min(std::max(a[j], 0.0f), 1.0f); act[s][j] = v; }
        }
        const int ob = nnue::output_bucket(n);
        const float* ow = w + OFF_OW + size_t(ob) * 2 * HIDDEN;
        float out = w[OFF_OB + size_t(ob)];
        for (int s = 0; s < 2; s++) {
            const float* __restrict o = ow + s * HIDDEN;
            float sum = 0;
            for (int j = 0; j < HIDDEN; j++) sum += act[s][j] * act[s][j] * o[j];
            out += sum;
        }
        const float q = sigmoid(out);
        const float res = e.stm ? 1 - e.result * 0.5f : e.result * 0.5f;
        const float t = (1 - wdl) * sigmoid(e.score / K) + wdl * res;
        loss += (q - t) * (q - t);
        if (plainWdlLoss) *plainWdlLoss += (q - res) * (q - res);
        if (!g) continue;
        const float d = 2 * (q - t) * q * (1 - q);
        g[OFF_OB + size_t(ob)] += d;
        float* gow = g + OFF_OW + size_t(ob) * 2 * HIDDEN;
        for (int s = 0; s < 2; s++) {
            const float* __restrict o = ow + s * HIDDEN;
            float* __restrict go = gow + s * HIDDEN;
            float* __restrict bk = back[s];
            for (int j = 0; j < HIDDEN; j++) {
                const float v = act[s][j];
                go[j] += d * v * v;
                bk[j] = (acc[s][j] > 0 && acc[s][j] < 1) ? 2 * d * v * o[j] : 0.0f;
            }
            float* __restrict gb = g + OFF_FTB;
            for (int j = 0; j < HIDDEN; j++) gb[j] += bk[j];
            for (int k = 0; k < n; k++) {
                float* __restrict gc = g + size_t(feat[s][k]) * HIDDEN;
                for (int j = 0; j < HIDDEN; j++) gc[j] += bk[j];
                if constexpr (FACTOR) {
                    float* __restrict gq = g + OFF_BASE + size_t(feat[s][k] % 768) * HIDDEN;
                    for (int j = 0; j < HIDDEN; j++) gq[j] += bk[j];
                }
            }
        }
    }
    return loss;
}

static bool export_net(const std::string& path, const float* w) {
    nnue::FileHeader h{{'O', 'M', 'N', 'N'}, 1, nnue::KING_BUCKETS, HIDDEN, OUTPUT_BUCKETS, nnue::QA, nnue::QB, nnue::SCALE};
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fwrite(&h, sizeof h, 1, f);
    std::vector<i16> q(N_NET);
    auto rnd = [](float x) { return i16(std::lround(std::clamp(x, -32000.0f, 32000.0f))); };
    for (size_t i = 0; i < OFF_OW; i++) {
        float v = w[i];
        if constexpr (FACTOR) if (i < N_FT) v += w[OFF_BASE + i % (size_t(768) * HIDDEN)];
        q[i] = rnd(v * nnue::QA);
    }
    for (size_t i = OFF_OW; i < OFF_OB; i++) q[i] = i16(std::clamp(std::lround(w[i] * nnue::QB), -127L, 127L));
    fwrite(q.data(), 2, OFF_OB, f);
    for (int i = 0; i < OUTPUT_BUCKETS; i++) { i32 b = i32(std::lround(w[OFF_OB + size_t(i)] * nnue::QA * nnue::QB)); fwrite(&b, 4, 1, f); }
    return fclose(f) == 0;
}

// Start from a finished network. A single-bucket network becomes the shared base of a bucketed one.
static bool import_net(const std::string& path, float* w) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    nnue::FileHeader h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && !std::memcmp(h.magic, "OMNN", 4) && h.hidden == HIDDEN && h.outputBuckets == OUTPUT_BUCKETS &&
              (h.inputBuckets == 1 || h.inputBuckets == nnue::KING_BUCKETS);
    if (ok) {
        const size_t nft = size_t(768) * h.inputBuckets * HIDDEN, rest = OFF_OB - N_FT;
        std::vector<i16> q(nft + rest);
        i32 b[OUTPUT_BUCKETS];
        ok = fread(q.data(), 2, q.size(), f) == q.size() && fread(b, 4, OUTPUT_BUCKETS, f) == OUTPUT_BUCKETS;
        std::memset(w, 0, N_PARAM * 4);
        float* ft = FACTOR && h.inputBuckets == 1 ? w + OFF_BASE : w;
        for (size_t i = 0; i < nft; i++) ft[i] = float(q[i]) / nnue::QA;
        for (size_t i = 0; i < rest; i++) w[N_FT + i] = float(q[nft + i]) / float(N_FT + i < OFF_OW ? nnue::QA : nnue::QB);
        for (int i = 0; i < OUTPUT_BUCKETS; i++) w[OFF_OB + size_t(i)] = float(b[i]) / float(nnue::QA * nnue::QB);
    }
    fclose(f);
    return ok;
}

struct Stats {
    u64 games = 0, plies = 0, kept = 0, sources[SRC_NB] = {}, wdl[3] = {};
    u64 phase[3] = {}, check = 0, tactical = 0, extreme = 0, early = 0;
    u64 oppositeCastling = 0, imbalance = 0, sharp = 0, passedPawn = 0, pawnless = 0;
};

int main(int argc, char** argv) {
    std::string data, out = "nets/new.nnue", resume, init, log;
    int epochs = 30, threads = 2;
    size_t batch = 16384, maxPos = 90000000;
    float lr0 = 1e-3f, lr1 = 2e-5f, wdl = 0.25f, wd = 1e-2f;
    u64 seed = 42;
    bool report = false;
    std::string version = "dev";
    for (int i = 1; i < argc; i++) {
        std::string k = argv[i];
        if (k == "--report") { report = true; continue; }
        if (i + 1 >= argc) return 1;
        std::string v = argv[++i];
        if (k == "--data") data = v;
        else if (k == "--out") out = v;
        else if (k == "--epochs") epochs = std::stoi(v);
        else if (k == "--batch") batch = std::stoul(v);
        else if (k == "--lr") lr0 = std::stof(v);
        else if (k == "--lr-end") lr1 = std::stof(v);
        else if (k == "--wdl") wdl = std::stof(v);
        else if (k == "--wd") wd = std::stof(v);
        else if (k == "--threads") threads = std::stoi(v);
        else if (k == "--resume") resume = v;
        else if (k == "--init") init = v;
        else if (k == "--log") log = v;
        else if (k == "--seed") seed = std::stoull(v);
        else if (k == "--max-positions") maxPos = std::stoull(v);
        else if (k == "--version") version = v;
        else { fprintf(stderr, "unknown argument %s\n", k.c_str()); return 1; }
    }
    zobrist::init();

    // ---- load, replay, filter
    std::vector<PackedPos> train, val;
    train.reserve(std::min<size_t>(maxPos, 4000000));
    Stats st;
    std::istringstream ds(data);
    for (std::string path; std::getline(ds, path, ',');) {
        const bool ok = for_each_game(path, [&](const GameHeader& h, const std::vector<GameMove>& mv) {
            if (train.size() >= maxPos) return;
            const bool isVal = st.games % 64 == 63;   // hold out whole games, never single positions
            st.games++;
            st.sources[h.source]++;
            st.wdl[h.start.result]++;
            Position p = unpack(h.start);
            for (size_t i = 0; i < mv.size(); i++) {
                const Move m(mv[i].move);
                const int sc = mv[i].score;
                st.plies++;
                if (!p.is_legal(m)) break;
                // Quiescent, undecided positions only: the network must learn static evaluation.
                const bool chk = p.in_check(), tac = m.is_noisy() || m.is_promo(), ext = std::abs(sc) > 3000;
                st.check += chk;
                st.tactical += !chk && tac;
                st.extreme += !chk && !tac && ext;
                if (!chk && !tac && !ext) {
                    st.kept++;
                    const int npm = 3 * popcount(p.byType[KNIGHT] | p.byType[BISHOP]) + 5 * popcount(p.byType[ROOK]) + 9 * popcount(p.byType[QUEEN]);
                    st.phase[npm > 52 ? 0 : npm > 26 ? 1 : 2]++;
                    const int kf0 = file_of(p.king_sq(0)), kf1 = file_of(p.king_sq(1));
                    st.oppositeCastling += npm > 26 && ((kf0 <= 2 && kf1 >= 5) || (kf0 >= 5 && kf1 <= 2));
                    bool imb = false;
                    for (int t = KNIGHT; t <= QUEEN; t++) imb |= popcount(p.pieces(0, t)) != popcount(p.pieces(1, t));
                    st.imbalance += imb;
                    st.sharp += i + 2 < mv.size() && std::abs(mv[i].score - mv[i + 2].score) > 80;
                    st.pawnless += !p.byType[PAWN];
                    (isVal ? val : train).push_back(pack(p, sc, h.start.result));
                }
                p.make(m);
            }
        });
        if (!ok) { fprintf(stderr, "cannot read %s\n", path.c_str()); return 1; }
    }
    char stats[1024];
    const double kp = std::max<double>(1, double(st.kept)), gm = std::max<double>(1, double(st.games));
    snprintf(stats, sizeof stats,
             "{\"games\": %llu, \"plies\": %llu, \"positions_kept\": %llu, \"in_check\": %llu, \"tactical_best_move\": %llu, \"decided\": %llu, "
             "\"white_win\": %.3f, \"draw\": %.3f, \"black_win\": %.3f, \"opening\": %.3f, \"middlegame\": %.3f, \"endgame\": %.3f, "
             "\"opposite_castling\": %.4f, \"material_imbalance\": %.3f, \"sharp\": %.3f, \"src_random\": %.3f, \"src_book\": %.3f, \"src_endgame\": %.3f, \"src_imbalance\": %.3f}",
             (unsigned long long)st.games, (unsigned long long)st.plies, (unsigned long long)st.kept, (unsigned long long)st.check, (unsigned long long)st.tactical, (unsigned long long)st.extreme,
             st.wdl[2] / gm, st.wdl[1] / gm, st.wdl[0] / gm, st.phase[0] / kp, st.phase[1] / kp, st.phase[2] / kp, st.oppositeCastling / kp, st.imbalance / kp, st.sharp / kp,
             st.sources[0] / gm, st.sources[1] / gm, st.sources[2] / gm, st.sources[3] / gm);
    printf("dataset %s\ntrain %zu validation %zu\n", stats, train.size(), val.size());
    fflush(stdout);
    if (report) return 0;
    if (train.size() < batch) { fprintf(stderr, "not enough data\n"); return 1; }

    // ---- parameters
    auto W = std::make_unique<AlignedBuf>(), M = std::make_unique<AlignedBuf>(), V = std::make_unique<AlignedBuf>();
    Rng rng(seed);
    for (size_t i = 0; i < N_FT; i++) W->p[i] = float(rng.unit() * 2 - 1) * 0.08f;
    for (size_t i = OFF_FTB; i < OFF_OW; i++) W->p[i] = 0.1f;
    for (size_t i = OFF_OW; i < OFF_OB; i++) W->p[i] = float(rng.unit() * 2 - 1) / std::sqrt(2.0f * HIDDEN) * 1.7f;
    if constexpr (FACTOR) for (size_t i = 0; i < N_FT; i++) { if (i < size_t(768) * HIDDEN) W->p[OFF_BASE + i] = W->p[i]; W->p[i] = 0; }
    if (!init.empty()) {
        if (!import_net(init, W->p)) { fprintf(stderr, "cannot start from %s\n", init.c_str()); return 1; }
        printf("initialised from %s\n", init.c_str());
    }
    if (!resume.empty()) {
        FILE* f = fopen(resume.c_str(), "rb");
        if (!f || fread(W->p, 4, N_PARAM, f) != N_PARAM) { fprintf(stderr, "bad checkpoint\n"); return 1; }
        fclose(f);
        printf("resumed from %s\n", resume.c_str());
    }
    std::vector<std::unique_ptr<AlignedBuf>> G;
    for (int i = 0; i < threads; i++) G.push_back(std::make_unique<AlignedBuf>());

    auto parallel = [&](auto fn) {
        std::vector<std::thread> t;
        for (int i = 1; i < threads; i++) t.emplace_back(fn, i);
        fn(0);
        for (auto& x : t) x.join();
    };
    const size_t steps = train.size() / batch, totalSteps = steps * size_t(epochs);
    size_t step = 0;
    std::string hist;
    const auto t0 = std::chrono::steady_clock::now();
    double valLoss = 0, valWdl = 0, trainLoss = 0;
    for (int ep = init.empty() ? 1 : 0; ep <= epochs; ep++) {
        for (size_t i = train.size(); i > 1; i--) std::swap(train[i - 1], train[(unsigned __int128)rng.next() * i >> 64]);
        double lossSum = 0;
        float lr = 0;
        for (size_t b = 0; ep && b < steps; b++, step++) {   // epoch 0 only validates the starting network
            std::vector<double> l(size_t(threads), 0.0);
            const float prog = float(step) / float(totalSteps);
            const float warm = std::min(1.0f, float(step + 1) / 200.0f);
            lr = warm * (lr1 + 0.5f * (lr0 - lr1) * (1 + std::cos(3.14159265f * prog)));
            const float bc1 = 1 - std::pow(0.9f, float(step + 1)), bc2 = 1 - std::pow(0.999f, float(step + 1));
            parallel([&](int id) {
                G[size_t(id)]->zero();
                const size_t a = batch * size_t(id) / size_t(threads), z = batch * size_t(id + 1) / size_t(threads);
                l[size_t(id)] = run_batch(W->p, G[size_t(id)]->p, {train.data() + b * batch + a, z - a}, wdl);
            });
            parallel([&](int id) {
                const size_t a = (N_PARAM * size_t(id) / size_t(threads)) & ~size_t(15), z = id + 1 == threads ? N_PARAM : (N_PARAM * size_t(id + 1) / size_t(threads)) & ~size_t(15);
                float *__restrict w = W->p, *__restrict m = M->p, *__restrict v = V->p, *__restrict g = G[0]->p;
                for (int t = 1; t < threads; t++) { const float* __restrict h = G[size_t(t)]->p; for (size_t i = a; i < z; i++) g[i] += h[i]; }
                const float inv = 1.0f / float(batch), step1 = lr / bc1, dec = 1 - lr * wd, ib2 = 1 / bc2;
                for (size_t i = a; i < z; i++) {
                    const float x = g[i] * inv;
                    m[i] = 0.9f * m[i] + 0.1f * x;
                    v[i] = 0.999f * v[i] + 0.001f * x * x;
                    // Clipping keeps every weight inside its quantized range.
                    w[i] = std::min(std::max(w[i] * dec - step1 * m[i] / (std::sqrt(v[i] * ib2) + 1e-8f), -1.98f), 1.98f);
                }
            });
            for (double x : l) lossSum += x;
        }
        trainLoss = lossSum / double(steps * batch);
        std::vector<double> vl(size_t(threads), 0.0), vw(size_t(threads), 0.0);
        parallel([&](int id) {
            const size_t a = val.size() * size_t(id) / size_t(threads), z = val.size() * size_t(id + 1) / size_t(threads);
            vl[size_t(id)] = run_batch(W->p, nullptr, {val.data() + a, z - a}, wdl, &vw[size_t(id)]);
        });
        valLoss = valWdl = 0;
        for (double x : vl) valLoss += x / double(std::max<size_t>(1, val.size()));
        for (double x : vw) valWdl += x / double(std::max<size_t>(1, val.size()));
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        printf("epoch %d/%d lr %.6f train %.6f val %.6f val_result %.6f  %.0f pos/s\n", ep, epochs, lr, trainLoss, valLoss, valWdl, double(step * batch) / sec);
        fflush(stdout);
        char row[160];
        snprintf(row, sizeof row, "%s[%.6f, %.6f, %.6f]", hist.empty() ? "" : ", ", trainLoss, valLoss, valWdl);
        hist += row;
        if (!export_net(out, W->p)) { fprintf(stderr, "cannot write %s\n", out.c_str()); return 1; }
    }
    if (FILE* f = fopen((out + ".ckpt").c_str(), "wb")) { fwrite(W->p, 4, N_PARAM, f); fclose(f); }
    if (!log.empty())
        if (FILE* f = fopen(log.c_str(), "w")) {
            fprintf(f, "{\n  \"version\": \"%s\",\n  \"architecture\": \"(768x%d -> %d)x2 -> 1x%d SCReLU, mirrored\",\n  \"data\": \"%s\",\n  \"dataset\": %s,\n"
                       "  \"train_positions\": %zu,\n  \"validation_positions\": %zu,\n  \"epochs\": %d,\n  \"batch\": %zu,\n  \"lr\": [%g, %g],\n  \"wdl_weight\": %g,\n  \"weight_decay\": %g,\n  \"seed\": %llu,\n"
                       "  \"resumed_from\": \"%s\",\n  \"final_train_loss\": %.6f,\n  \"final_validation_loss\": %.6f,\n  \"final_validation_result_loss\": %.6f,\n  \"seconds\": %.0f,\n  \"history_train_val_result\": [%s]\n}\n",
                    version.c_str(), nnue::KING_BUCKETS, HIDDEN, OUTPUT_BUCKETS, data.c_str(), stats, train.size(), val.size(), epochs, batch, double(lr0), double(lr1), double(wdl), double(wd), (unsigned long long)seed,
                    (init.empty() ? resume : init).c_str(), trainLoss, valLoss, valWdl, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), hist.c_str());
            fclose(f);
        }
}
