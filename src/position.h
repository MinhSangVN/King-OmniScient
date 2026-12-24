// OmniScient - board representation (copy-make), legal move generation, SEE.
#pragma once
#include <string>
#include <vector>
#include "bitboard.h"

namespace omni {

enum GenType { GEN_ALL, GEN_NOISY, GEN_QUIET };

// Record of piece changes made by a move; consumed by the NNUE accumulator.
struct DirtyPieces {
    struct Item { u8 pc, sq; };
    Item add[2], sub[2];
    int nAdd = 0, nSub = 0;
    void on(int pc, Square s) { add[nAdd++] = {u8(pc), u8(s)}; }
    void off(int pc, Square s) { sub[nSub++] = {u8(pc), u8(s)}; }
};

struct Position {
    Bitboard byType[6];
    Bitboard byColor[2];
    u8 board[64];
    u64 key;             // full Zobrist key
    u64 pawnKey;         // pawns of both sides
    u64 nonPawnKey[2];   // pieces (incl. king) of each side
    u64 minorKey;        // knights, bishops and kings
    Bitboard checkers;   // enemy pieces giving check to the side to move
    Bitboard pinned;     // own pieces pinned to the king of the side to move
    Bitboard threats;    // squares attacked by the opponent (x-raying our king)
    Bitboard pawnThreats, minorThreats, rookThreats;  // subsets by attacker value
    u16 rule50;
    u16 fullmove;
    u8 stm;
    u8 castling;         // bits: 1 WK, 2 WQ, 4 BK, 8 BQ
    u8 ep;               // en-passant target square, only when a capture is pseudo-legal
    u8 pad = 0;

    // --- setup and I/O
    bool set_fen(const std::string& fen);
    std::string fen() const;
    static Position startpos();

    // --- queries
    Bitboard occ() const { return byColor[0] | byColor[1]; }
    Bitboard pieces(int c, int pt) const { return byColor[c] & byType[pt]; }
    int piece_on(Square s) const { return board[s]; }
    Square king_sq(int c) const { return lsb(pieces(c, KING)); }
    bool in_check() const { return checkers != 0; }
    Bitboard non_pawn(int c) const { return byColor[c] & ~(byType[PAWN] | byType[KING]); }
    Bitboard attackers_to(Square s, Bitboard occ) const;
    int captured_type(Move m) const { return m.is_ep() ? PAWN : type_of(board[m.to()]); }
    bool insufficient_material() const;

    // --- moves
    void generate(MoveList& list, GenType type = GEN_ALL) const;  // strictly legal
    bool is_legal(Move m) const;   // full validation of an arbitrary 16-bit move
    bool gives_check(Move m) const;
    void make(Move m, DirtyPieces* dp = nullptr);
    void make_null();
    u64 key_after(Move m) const;   // approximate, for prefetching
    bool see_ge(Move m, int threshold) const;

    // --- notation
    std::string uci(Move m) const;
    Move parse_uci(const std::string& s) const;
    std::string san(Move m) const;
    Move parse_san(const std::string& s) const;

    void refresh();  // recompute keys, checkers, pins, threats from the pieces
private:
    void put(int pc, Square s);
    void remove(int pc, Square s);
    void update_state();
};

namespace zobrist {
extern u64 psq[12][64], castle[16], epFile[8], side;
void init();
}

// Upcoming-repetition tables (Marcel van Kervinck's cuckoo scheme).
bool cuckoo_lookup(u64 diff, Bitboard occ);

u64 perft(const Position& pos, int depth, bool split = false);

// See values used by exchange evaluation and capture ordering.
inline constexpr int SeeValue[7] = {100, 320, 330, 510, 950, 0, 0};

}  // namespace omni
