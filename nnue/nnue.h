// OmniScient NNUE - efficiently updatable network, inference side.
//
//   inputs  : (piece colour, piece type, square) from each perspective = 768 features, optionally
//             multiplied by king buckets, horizontally mirrored so our king is on files a-d
//   layer 1 : HIDDEN int16 accumulators per perspective
//   act.    : SCReLU  clamp(x, 0, QA)^2
//   output  : one linear head per material bucket
//
// The compile-time dimensions must match the header of the network file. Build variants with
//   make HIDDEN=384 KING_BUCKETS=4 EVALFILE=path/to/net
#pragma once
#include <string>
#include "../src/position.h"

#ifndef OMNI_HIDDEN
#define OMNI_HIDDEN 256
#endif
#ifndef OMNI_KING_BUCKETS
#define OMNI_KING_BUCKETS 1
#endif

namespace omni::nnue {

inline constexpr int HIDDEN = OMNI_HIDDEN;
inline constexpr int KING_BUCKETS = OMNI_KING_BUCKETS;
inline constexpr int OUTPUT_BUCKETS = 8;
inline constexpr int INPUTS = 768 * KING_BUCKETS;
inline constexpr int QA = 255, QB = 64, SCALE = 400;
static_assert(HIDDEN % 32 == 0);

// Bucket of a (perspective-relative, mirrored to files a-d) king square.
constexpr int king_bucket(Square rel) {
    if constexpr (KING_BUCKETS == 1) return 0;
    const int f = file_of(rel) > 3 ? 7 - file_of(rel) : file_of(rel), r = rank_of(rel);
    if constexpr (KING_BUCKETS == 4) return r >= 3 ? 3 : r >= 1 ? 2 : f <= 1 ? 0 : 1;
    if constexpr (KING_BUCKETS == 8) return r >= 4 ? 7 : r >= 2 ? 6 : r == 1 ? 4 + (f >= 2) : f;
    return 0;
}
constexpr int output_bucket(int pieceCount) { return (pieceCount - 2) / 4; }

// Input index of a piece seen from `persp` whose king stands on `ksq`.
constexpr int feature(int persp, Square ksq, int pc, Square s) {
    const Square k = relative(persp, ksq);
    const Square q = relative(persp, s) ^ (file_of(k) > 3 ? 7 : 0);
    return king_bucket(k) * 768 + (color_of(pc) != persp) * 384 + type_of(pc) * 64 + q;
}

struct FileHeader {
    char magic[4];  // "OMNN"
    u32 version, inputBuckets, hidden, outputBuckets, qa, qb, scale;
};

struct Network {
    alignas(64) i16 ftW[INPUTS][HIDDEN];
    alignas(64) i16 ftB[HIDDEN];
    alignas(64) i16 outW[OUTPUT_BUCKETS][2 * HIDDEN];
    alignas(64) i32 outB[OUTPUT_BUCKETS];
};

extern Network Net;
extern bool Loaded;
bool load_embedded();
bool load_file(const std::string& path, std::string* err = nullptr);
const char* simd_name();

struct Entry {
    alignas(64) i16 v[2][HIDDEN];
    DirtyPieces dirty;
    u8 ksq[2];
    bool ready[2];
};

// Per-thread accumulator stack with lazy updates and a refresh cache.
class Accumulators {
public:
    void reset(const Position& pos);
    void push(const Position& after, const DirtyPieces& dp);
    void push_null();
    void pop() { top--; }
    int evaluate(const Position& pos);
private:
    struct Cache {
        alignas(64) i16 v[HIDDEN];
        Bitboard color[2], type[6];
    };
    void materialize(int persp, const Position& pos);
    void refresh(int persp, const Position& pos, Entry& e);
    Entry stack[MAX_PLY + 8];
    Cache cache[2][2][KING_BUCKETS];
    int top = 0;
};

}  // namespace omni::nnue
