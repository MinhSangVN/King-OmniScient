#include "nnue.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#if defined(__AVX2__) || defined(__AVX512BW__) || defined(__SSE4_1__)
#include <immintrin.h>
#endif

namespace omni::nnue {

Network Net;
bool Loaded = false;

#ifdef OMNI_EVALFILE
__asm__(
    ".section .rodata\n"
    ".balign 64\n.global omni_net_begin\n.global omni_net_end\n"
    "omni_net_begin:\n"
    ".incbin \"" OMNI_EVALFILE "\"\n"
    "omni_net_end:\n"
    ".byte 0\n"
    ".previous\n");
extern "C" const unsigned char omni_net_begin[], omni_net_end[];
#endif

static bool parse(const unsigned char* d, size_t n, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    FileHeader h;
    const size_t want = sizeof h + sizeof(i16) * (size_t(INPUTS) * HIDDEN + HIDDEN + OUTPUT_BUCKETS * 2 * HIDDEN) + 4 * OUTPUT_BUCKETS;
    if (n < sizeof h) return fail("file too small");
    std::memcpy(&h, d, sizeof h);
    if (std::memcmp(h.magic, "OMNN", 4) || h.version != 1) return fail("not an OmniScient network");
    if (h.inputBuckets != KING_BUCKETS || h.hidden != HIDDEN || h.outputBuckets != OUTPUT_BUCKETS || h.qa != QA || h.qb != QB)
        return fail("architecture mismatch: file is (768x" + std::to_string(h.inputBuckets) + "->" + std::to_string(h.hidden) + ")x2->1x" +
                    std::to_string(h.outputBuckets) + ", rebuild with matching HIDDEN/KING_BUCKETS");
    if (n != want) return fail("unexpected file size");
    d += sizeof h;
    auto rd = [&](void* p, size_t k) { std::memcpy(p, d, k); d += k; };
    rd(Net.ftW, sizeof(i16) * INPUTS * HIDDEN);
    rd(Net.ftB, sizeof(i16) * HIDDEN);
    rd(Net.outW, sizeof(i16) * OUTPUT_BUCKETS * 2 * HIDDEN);
    rd(Net.outB, 4 * OUTPUT_BUCKETS);
    return Loaded = true;
}

bool load_embedded() {
#ifdef OMNI_EVALFILE
    std::string e;
    if (parse(omni_net_begin, size_t(omni_net_end - omni_net_begin), &e)) return true;
    std::fprintf(stderr, "embedded network rejected: %s\n", e.c_str());
#endif
    return false;
}
bool load_file(const std::string& path, std::string* err) {
    std::unique_ptr<FILE, int (*)(FILE*)> f(std::fopen(path.c_str(), "rb"), &std::fclose);
    if (!f) { if (err) *err = "cannot open file"; return false; }
    std::vector<unsigned char> b(64 << 20);
    b.resize(std::fread(b.data(), 1, b.size(), f.get()));
    return parse(b.data(), b.size(), err);
}

const char* simd_name() {
#if defined(__AVX512VNNI__) && defined(__AVX512BW__)
    return "AVX-512 VNNI";
#elif defined(__AVX512BW__)
    return "AVX-512";
#elif defined(__AVX2__)
    return "AVX2";
#elif defined(__SSE4_1__)
    return "SSE4.1";
#else
    return "scalar";
#endif
}

// Column combination kernels. Written as plain loops on aligned, non-aliasing data so that the
// compiler emits full-width vector code for every target.
static inline void add1sub1(i16* __restrict o, const i16* __restrict in, const i16* __restrict a, const i16* __restrict s) {
    o = (i16*)__builtin_assume_aligned(o, 64); in = (const i16*)__builtin_assume_aligned(in, 64);
    a = (const i16*)__builtin_assume_aligned(a, 64); s = (const i16*)__builtin_assume_aligned(s, 64);
    for (int i = 0; i < HIDDEN; i++) o[i] = i16(in[i] + a[i] - s[i]);
}
static inline void add1sub2(i16* __restrict o, const i16* __restrict in, const i16* __restrict a, const i16* __restrict s, const i16* __restrict t) {
    o = (i16*)__builtin_assume_aligned(o, 64); in = (const i16*)__builtin_assume_aligned(in, 64);
    a = (const i16*)__builtin_assume_aligned(a, 64); s = (const i16*)__builtin_assume_aligned(s, 64);
    t = (const i16*)__builtin_assume_aligned(t, 64);
    for (int i = 0; i < HIDDEN; i++) o[i] = i16(in[i] + a[i] - s[i] - t[i]);
}
static inline void add2sub2(i16* __restrict o, const i16* __restrict in, const i16* __restrict a, const i16* __restrict b,
                            const i16* __restrict s, const i16* __restrict t) {
    o = (i16*)__builtin_assume_aligned(o, 64); in = (const i16*)__builtin_assume_aligned(in, 64);
    a = (const i16*)__builtin_assume_aligned(a, 64); b = (const i16*)__builtin_assume_aligned(b, 64);
    s = (const i16*)__builtin_assume_aligned(s, 64); t = (const i16*)__builtin_assume_aligned(t, 64);
    for (int i = 0; i < HIDDEN; i++) o[i] = i16(in[i] + a[i] + b[i] - s[i] - t[i]);
}
static inline void inplace(i16* __restrict o, const i16* __restrict w, bool add) {
    o = (i16*)__builtin_assume_aligned(o, 64); w = (const i16*)__builtin_assume_aligned(w, 64);
    if (add) for (int i = 0; i < HIDDEN; i++) o[i] = i16(o[i] + w[i]);
    else for (int i = 0; i < HIDDEN; i++) o[i] = i16(o[i] - w[i]);
}

// Sum of clamp(x,0,QA)^2 * w. |w| <= 127 guarantees that clamp(x)*w fits in int16.
static inline i32 screlu_dot(const i16* x, const i16* w) {
#if defined(__AVX512BW__)
    const __m512i lo = _mm512_setzero_si512(), hi = _mm512_set1_epi16(QA);
    __m512i sum = lo;
    for (int i = 0; i < HIDDEN; i += 32) {
        __m512i v = _mm512_min_epi16(_mm512_max_epi16(_mm512_load_si512(x + i), lo), hi);
        __m512i p = _mm512_mullo_epi16(v, _mm512_load_si512(w + i));
#if defined(__AVX512VNNI__)
        sum = _mm512_dpwssd_epi32(sum, p, v);
#else
        sum = _mm512_add_epi32(sum, _mm512_madd_epi16(p, v));
#endif
    }
    return _mm512_reduce_add_epi32(sum);
#elif defined(__AVX2__)
    const __m256i lo = _mm256_setzero_si256(), hi = _mm256_set1_epi16(QA);
    __m256i sum = lo;
    for (int i = 0; i < HIDDEN; i += 16) {
        __m256i v = _mm256_min_epi16(_mm256_max_epi16(_mm256_load_si256((const __m256i*)(x + i)), lo), hi);
        __m256i p = _mm256_mullo_epi16(v, _mm256_load_si256((const __m256i*)(w + i)));
        sum = _mm256_add_epi32(sum, _mm256_madd_epi16(p, v));
    }
    __m128i s = _mm_add_epi32(_mm256_castsi256_si128(sum), _mm256_extracti128_si256(sum, 1));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1));
    return _mm_cvtsi128_si32(s);
#elif defined(__SSE4_1__)
    const __m128i lo = _mm_setzero_si128(), hi = _mm_set1_epi16(QA);
    __m128i s = lo;
    for (int i = 0; i < HIDDEN; i += 8) {
        __m128i v = _mm_min_epi16(_mm_max_epi16(_mm_load_si128((const __m128i*)(x + i)), lo), hi);
        __m128i p = _mm_mullo_epi16(v, _mm_load_si128((const __m128i*)(w + i)));
        s = _mm_add_epi32(s, _mm_madd_epi16(p, v));
    }
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1));
    return _mm_cvtsi128_si32(s);
#else
    i32 s = 0;
    for (int i = 0; i < HIDDEN; i++) {
        i32 v = x[i] < 0 ? 0 : x[i] > QA ? QA : x[i];
        s += v * v * w[i];
    }
    return s;
#endif
}

// Two king squares share accumulator inputs iff mirroring and bucket agree.
static inline int king_context(int persp, Square k) {
    Square r = relative(persp, k);
    return king_bucket(r) * 2 + (file_of(r) > 3);
}

void Accumulators::reset(const Position& pos) {
    top = 0;
    for (auto& a : cache) for (auto& b : a) for (Cache& c : b) {
        std::memcpy(c.v, Net.ftB, sizeof c.v);
        std::memset(c.color, 0, sizeof c.color);
        std::memset(c.type, 0, sizeof c.type);
    }
    Entry& e = stack[0];
    e.ready[0] = e.ready[1] = false;
    e.ksq[0] = u8(pos.king_sq(0));
    e.ksq[1] = u8(pos.king_sq(1));
    for (int c = 0; c < 2; c++) refresh(c, pos, e);
}

void Accumulators::push(const Position& after, const DirtyPieces& dp) {
    Entry& e = stack[++top];
    e.dirty = dp;
    e.ready[0] = e.ready[1] = false;
    e.ksq[0] = u8(after.king_sq(0));
    e.ksq[1] = u8(after.king_sq(1));
}
void Accumulators::push_null() {
    Entry& e = stack[top + 1];
    e.dirty.nAdd = e.dirty.nSub = 0;
    e.ready[0] = e.ready[1] = false;
    e.ksq[0] = stack[top].ksq[0];
    e.ksq[1] = stack[top].ksq[1];
    top++;
}

void Accumulators::refresh(int persp, const Position& pos, Entry& e) {
    const Square k = e.ksq[persp];
    const int ctx = king_context(persp, k);
    Cache& c = cache[persp][ctx & 1][ctx >> 1];
    for (int col = 0; col < 2; col++)
        for (int pt = 0; pt < 6; pt++) {
            const Bitboard now = pos.pieces(col, pt), was = c.color[col] & c.type[pt];
            for (Bitboard b = now & ~was; b;) inplace(c.v, Net.ftW[feature(persp, k, make_piece(col, pt), pop_lsb(b))], true);
            for (Bitboard b = was & ~now; b;) inplace(c.v, Net.ftW[feature(persp, k, make_piece(col, pt), pop_lsb(b))], false);
        }
    std::memcpy(c.color, pos.byColor, sizeof c.color);
    std::memcpy(c.type, pos.byType, sizeof c.type);
    std::memcpy(e.v[persp], c.v, sizeof c.v);
    e.ready[persp] = true;
}

void Accumulators::materialize(int persp, const Position& pos) {
    if (stack[top].ready[persp]) return;
    const int ctx = king_context(persp, stack[top].ksq[persp]);
    int i = top;
    while (!stack[i].ready[persp]) {
        if (i == 0 || king_context(persp, stack[i - 1].ksq[persp]) != ctx) return refresh(persp, pos, stack[top]);
        i--;
    }
    for (; i < top; i++) {
        const Entry& p = stack[i];
        Entry& e = stack[i + 1];
        const Square k = e.ksq[persp];
        const DirtyPieces& d = e.dirty;
        auto col = [&](const DirtyPieces::Item& x) { return Net.ftW[feature(persp, k, x.pc, x.sq)]; };
        if (d.nAdd == 0) std::memcpy(e.v[persp], p.v[persp], sizeof e.v[persp]);
        else if (d.nAdd == 2) add2sub2(e.v[persp], p.v[persp], col(d.add[0]), col(d.add[1]), col(d.sub[0]), col(d.sub[1]));
        else if (d.nSub == 2) add1sub2(e.v[persp], p.v[persp], col(d.add[0]), col(d.sub[0]), col(d.sub[1]));
        else add1sub1(e.v[persp], p.v[persp], col(d.add[0]), col(d.sub[0]));
        e.ready[persp] = true;
    }
}

int Accumulators::evaluate(const Position& pos) {
    materialize(0, pos);
    materialize(1, pos);
    const Entry& e = stack[top];
    const int us = pos.stm, ob = output_bucket(popcount(pos.occ()));
    const i64 raw = i64(screlu_dot(e.v[us], Net.outW[ob])) + screlu_dot(e.v[us ^ 1], Net.outW[ob] + HIDDEN);
    return int((raw / QA + Net.outB[ob]) * SCALE / (QA * QB));
}

}  // namespace omni::nnue
