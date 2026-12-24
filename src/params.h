// OmniScient - every tunable search constant in one table.
//
// Release builds see plain constexpr values. Builds with -DOMNI_TUNE expose each entry as a UCI
// spin option (used by tuning/spsa) and allow single techniques to be switched off through the
// "DisableFeatures" bit mask (used by benchmark/ablation.py).
#pragma once
#include "types.h"

//  X(name, default, min, max, spsa step)
#define OMNI_PARAMS(X)                 \
    X(AspDelta, 15, 6, 40, 3)          \
    X(AspWiden, 41, 16, 128, 10)       \
    X(RfpMargin, 58, 30, 160, 8)       \
    X(RfpImproving, 22, 0, 160, 10)    \
    X(RfpDepth, 5, 5, 14, 1)           \
    X(RazorBase, 323, 80, 500, 25)     \
    X(RazorMul, 88, 80, 500, 25)      \
    X(NmpBase, 3211, 2048, 7168, 300)  \
    X(NmpDepthMul, 260, 128, 600, 30)  \
    X(NmpEvalDiv, 164, 80, 400, 20)    \
    X(NmpMargin, 339, 0, 360, 25)      \
    X(NmpDepthSlope, 15, 0, 40, 4)     \
    X(ProbcutMargin, 201, 80, 360, 16) \
    X(ProbcutImp, 36, 0, 140, 10)      \
    X(LmpBase, 2, 1, 8, 1)             \
    X(FpBase, 29, 20, 260, 15)        \
    X(FpMul, 86, 30, 200, 10)          \
    X(FpHist, 166, 40, 512, 25)        \
    X(FpDepth, 6, 5, 14, 1)            \
    X(HistPrune, 5449, 1000, 8000, 400)\
    X(SeeQuiet, 43, 8, 60, 4)          \
    X(SeeNoisy, 108, 40, 200, 10)       \
    X(SeeQsearch, -53, -200, 40, 12)   \
    X(QsFutility, 117, 50, 400, 20)    \
    X(SeMargin, 38, 10, 64, 4)         \
    X(SeDouble, 22, 4, 60, 4)          \
    X(SeTriple, 31, 30, 240, 14)       \
    X(SeDepth, 5, 4, 10, 1)            \
    X(LmrQuietBase, 1714, 256, 2048, 90)  \
    X(LmrQuietDiv, 2896, 1500, 4000, 120) \
    X(LmrNoisyBase, -4, -512, 1024, 80)  \
    X(LmrNoisyDiv, 2974, 2000, 5500, 180) \
    X(LmrCut, 1615, 512, 3072, 130)    \
    X(LmrPv, 791, 0, 2048, 110)       \
    X(LmrTtPv, 1644, 0, 2048, 110)      \
    X(LmrCheck, 1399, 0, 2048, 110)     \
    X(LmrImproving, 75, 0, 2048, 100) \
    X(LmrTtNoisy, 131, 0, 2048, 100)   \
    X(LmrCutoffs, 1666, 0, 2048, 100)   \
    X(LmrKiller, 1710, 0, 2048, 100)    \
    X(LmrHist, 15391, 3000, 20000, 700) \
    X(LmrNoisyHist, 9572, 3000, 20000, 700) \
    X(LmrDeeper, 24, 10, 120, 8)       \
    X(LmrShallower, 31, 0, 40, 3)       \
    X(HistBonusMul, 221, 60, 400, 20)  \
    X(HistBonusOff, 51, -100, 300, 20) \
    X(HistBonusMax, 916, 600, 3600, 150) \
    X(HistMalusMul, 398, 60, 400, 20)  \
    X(HistMalusOff, 119, -100, 300, 20) \
    X(HistMalusMax, 1056, 600, 3600, 150) \
    X(CapBonusMul, 94, 40, 400, 20)   \
    X(CapMalusMul, 212, 40, 400, 20)   \
    X(CorrPawn, 59, 0, 160, 8)         \
    X(CorrNonPawn, 77, 0, 160, 8)      \
    X(CorrMinor, 57, 0, 160, 8)        \
    X(CorrCont, 35, 0, 160, 8)         \
    X(ThreatEscape, 11468, 0, 24000, 900) \
    X(CheckBonus, 6484, 0, 20000, 800) \
    X(MatScaleBase, 928, 500, 1000, 30)\
    X(MatScaleMul, 7, 0, 10, 1)        \
    X(TmBase, 48, 25, 90, 5)           \
    X(TmInc, 78, 40, 100, 6)           \
    X(TmNodeBase, 215, 130, 300, 12)   \
    X(TmNodeMul, 165, 60, 260, 12)

namespace omni::P {
#ifdef OMNI_TUNE
#define X(n, d, lo, hi, st) inline int n = d;
inline u32 Disabled = 0;
inline u32 Experiment = 0;  // bit mask of candidate changes under test, never set in release builds
#else
#define X(n, d, lo, hi, st) inline constexpr int n = d;
inline constexpr u32 Disabled = 0;
inline constexpr u32 Experiment = 0;
#endif
OMNI_PARAMS(X)
#undef X
}  // namespace omni::P

namespace omni {
// Techniques that can be ablated. Order is part of the benchmark reports; append only.
enum Feature {
    F_NULL_MOVE, F_RFP, F_RAZOR, F_PROBCUT, F_IIR, F_LMP, F_FUTILITY, F_SEE_PRUNE, F_HIST_PRUNE,
    F_SINGULAR, F_LMR, F_KILLER, F_COUNTER, F_CONTHIST, F_PAWNHIST, F_CORRHIST, F_THREAT_HIST,
    F_QS_FUTILITY, F_MATE_DIST, F_ASPIRATION, F_CUCKOO, F_TT_CUTOFF, F_MULTI_EXT, F_HINDSIGHT,
    F_CHECK_EXT, F_MATERIAL_SCALE, F_NB
};
inline constexpr const char* FeatureName[F_NB] = {
    "null-move pruning", "reverse futility pruning", "razoring", "probcut", "internal iterative reduction",
    "late move pruning", "futility pruning", "SEE pruning", "history pruning", "singular extensions",
    "late move reductions", "killer move", "countermove", "continuation history", "pawn-structure history",
    "correction history", "threat-aware butterfly history", "qsearch futility", "mate distance pruning",
    "aspiration windows", "upcoming-repetition detection", "TT cutoffs", "double/triple/negative extensions",
    "hindsight depth adjustment", "check extension", "material scaling of eval"};
inline bool trial(int i) { return P::Experiment >> i & 1; }
inline bool on(Feature f) { return !(P::Disabled >> f & 1); }
}  // namespace omni
