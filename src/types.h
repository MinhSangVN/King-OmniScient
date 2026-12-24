// OmniScient - basic types shared by every component.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <string>

namespace omni {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8 = int8_t;
using i16 = int16_t;
using i32 = int32_t;
using i64 = int64_t;
using Bitboard = u64;
using Square = int;

inline constexpr int WHITE = 0, BLACK = 1;
inline constexpr int PAWN = 0, KNIGHT = 1, BISHOP = 2, ROOK = 3, QUEEN = 4, KING = 5, NO_TYPE = 6;
inline constexpr int NO_PIECE = 12;
inline constexpr Square NO_SQ = 64;
inline constexpr int MAX_PLY = 128;
inline constexpr int MAX_MOVES = 256;

// Pieces are encoded as color * 6 + type.
constexpr int make_piece(int c, int pt) { return c * 6 + pt; }
constexpr int type_of(int pc) { return pc == NO_PIECE ? NO_TYPE : pc % 6; }
constexpr int color_of(int pc) { return pc / 6; }

constexpr int file_of(Square s) { return s & 7; }
constexpr int rank_of(Square s) { return s >> 3; }
constexpr Square make_square(int f, int r) { return r * 8 + f; }
constexpr Square relative(int c, Square s) { return c == WHITE ? s : s ^ 56; }

// Scores (centipawn-like internal units, side to move relative).
inline constexpr int SCORE_INF = 32001;
inline constexpr int SCORE_NONE = 32002;
inline constexpr int SCORE_MATE = 32000;
inline constexpr int SCORE_MATE_IN_MAX = SCORE_MATE - MAX_PLY;
inline constexpr int SCORE_TB_WIN = SCORE_MATE_IN_MAX - 1;
inline constexpr int SCORE_TB_WIN_IN_MAX = SCORE_TB_WIN - MAX_PLY;
constexpr bool is_win(int s) { return s >= SCORE_TB_WIN_IN_MAX; }
constexpr bool is_loss(int s) { return s <= -SCORE_TB_WIN_IN_MAX; }
constexpr bool is_decisive(int s) { return is_win(s) || is_loss(s); }
constexpr int mated_in(int ply) { return -SCORE_MATE + ply; }
constexpr int mate_in(int ply) { return SCORE_MATE - ply; }

// 16-bit move: 6 bits from, 6 bits to, 4 bits kind.
enum MoveKind : u16 {
    MK_QUIET = 0, MK_DOUBLE = 1, MK_CASTLE_K = 2, MK_CASTLE_Q = 3,
    MK_CAPTURE = 4, MK_EP = 5,
    MK_PROMO = 8,          // 8..11 : N B R Q
    MK_PROMO_CAPTURE = 12  // 12..15: N B R Q
};

struct Move {
    u16 v = 0;
    constexpr Move() = default;
    constexpr explicit Move(u16 raw) : v(raw) {}
    constexpr Move(Square f, Square t, int kind) : v(u16(f | (t << 6) | (kind << 12))) {}
    constexpr Square from() const { return v & 63; }
    constexpr Square to() const { return (v >> 6) & 63; }
    constexpr int kind() const { return v >> 12; }
    constexpr int from_to() const { return v & 4095; }
    constexpr bool is_capture() const { return kind() & 4; }
    constexpr bool is_promo() const { return kind() & 8; }
    constexpr int promo_type() const { return KNIGHT + (kind() & 3); }
    constexpr bool is_castle() const { return kind() == MK_CASTLE_K || kind() == MK_CASTLE_Q; }
    constexpr bool is_ep() const { return kind() == MK_EP; }
    // "Noisy" moves change material immediately (captures and queen promotions).
    constexpr bool is_noisy() const { return is_capture() || kind() == MK_PROMO + 3; }
    constexpr explicit operator bool() const { return v != 0; }
    constexpr bool operator==(const Move& o) const = default;
};
inline constexpr Move MOVE_NONE{};

struct MoveList {
    Move m[MAX_MOVES];
    int n = 0;
    void add(Move x) { m[n++] = x; }
    void add(Square f, Square t, int k) { m[n++] = Move(f, t, k); }
    Move* begin() { return m; }
    Move* end() { return m + n; }
    const Move* begin() const { return m; }
    const Move* end() const { return m + n; }
    bool contains(Move x) const { for (int i = 0; i < n; i++) if (m[i] == x) return true; return false; }
};

// SplitMix64 / xorshift generator: fast, reproducible, good enough for keys and sampling.
struct Rng {
    u64 s;
    explicit Rng(u64 seed) : s(seed) {}
    u64 next() {
        u64 z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    u32 below(u32 n) { return u32((next() >> 32) * n >> 32); }
    double unit() { return double(next() >> 11) * 0x1.0p-53; }
};

}  // namespace omni
