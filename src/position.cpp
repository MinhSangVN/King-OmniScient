#include "position.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>

namespace omni {

// ---------------------------------------------------------------- Zobrist
namespace zobrist {
u64 psq[12][64], castle[16], epFile[8], side;
}
static u64 CuckooKey[8192];
static Move CuckooMove[8192];
static size_t h1(u64 k) { return k & 0x1fff; }
static size_t h2(u64 k) { return (k >> 16) & 0x1fff; }

void zobrist::init() {
    init_bitboards();
    Rng rng(0x4F6D6E6953636965ULL);  // "OmniScie"
    for (auto& p : psq) for (u64& k : p) k = rng.next();
    u64 cr[4];
    for (u64& k : cr) k = rng.next();
    for (int i = 0; i < 16; i++) {
        castle[i] = 0;
        for (int b = 0; b < 4; b++) if (i >> b & 1) castle[i] ^= cr[b];
    }
    for (u64& k : epFile) k = rng.next();
    side = rng.next();
    // Every reversible piece move, stored by the key difference it produces.
    std::memset(CuckooKey, 0, sizeof CuckooKey);
    std::memset((void*)CuckooMove, 0, sizeof CuckooMove);
    for (int c = 0; c < 2; c++)
        for (int pt = KNIGHT; pt <= KING; pt++)
            for (Square a = 0; a < 64; a++)
                for (Square b = a + 1; b < 64; b++) {
                    if (!(piece_attacks(pt, a, 0) & bb(b))) continue;
                    int pc = make_piece(c, pt);
                    Move m(a, b, 0);
                    u64 k = psq[pc][a] ^ psq[pc][b] ^ side;
                    size_t i = h1(k);
                    while (true) {
                        std::swap(CuckooKey[i], k);
                        std::swap(CuckooMove[i], m);
                        if (!m) break;
                        i = i == h1(k) ? h2(k) : h1(k);
                    }
                }
}

bool cuckoo_lookup(u64 diff, Bitboard occ) {
    size_t i = h1(diff);
    if (CuckooKey[i] != diff) {
        i = h2(diff);
        if (CuckooKey[i] != diff) return false;
    }
    Move m = CuckooMove[i];
    return !((Between[m.from()][m.to()] & ~bb(m.to())) & occ);
}

// ---------------------------------------------------------------- pieces
static constexpr u8 CastleMask[64] = {
    2, 0, 0, 0, 3, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 12, 0, 0, 4};

inline void Position::put(int pc, Square s) {
    byType[type_of(pc)] |= bb(s);
    byColor[color_of(pc)] |= bb(s);
    board[s] = u8(pc);
    u64 k = zobrist::psq[pc][s];
    key ^= k;
    int pt = type_of(pc);
    if (pt == PAWN) pawnKey ^= k;
    else {
        nonPawnKey[color_of(pc)] ^= k;
        if (pt <= BISHOP || pt == KING) minorKey ^= k;
    }
}
inline void Position::remove(int pc, Square s) {
    byType[type_of(pc)] ^= bb(s);
    byColor[color_of(pc)] ^= bb(s);
    board[s] = NO_PIECE;
    u64 k = zobrist::psq[pc][s];
    key ^= k;
    int pt = type_of(pc);
    if (pt == PAWN) pawnKey ^= k;
    else {
        nonPawnKey[color_of(pc)] ^= k;
        if (pt <= BISHOP || pt == KING) minorKey ^= k;
    }
}

Bitboard Position::attackers_to(Square s, Bitboard o) const {
    return (PawnAtt[BLACK][s] & pieces(WHITE, PAWN)) | (PawnAtt[WHITE][s] & pieces(BLACK, PAWN)) |
           (KnightAtt[s] & byType[KNIGHT]) | (KingAtt[s] & byType[KING]) |
           (bishop_attacks(s, o) & (byType[BISHOP] | byType[QUEEN])) |
           (rook_attacks(s, o) & (byType[ROOK] | byType[QUEEN]));
}

void Position::update_state() {
    const int us = stm, them = stm ^ 1;
    const Square k = king_sq(us);
    const Bitboard all = occ();
    checkers = attackers_to(k, all) & byColor[them];
    pinned = 0;
    Bitboard snipers = ((rook_attacks(k, 0) & (byType[ROOK] | byType[QUEEN])) |
                        (bishop_attacks(k, 0) & (byType[BISHOP] | byType[QUEEN]))) & byColor[them];
    while (snipers) {
        Square s = pop_lsb(snipers);
        Bitboard b = Between[k][s] & all & ~bb(s);
        if (b && !more_than_one(b)) pinned |= b & byColor[us];
    }
    const Bitboard o = all ^ bb(k);
    pawnThreats = pawn_attacks_bb(them, pieces(them, PAWN));
    Bitboard t = 0;
    for (Bitboard b = pieces(them, KNIGHT); b;) t |= KnightAtt[pop_lsb(b)];
    for (Bitboard b = pieces(them, BISHOP); b;) t |= bishop_attacks(pop_lsb(b), o);
    minorThreats = pawnThreats | t;
    t = 0;
    for (Bitboard b = pieces(them, ROOK); b;) t |= rook_attacks(pop_lsb(b), o);
    rookThreats = minorThreats | t;
    t = 0;
    for (Bitboard b = pieces(them, QUEEN); b;) t |= queen_attacks(pop_lsb(b), o);
    threats = rookThreats | t | KingAtt[king_sq(them)];
}

void Position::refresh() {
    Position copy = *this;
    std::memset(byType, 0, sizeof byType);
    std::memset(byColor, 0, sizeof byColor);
    std::memset(board, NO_PIECE, sizeof board);
    key = pawnKey = minorKey = nonPawnKey[0] = nonPawnKey[1] = 0;
    for (Square s = 0; s < 64; s++) if (copy.board[s] != NO_PIECE) put(copy.board[s], s);
    if (stm == BLACK) key ^= zobrist::side;
    key ^= zobrist::castle[castling];
    if (ep != NO_SQ) {
        if (PawnAtt[stm ^ 1][ep] & pieces(stm, PAWN)) key ^= zobrist::epFile[file_of(ep)];
        else ep = NO_SQ;
    }
    update_state();
}

// ---------------------------------------------------------------- FEN
bool Position::set_fen(const std::string& f) {
    std::istringstream is(f);
    std::string b, side, cr, eps;
    if (!(is >> b)) return false;
    if (!(is >> side)) side = "w";
    if (!(is >> cr)) cr = "-";
    if (!(is >> eps)) eps = "-";
    int hm = 0, fm = 1;
    if (!(is >> hm)) hm = 0;
    if (!(is >> fm)) fm = 1;
    u8 nb[64];
    std::memset(nb, NO_PIECE, 64);
    int r = 7, fl = 0, kings[2] = {0, 0};
    for (char ch : b) {
        if (ch == '/') { if (fl != 8) return false; r--; fl = 0; if (r < 0) return false; }
        else if (ch >= '1' && ch <= '8') { fl += ch - '0'; if (fl > 8) return false; }
        else {
            static const std::string P = "PNBRQKpnbrqk";
            size_t p = P.find(ch);
            if (p == std::string::npos || fl > 7) return false;
            if (p % 6 == KING) kings[p / 6]++;
            if (p % 6 == PAWN && (r == 0 || r == 7)) return false;
            nb[make_square(fl++, r)] = u8(p);
        }
    }
    if (r != 0 || fl != 8 || kings[0] != 1 || kings[1] != 1) return false;
    if (side != "w" && side != "b") return false;
    std::memcpy(board, nb, 64);
    stm = side == "b";
    castling = 0;
    for (char ch : cr) {
        if (ch == 'K' && nb[4] == 5 && nb[7] == 3) castling |= 1;
        if (ch == 'Q' && nb[4] == 5 && nb[0] == 3) castling |= 2;
        if (ch == 'k' && nb[60] == 11 && nb[63] == 9) castling |= 4;
        if (ch == 'q' && nb[60] == 11 && nb[56] == 9) castling |= 8;
    }
    ep = NO_SQ;
    if (eps.size() == 2 && eps[0] >= 'a' && eps[0] <= 'h' && eps[1] == (stm ? '3' : '6')) {
        Square s = make_square(eps[0] - 'a', eps[1] - '1');
        Square victim = s ^ 8;
        if (nb[victim] == make_piece(stm ^ 1, PAWN) && nb[s] == NO_PIECE) ep = u8(s);
    }
    rule50 = u16(std::clamp(hm, 0, 100));
    fullmove = u16(std::clamp(fm, 1, 5000));
    refresh();
    // The side that just moved must not be in check.
    return !(attackers_to(king_sq(stm ^ 1), occ()) & byColor[stm]);
}

std::string Position::fen() const {
    std::string s;
    for (int r = 7; r >= 0; r--) {
        int e = 0;
        for (int f = 0; f < 8; f++) {
            int pc = board[make_square(f, r)];
            if (pc == NO_PIECE) { e++; continue; }
            if (e) s += char('0' + e), e = 0;
            s += "PNBRQKpnbrqk"[pc];
        }
        if (e) s += char('0' + e);
        if (r) s += '/';
    }
    s += stm ? " b " : " w ";
    if (!castling) s += '-';
    for (int i = 0; i < 4; i++) if (castling >> i & 1) s += "KQkq"[i];
    s += ' ';
    if (ep == NO_SQ) s += '-';
    else { s += char('a' + file_of(ep)); s += char('1' + rank_of(ep)); }
    return s + " " + std::to_string(rule50) + " " + std::to_string(fullmove);
}

Position Position::startpos() {
    Position p;
    p.set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    return p;
}

bool Position::insufficient_material() const {
    if (byType[PAWN] | byType[ROOK] | byType[QUEEN]) return false;
    return popcount(occ()) <= 3;
}

// ---------------------------------------------------------------- make
void Position::make(Move m, DirtyPieces* dp) {
    const int us = stm, them = us ^ 1;
    const Square from = m.from(), to = m.to();
    const int pc = board[from];
    DirtyPieces local;
    DirtyPieces& d = dp ? *dp : local;
    d.nAdd = d.nSub = 0;

    if (ep != NO_SQ) { key ^= zobrist::epFile[file_of(ep)]; ep = NO_SQ; }
    rule50++;
    if (us == BLACK) fullmove++;

    if (m.is_capture()) {
        Square cs = m.is_ep() ? to ^ 8 : to;
        int cp = board[cs];
        remove(cp, cs);
        d.off(cp, cs);
        rule50 = 0;
    }
    remove(pc, from);
    d.off(pc, from);
    int placed = m.is_promo() ? make_piece(us, m.promo_type()) : pc;
    put(placed, to);
    d.on(placed, to);
    if (type_of(pc) == PAWN) {
        rule50 = 0;
        if (m.kind() == MK_DOUBLE) {
            Square e = us == WHITE ? from + 8 : from - 8;
            if (PawnAtt[us][e] & pieces(them, PAWN)) {
                ep = u8(e);
                key ^= zobrist::epFile[file_of(e)];
            }
        }
    } else if (m.is_castle()) {
        Square rf = m.kind() == MK_CASTLE_K ? to + 1 : to - 2;
        Square rt = m.kind() == MK_CASTLE_K ? to - 1 : to + 1;
        int rk = make_piece(us, ROOK);
        remove(rk, rf);
        put(rk, rt);
        d.off(rk, rf);
        d.on(rk, rt);
    }
    u8 lost = castling & (CastleMask[from] | CastleMask[to]);
    if (lost) {
        key ^= zobrist::castle[castling];
        castling ^= lost;
        key ^= zobrist::castle[castling];
    }
    stm = u8(them);
    key ^= zobrist::side;
    update_state();
}

void Position::make_null() {
    if (ep != NO_SQ) { key ^= zobrist::epFile[file_of(ep)]; ep = NO_SQ; }
    rule50++;
    stm ^= 1;
    key ^= zobrist::side;
    update_state();
}

u64 Position::key_after(Move m) const {
    int pc = board[m.from()], cap = board[m.to()];
    u64 k = key ^ zobrist::side ^ zobrist::psq[pc][m.from()] ^ zobrist::psq[pc][m.to()];
    if (cap != NO_PIECE) k ^= zobrist::psq[cap][m.to()];
    return k;
}

// ---------------------------------------------------------------- movegen
static inline void add_promos(MoveList& l, Square f, Square t, bool cap, GenType type) {
    int base = cap ? MK_PROMO_CAPTURE : MK_PROMO;
    // Queen promotions and capture-promotions are noisy; quiet underpromotions are quiet.
    if (type != GEN_QUIET) l.add(f, t, base + 3);
    if (cap ? type != GEN_QUIET : type != GEN_NOISY)
        for (int i = 0; i < 3; i++) l.add(f, t, base + i);
}

void Position::generate(MoveList& list, GenType type) const {
    const int us = stm, them = us ^ 1;
    const Bitboard own = byColor[us], opp = byColor[them], all = own | opp, empty = ~all;
    const Square k = king_sq(us);
    Bitboard sel = type == GEN_NOISY ? opp : type == GEN_QUIET ? empty : ~own;

    for (Bitboard t = KingAtt[k] & sel & ~threats; t;) {
        Square to = pop_lsb(t);
        list.add(k, to, (opp & bb(to)) ? MK_CAPTURE : MK_QUIET);
    }
    if (more_than_one(checkers)) return;

    // Squares that resolve a check (all squares when not in check).
    const Bitboard mask = checkers ? Between[k][lsb(checkers)] : ~0ULL;

    if (type != GEN_NOISY && !checkers) {
        int r = us == WHITE ? 0 : 56;
        if ((castling & (us ? 4 : 1)) && !(all & (0x60ULL << r)) && !(threats & (0x60ULL << r)))
            list.add(k, k + 2, MK_CASTLE_K);
        if ((castling & (us ? 8 : 2)) && !(all & (0x0EULL << r)) && !(threats & (0x0CULL << r)))
            list.add(k, k - 2, MK_CASTLE_Q);
    }

    for (Bitboard b = pieces(us, KNIGHT) & ~pinned; b;) {
        Square s = pop_lsb(b);
        for (Bitboard t = KnightAtt[s] & sel & mask; t;) {
            Square to = pop_lsb(t);
            list.add(s, to, (opp & bb(to)) ? MK_CAPTURE : MK_QUIET);
        }
    }
    for (int pt = BISHOP; pt <= QUEEN; pt++)
        for (Bitboard b = pieces(us, pt); b;) {
            Square s = pop_lsb(b);
            Bitboard t = piece_attacks(pt, s, all) & sel & mask;
            if (pinned & bb(s)) t &= Line[k][s];
            while (t) {
                Square to = pop_lsb(t);
                list.add(s, to, (opp & bb(to)) ? MK_CAPTURE : MK_QUIET);
            }
        }

    // Pawns.
    const int up = us == WHITE ? 8 : -8;
    const Bitboard promoRank = us == WHITE ? RANK_8 : RANK_1;
    const Bitboard third = us == WHITE ? rank_bb(2) : rank_bb(5);
    const Bitboard pawns = pieces(us, PAWN);
    const Bitboard freePawns = (pawns & ~pinned) | (pawns & pinned & file_bb(file_of(k)));

    Bitboard one = shift_up(us, freePawns) & empty;
    Bitboard two = shift_up(us, one & third) & empty & mask;
    one &= mask;
    for (Bitboard t = one & promoRank; t;) { Square to = pop_lsb(t); add_promos(list, to - up, to, false, type); }
    if (type != GEN_NOISY) {
        for (Bitboard t = one & ~promoRank; t;) { Square to = pop_lsb(t); list.add(to - up, to, MK_QUIET); }
        while (two) { Square to = pop_lsb(two); list.add(to - 2 * up, to, MK_DOUBLE); }
    }
    if (type != GEN_QUIET) {
        for (Bitboard b = pawns; b;) {
            Square s = pop_lsb(b);
            Bitboard t = PawnAtt[us][s] & opp & mask;
            if (pinned & bb(s)) t &= Line[k][s];
            while (t) {
                Square to = pop_lsb(t);
                if (bb(to) & promoRank) add_promos(list, s, to, true, type);
                else list.add(s, to, MK_CAPTURE);
            }
        }
        if (ep != NO_SQ)
            for (Bitboard b = PawnAtt[them][ep] & pawns; b;) {
                Square s = pop_lsb(b);
                Move m(s, ep, MK_EP);
                Square victim = ep ^ 8;
                Bitboard o = (all ^ bb(s) ^ bb(victim)) | bb(ep);
                bool bad = (rook_attacks(k, o) & opp & (byType[ROOK] | byType[QUEEN])) ||
                           (bishop_attacks(k, o) & opp & (byType[BISHOP] | byType[QUEEN])) ||
                           (KnightAtt[k] & pieces(them, KNIGHT)) ||
                           (PawnAtt[us][k] & pieces(them, PAWN) & ~bb(victim));
                if (!bad) list.add(m);
            }
    }
}

bool Position::is_legal(Move m) const {
    if (!m) return false;
    const int us = stm;
    const Square from = m.from(), to = m.to();
    const int pc = board[from], kind = m.kind();
    if (pc == NO_PIECE || color_of(pc) != us) return false;
    const int pt = type_of(pc);
    // Rare kinds: compare against the generator, which is the reference.
    if (m.is_castle() || m.is_ep()) {
        MoveList l;
        generate(l);
        return l.contains(m);
    }
    if (kind == 6 || kind == 7) return false;
    const Bitboard all = occ();
    if (m.is_capture() != bool(byColor[us ^ 1] & bb(to))) return false;
    if (byColor[us] & bb(to)) return false;
    const Square k = king_sq(us);
    if (pt == KING) return (kind == MK_QUIET || kind == MK_CAPTURE) && (KingAtt[k] & bb(to) & ~threats);
    if (pt == PAWN) {
        const int up = us == WHITE ? 8 : -8;
        const bool last = rank_of(to) == (us == WHITE ? 7 : 0);
        if (m.is_promo() != last) return false;
        if (m.is_capture()) { if (!(PawnAtt[us][from] & bb(to))) return false; }
        else if (kind == MK_DOUBLE) {
            if (rank_of(from) != (us == WHITE ? 1 : 6) || to != from + 2 * up || (all & bb(from + up)) || (all & bb(to))) return false;
        } else if (to != from + up || (all & bb(to))) return false;
    } else {
        if (kind != MK_QUIET && kind != MK_CAPTURE) return false;
        if (!(piece_attacks(pt, from, all) & bb(to))) return false;
    }
    if (checkers) {
        if (more_than_one(checkers)) return false;
        if (!(Between[k][lsb(checkers)] & bb(to))) return false;
    }
    return !(pinned & bb(from)) || (Line[k][from] & bb(to));
}

bool Position::gives_check(Move m) const {
    const int us = stm;
    const Square ek = king_sq(us ^ 1), from = m.from(), to = m.to();
    if (m.is_castle() || m.is_ep()) {
        Position p = *this;
        p.make(m);
        return p.in_check();
    }
    int pt = m.is_promo() ? m.promo_type() : type_of(board[from]);
    Bitboard o = (occ() ^ bb(from)) | bb(to);
    if (pt == PAWN ? PawnAtt[us][to] & bb(ek) : pt != KING && (piece_attacks(pt, to, o) & bb(ek))) return true;
    // Discovered check.
    if (!Line[ek][from] || (Line[ek][from] & bb(to))) return false;
    Bitboard own = byColor[us] & ~bb(from);
    return (rook_attacks(ek, o) & own & (byType[ROOK] | byType[QUEEN])) ||
           (bishop_attacks(ek, o) & own & (byType[BISHOP] | byType[QUEEN]));
}

// Threshold static exchange evaluation. Pinned pieces are ignored as attackers while the
// pinning slider is still on the board.
bool Position::see_ge(Move m, int threshold) const {
    if (m.is_castle()) return threshold <= 0;
    const Square from = m.from(), to = m.to();
    int gain = m.is_capture() ? SeeValue[captured_type(m)] : 0;
    int next = m.is_promo() ? m.promo_type() : type_of(board[from]);
    if (m.is_promo()) gain += SeeValue[next] - SeeValue[PAWN];
    int bal = gain - threshold;
    if (bal < 0) return false;
    bal -= next == KING ? 0 : SeeValue[next];
    if (bal >= 0) return true;

    Bitboard o = (occ() ^ bb(from)) | bb(to);
    if (m.is_ep()) o ^= bb(to ^ 8);
    const Bitboard diag = byType[BISHOP] | byType[QUEEN], orth = byType[ROOK] | byType[QUEEN];
    Bitboard att = attackers_to(to, o) & o;
    int side = stm ^ 1;
    while (true) {
        Bitboard mine = att & byColor[side];
        if (side == stm) mine &= ~pinned | Line[king_sq(side)][to];
        if (!mine) break;
        int pt = PAWN;
        while (!(mine & byType[pt])) pt++;
        if (pt == KING) {
            // The king may only capture if the square is no longer defended.
            if (att & byColor[side ^ 1]) break;
            side ^= 1;
            break;
        }
        o ^= bb(lsb(mine & byType[pt]));
        if (pt == PAWN || pt == BISHOP || pt == QUEEN) att |= bishop_attacks(to, o) & diag;
        if (pt == ROOK || pt == QUEEN) att |= rook_attacks(to, o) & orth;
        att &= o;
        side ^= 1;
        bal = -bal - 1 - SeeValue[pt];
        if (bal >= 0) break;
    }
    return side != stm;
}

// ---------------------------------------------------------------- notation
static std::string sq_name(Square s) { return {char('a' + file_of(s)), char('1' + rank_of(s))}; }

std::string Position::uci(Move m) const {
    if (!m) return "0000";
    std::string s = sq_name(m.from()) + sq_name(m.to());
    if (m.is_promo()) s += "nbrq"[m.kind() & 3];
    return s;
}
Move Position::parse_uci(const std::string& s) const {
    MoveList l;
    generate(l);
    for (Move m : l) if (uci(m) == s) return m;
    return MOVE_NONE;
}
std::string Position::san(Move m) const {
    std::string s;
    int pt = type_of(board[m.from()]);
    if (m.is_castle()) s = m.kind() == MK_CASTLE_K ? "O-O" : "O-O-O";
    else if (pt == PAWN) {
        if (m.is_capture()) { s += char('a' + file_of(m.from())); s += 'x'; }
        s += sq_name(m.to());
        if (m.is_promo()) { s += '='; s += "NBRQ"[m.kind() & 3]; }
    } else {
        s += "PNBRQK"[pt];
        MoveList l;
        generate(l);
        bool amb = false, sameF = false, sameR = false;
        for (Move o : l)
            if (o != m && o.to() == m.to() && board[o.from()] == board[m.from()]) {
                amb = true;
                sameF |= file_of(o.from()) == file_of(m.from());
                sameR |= rank_of(o.from()) == rank_of(m.from());
            }
        if (amb) {
            if (!sameF) s += char('a' + file_of(m.from()));
            else if (!sameR) s += char('1' + rank_of(m.from()));
            else s += sq_name(m.from());
        }
        if (m.is_capture()) s += 'x';
        s += sq_name(m.to());
    }
    Position p = *this;
    p.make(m);
    if (p.in_check()) {
        MoveList l;
        p.generate(l);
        s += l.n ? '+' : '#';
    }
    return s;
}
Move Position::parse_san(const std::string& in) const {
    auto strip = [](std::string s) {
        while (!s.empty() && (s.back() == '+' || s.back() == '#' || s.back() == '!' || s.back() == '?')) s.pop_back();
        return s;
    };
    std::string want = strip(in);
    MoveList l;
    generate(l);
    for (Move m : l) if (strip(san(m)) == want) return m;
    return MOVE_NONE;
}

u64 perft(const Position& pos, int depth, bool split) {
    MoveList l;
    pos.generate(l);
    if (depth <= 1 && !split) return depth == 0 ? 1 : l.n;
    u64 total = 0;
    for (Move m : l) {
        Position p = pos;
        p.make(m);
        u64 n = depth <= 1 ? 1 : perft(p, depth - 1);
        if (split) std::printf("%s: %llu\n", pos.uci(m).c_str(), (unsigned long long)n);
        total += n;
    }
    return total;
}

}  // namespace omni
