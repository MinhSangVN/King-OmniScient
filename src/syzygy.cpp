#include "syzygy.h"
#include <algorithm>
#include "../third_party/fathom/tbprobe.h"
#include "search.h"

namespace omni::syzygy {
int Largest = 0;

bool init(const std::string& path) {
    Largest = 0;
    if (path.empty() || path == "<empty>") { tb_free(); return false; }
    if (!tb_init(path.c_str())) return false;
    Largest = int(TB_LARGEST);
    return Largest > 0;
}
#define OMNI_TB_ARGS(p)                                                                                    \
    (p).byColor[WHITE], (p).byColor[BLACK], (p).byType[KING], (p).byType[QUEEN], (p).byType[ROOK], (p).byType[BISHOP], \
        (p).byType[KNIGHT], (p).byType[PAWN]

bool probe_wdl(const Position& p, int& wdl) {
    const unsigned r = tb_probe_wdl(OMNI_TB_ARGS(p), 0, 0, p.ep == NO_SQ ? 0 : p.ep, p.stm == WHITE);
    if (r == TB_RESULT_FAILED) return false;
    wdl = int(r) - 2;
    return true;
}
bool filter_root(const Position& p, std::vector<RootMove>& moves) {
    if (!Largest || popcount(p.occ()) > Largest || p.castling) return false;
    unsigned res[TB_MAX_MOVES];
    const unsigned r = tb_probe_root(OMNI_TB_ARGS(p), p.rule50, 0, p.ep == NO_SQ ? 0 : p.ep, p.stm == WHITE, res);
    if (r == TB_RESULT_FAILED || r == TB_RESULT_CHECKMATE || r == TB_RESULT_STALEMATE) return false;
    auto rank = [&](Move m) {
        for (unsigned* x = res; *x != TB_RESULT_FAILED; x++) {
            static constexpr int promo[5] = {NO_TYPE, QUEEN, ROOK, BISHOP, KNIGHT};
            if (int(TB_GET_FROM(*x)) != m.from() || int(TB_GET_TO(*x)) != m.to()) continue;
            if (promo[TB_GET_PROMOTES(*x)] != (m.is_promo() ? m.promo_type() : NO_TYPE)) continue;
            const int w = int(TB_GET_WDL(*x)), d = int(TB_GET_DTZ(*x));
            return w * 10000 + (w == TB_WIN ? 9999 - d : 0);
        }
        return -1;
    };
    int bestRank = -1;
    for (const RootMove& m : moves) bestRank = std::max(bestRank, rank(m.move));
    if (bestRank < 0) return false;
    std::erase_if(moves, [&](const RootMove& m) { return rank(m.move) != bestRank; });
    for (RootMove& m : moves) m.tbWdl = bestRank / 10000 - 2;
    return true;
}
}  // namespace omni::syzygy
