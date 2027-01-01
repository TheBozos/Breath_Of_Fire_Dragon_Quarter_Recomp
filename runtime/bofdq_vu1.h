// Breath of Fire: Dragon Quarter's VU1: its microprograms translated to C++ (tools/bofdq_vu1_gen.py, from
// Onimusha_Recomp's oni_vu1_gen.py) and what runs them natively (runtime/bofdq_vu1.cpp): VIF1's commands in the chains
// the game sends (its unpacks into VU1's data memory, MPG uploads, MSCAL / MSCNT), the programs, and the GIF packets
// they kick handed to the GS reader (runtime/bofdq_gs.cpp) as PATH1.
#pragma once
#include "bozo/context.h"
#include "bozo/ops_vu0.h"
#include "bozo/state.h"

#include <emmintrin.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bofdq::vu1
{
    using bozo::vu0::Vec;

    // What a translated program sees besides its registers: VU1's data memory (16 KB), VIF1's TOP / ITOP, and where
    // its XGKICKs go.
    struct Vu1Io
    {
        uint8_t *mem = nullptr;
        uint32_t top = 0, itop = 0;
        void (*kick)(Vu1Io &, uint32_t qword) = nullptr;
        uint64_t cycles = 0;
        uint32_t fault = ~0u; // a pc the translation does not have
    };

    // A register of a running program, a host vector: a program keeps VU1's registers in locals (read from the context
    // at its start, written back at its end), which the compiler can hold in the host's registers. In the context they
    // were loaded and stored at every pair: any write to VU1's memory might have changed them.
    struct Reg
    {
        __m128 m;
        operator Vec() const
        {
            Vec v;
            _mm_storeu_ps(reinterpret_cast<float *>(v.u), m);
            return v;
        }
    };
    inline Reg reg(const Vec &v) { return {_mm_loadu_ps(reinterpret_cast<const float *>(v.u))}; }
    inline void store(Vec &d, Reg r) { _mm_storeu_ps(reinterpret_cast<float *>(d.u), r.m); }
    inline uint32_t field(Reg r, int k) // (k a constant)
    {
        const __m128i x = _mm_castps_si128(r.m);
        return static_cast<uint32_t>(_mm_cvtsi128_si32(k == 0 ? x : k == 1 ? _mm_shuffle_epi32(x, 0x55) : k == 2 ? _mm_shuffle_epi32(x, 0xAA) : _mm_shuffle_epi32(x, 0xFF)));
    }
    inline __m128 fastLanes(uint32_t dest)
    {
        return _mm_castsi128_ps(_mm_set_epi32(dest & 1 ? -1 : 0, dest & 2 ? -1 : 0, dest & 4 ? -1 : 0, dest & 8 ? -1 : 0));
    }
    inline __m128 fastMerge(__m128 old, __m128 r, uint32_t dest)
    {
        if (dest == 15)
            return r;
        const __m128 on = fastLanes(dest);
        return _mm_or_ps(_mm_and_ps(on, r), _mm_andnot_ps(on, old));
    }
    inline void fastStore(Reg &d, __m128 r, uint32_t dest) { d.m = fastMerge(d.m, r, dest); }

    inline uint8_t *quad(uint8_t *mem, uint32_t index) { return mem + ((index & 0x3FFu) << 4); }
    inline void vu1Lq(uint8_t *mem, Reg &d, uint32_t index, uint32_t dest)
    {
        fastStore(d, _mm_loadu_ps(reinterpret_cast<const float *>(quad(mem, index))), dest);
    }
    inline void vu1Sq(uint8_t *mem, Reg v, uint32_t index, uint32_t dest)
    {
        float *to = reinterpret_cast<float *>(quad(mem, index));
        _mm_storeu_ps(to, dest == 15 ? v.m : fastMerge(_mm_loadu_ps(to), v.m, dest));
    }
    inline uint32_t vu1Ilw(const uint8_t *mem, uint32_t index, uint32_t dest)
    {
        const uint8_t *s = mem + ((index & 0x3FFu) << 4);
        for (int k = 0; k < 4; ++k)
            if (bozo::vu0::fieldOn(dest, k))
            {
                uint32_t w;
                std::memcpy(&w, s + 4 * k, 4);
                return w & 0xFFFFu;
            }
        return 0;
    }
    inline void vu1Isw(uint8_t *mem, uint32_t value, uint32_t index, uint32_t dest)
    {
        uint8_t *d = quad(mem, index);
        const uint32_t w = value & 0xFFFFu;
        for (int k = 0; k < 4; ++k)
            if (bozo::vu0::fieldOn(dest, k))
                std::memcpy(d + 4 * k, &w, 4);
    }

    // The flag-free arithmetic for programs that never read the MAC flags (Onimusha_Recomp's oni_vu1.h): four fields at
    // once in the host's floats, the result held to the PS2's range (no infinity, no NaN: the largest magnitude).
    inline __m128 fastRange(__m128 r)
    {
        const __m128 most = _mm_castsi128_ps(_mm_set1_epi32(0x7F7FFFFF));
        r = _mm_min_ps(r, most); // a NaN becomes the largest value (min returns its second operand)
        return _mm_max_ps(r, _mm_xor_ps(most, _mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(0x80000000u)))));
    }
    inline Reg fastBroadcast(uint32_t bits) { return {_mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(bits)))}; } // (Q, I)
    inline Reg fastBc(Reg t, int k) // one field in all four (k a constant)
    {
        return {k == 0 ? _mm_shuffle_ps(t.m, t.m, 0x00) : k == 1 ? _mm_shuffle_ps(t.m, t.m, 0x55) : k == 2 ? _mm_shuffle_ps(t.m, t.m, 0xAA) : _mm_shuffle_ps(t.m, t.m, 0xFF)};
    }
    inline void fast_add(Reg &d, Reg s, Reg t, uint32_t dest) { fastStore(d, fastRange(_mm_add_ps(s.m, t.m)), dest); }
    inline void fast_sub(Reg &d, Reg s, Reg t, uint32_t dest) { fastStore(d, fastRange(_mm_sub_ps(s.m, t.m)), dest); }
    inline void fast_mul(Reg &d, Reg s, Reg t, uint32_t dest) { fastStore(d, fastRange(_mm_mul_ps(s.m, t.m)), dest); }
    inline void fast_madd(Reg &d, Reg a, Reg s, Reg t, uint32_t dest)
    {
        fastStore(d, fastRange(_mm_add_ps(a.m, fastRange(_mm_mul_ps(s.m, t.m)))), dest);
    }
    inline void fast_msub(Reg &d, Reg a, Reg s, Reg t, uint32_t dest)
    {
        fastStore(d, fastRange(_mm_sub_ps(a.m, fastRange(_mm_mul_ps(s.m, t.m)))), dest);
    }

    // The same results as BozoEngine's field-by-field operations (ops_vu0.h), four fields at once. MAX, MINI and CLIP
    // compare by ps2f::orderKey: the bits in sign and magnitude, zeros and denormals equal to 0.
    inline __m128i fastKey(__m128 v)
    {
        const __m128i x = _mm_castps_si128(v), magnitude = _mm_and_si128(x, _mm_set1_epi32(0x7FFFFFFF));
        const __m128i zero = _mm_cmplt_epi32(magnitude, _mm_set1_epi32(0x00800000)), sign = _mm_srai_epi32(x, 31);
        return _mm_andnot_si128(zero, _mm_sub_epi32(_mm_xor_si128(magnitude, sign), sign));
    }
    inline __m128 fastSelect(__m128i on, __m128 a, __m128 b)
    {
        const __m128 m = _mm_castsi128_ps(on);
        return _mm_or_ps(_mm_and_ps(m, a), _mm_andnot_ps(m, b));
    }
    inline void fast_max(Reg &d, Reg s, Reg t, uint32_t dest)
    {
        fastStore(d, fastSelect(_mm_cmplt_epi32(fastKey(s.m), fastKey(t.m)), t.m, s.m), dest);
    }
    inline void fast_mini(Reg &d, Reg s, Reg t, uint32_t dest)
    {
        fastStore(d, fastSelect(_mm_cmpgt_epi32(fastKey(s.m), fastKey(t.m)), t.m, s.m), dest);
    }
    inline void fast_move(Reg &d, Reg s, uint32_t dest) { fastStore(d, s.m, dest); }
    // CLIP's six judgements of s.xyz against |w| (+x -x +y -y +z -z from bit 0).
    inline uint32_t fastClip(Reg s, uint32_t w)
    {
        static constexpr uint8_t kSpread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
        const __m128i v = fastKey(s.m), limit = fastKey(fastBroadcast(w & 0x7FFFFFFFu).m);
        const int over = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(v, limit)));
        const int under = _mm_movemask_ps(_mm_castsi128_ps(_mm_cmplt_epi32(v, _mm_sub_epi32(_mm_setzero_si128(), limit))));
        return kSpread[over & 7] | static_cast<uint32_t>(kSpread[under & 7]) << 1;
    }
    // DIV: the host's where the operands and the result are normal (rounded to nearest, as ps2f::div), its own elsewhere.
    BOZO_INLINE uint32_t fast_div(R5900Context *ctx, uint32_t a, uint32_t b)
    {
        if (bozo::ps2f::normal(a) && bozo::ps2f::normal(b))
        {
            const uint32_t r = bozo::ps2f::hostBits(bozo::ps2f::hostFloat(a) / bozo::ps2f::hostFloat(b));
            if (((r >> 23) & 0xFFu) - 2u < 253u)
            {
                bozo::vu0::divFlags(ctx, 0);
                return r;
            }
        }
        return bozo::vu0::div(ctx, a, b);
    }
    // An operation whose MAC flags are read (ops_vu0.h's simd::fmac on a program's registers): false (nothing done) when
    // an enabled field is not among the cases it takes, BozoEngine's own does it then.
    template <bozo::vu0::simd::Op op> BOZO_INLINE bool flagged(R5900Context *ctx, Reg &d, Reg acc, Reg s, Reg t, uint32_t dest)
    {
        namespace simd = bozo::vu0::simd;
        const __m128i S = _mm_castps_si128(s.m), T = _mm_castps_si128(t.m), on = _mm_castps_si128(fastLanes(dest));
        __m128i bad = _mm_setzero_si128(), R;
        if constexpr (op == simd::Op::Add)
            R = simd::add(S, T, bad);
        else if constexpr (op == simd::Op::Sub)
            R = simd::add(S, _mm_xor_si128(T, simd::signBits()), bad);
        else if constexpr (op == simd::Op::Mul)
            R = simd::mul(S, T, bad);
        else
        {
            const __m128i P = simd::mul(S, T, bad);
            R = simd::add(_mm_castps_si128(acc.m), op == simd::Op::Madd ? P : _mm_xor_si128(P, simd::signBits()), bad);
        }
        if (_mm_movemask_epi8(_mm_and_si128(bad, on)) != 0)
            return false;
        d.m = fastMerge(d.m, _mm_castsi128_ps(R), dest);
        static constexpr uint8_t kReverse[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
        const __m128i r = _mm_and_si128(on, R);
        const __m128i zero = _mm_and_si128(on, _mm_cmpeq_epi32(_mm_andnot_si128(simd::signBits(), r), _mm_setzero_si128()));
        ctx->vu0_mac = kReverse[_mm_movemask_ps(_mm_castsi128_ps(zero))] | static_cast<uint32_t>(kReverse[_mm_movemask_ps(_mm_castsi128_ps(r))]) << 4;
        return true;
    }
    // BozoEngine's own operations, flags and all, on a program's registers.
    template <class F> inline void exactly(Reg &d, F f)
    {
        Vec v = d;
        f(v);
        d = reg(v);
    }
    inline void add(R5900Context *ctx, Reg &d, Reg s, Reg t, uint32_t dest) { if (!flagged<bozo::vu0::simd::Op::Add>(ctx, d, s, s, t, dest)) exactly(d, [&](Vec &v) { bozo::vu0::add(ctx, v, s, t, dest); }); }
    inline void sub(R5900Context *ctx, Reg &d, Reg s, Reg t, uint32_t dest) { if (!flagged<bozo::vu0::simd::Op::Sub>(ctx, d, s, s, t, dest)) exactly(d, [&](Vec &v) { bozo::vu0::sub(ctx, v, s, t, dest); }); }
    inline void mul(R5900Context *ctx, Reg &d, Reg s, Reg t, uint32_t dest) { if (!flagged<bozo::vu0::simd::Op::Mul>(ctx, d, s, s, t, dest)) exactly(d, [&](Vec &v) { bozo::vu0::mul(ctx, v, s, t, dest); }); }
    inline void madd(R5900Context *ctx, Reg &d, Reg a, Reg s, Reg t, uint32_t dest) { if (!flagged<bozo::vu0::simd::Op::Madd>(ctx, d, a, s, t, dest)) exactly(d, [&](Vec &v) { bozo::vu0::madd(ctx, v, a, s, t, dest); }); }
    inline void msub(R5900Context *ctx, Reg &d, Reg a, Reg s, Reg t, uint32_t dest) { if (!flagged<bozo::vu0::simd::Op::Msub>(ctx, d, a, s, t, dest)) exactly(d, [&](Vec &v) { bozo::vu0::msub(ctx, v, a, s, t, dest); }); }
    inline void mr32(Reg &d, Reg s, uint32_t dest) { fastStore(d, _mm_shuffle_ps(s.m, s.m, _MM_SHUFFLE(0, 3, 2, 1)), dest); }
    inline void abs(Reg &d, Reg s, uint32_t dest) { fastStore(d, _mm_and_ps(s.m, _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))), dest); }
    inline void itof(Reg &d, Reg s, uint32_t dest, int frac) { exactly(d, [&](Vec &v) { bozo::vu0::itof(v, s, dest, frac); }); }
    inline void ftoi(Reg &d, Reg s, uint32_t dest, int frac) { exactly(d, [&](Vec &v) { bozo::vu0::ftoi(v, s, dest, frac); }); }
    // OPMULA / OPMSUB: MULA / MSUB of the rotated fields (s.yzx, t.zxy).
    inline Reg fastYzx(Reg v) { return {_mm_shuffle_ps(v.m, v.m, _MM_SHUFFLE(3, 0, 2, 1))}; }
    inline Reg fastZxy(Reg v) { return {_mm_shuffle_ps(v.m, v.m, _MM_SHUFFLE(3, 1, 0, 2))}; }
    inline void fast_opmula(R5900Context *ctx, Reg &acc, Reg s, Reg t) { mul(ctx, acc, fastYzx(s), fastZxy(t), 14); }
    inline void fast_opmsub(R5900Context *ctx, Reg &d, Reg acc, Reg s, Reg t) { msub(ctx, d, acc, fastYzx(s), fastZxy(t), 14); }
    inline void fast_opmula(Reg &acc, Reg s, Reg t) { fast_mul(acc, fastYzx(s), fastZxy(t), 14); }
    inline void fast_opmsub(Reg &d, Reg acc, Reg s, Reg t) { fast_msub(d, acc, fastYzx(s), fastZxy(t), 14); }

    // ITOF / FTOI in the host's arithmetic for the fast path: fixed point with `frac` fraction bits to float; float to
    // fixed point, truncated toward zero and held to the int32 range as the PS2's FTOI saturates.
    inline void fast_itof(Reg &d, Reg s, uint32_t dest, int frac)
    {
        const __m128 f = _mm_mul_ps(_mm_cvtepi32_ps(_mm_castps_si128(s.m)),
                                    _mm_set1_ps(1.0f / static_cast<float>(1u << frac)));
        fastStore(d, f, dest);
    }
    inline void fast_ftoi(Reg &d, Reg s, uint32_t dest, int frac)
    {
        const __m128 f = _mm_mul_ps(s.m, _mm_set1_ps(static_cast<float>(1u << frac)));
        __m128i i = _mm_cvttps_epi32(f); // 0x80000000 for anything out of range
        const __m128i over = _mm_cmpgt_epi32(_mm_castps_si128(f), _mm_set1_epi32(0x4EFFFFFF)); // (2^31 up, exponent 255's bits too)
        i = _mm_or_si128(_mm_andnot_si128(over, i), _mm_and_si128(over, _mm_set1_epi32(0x7FFFFFFF)));
        fastStore(d, _mm_castsi128_ps(i), dest);
    }

    // The EFU (P's results), in the host's floats held to the PS2's range.
    inline float efuF(uint32_t bits)
    {
        float f;
        std::memcpy(&f, &bits, 4);
        return std::isfinite(f) ? f : (std::signbit(f) ? -3.4028235e38f : 3.4028235e38f);
    }
    inline uint32_t efuBits(float f)
    {
        if (!std::isfinite(f))
            f = std::signbit(f) ? -3.4028235e38f : 3.4028235e38f;
        uint32_t b;
        std::memcpy(&b, &f, 4);
        return b;
    }
    inline float efuSq3(const Vec &v) { const float x = efuF(v.u[0]), y = efuF(v.u[1]), z = efuF(v.u[2]); return x * x + y * y + z * z; }
    inline uint32_t efuSadd(const Vec &v) { return efuBits(efuSq3(v)); }
    inline uint32_t efuRsadd(const Vec &v) { return efuBits(1.0f / efuSq3(v)); }
    inline uint32_t efuLeng(const Vec &v) { return efuBits(std::sqrt(efuSq3(v))); }
    inline uint32_t efuRleng(const Vec &v) { return efuBits(1.0f / std::sqrt(efuSq3(v))); }
    inline uint32_t efuSum(const Vec &v) { return efuBits(efuF(v.u[0]) + efuF(v.u[1]) + efuF(v.u[2]) + efuF(v.u[3])); }
    inline uint32_t efuAtanXy(const Vec &v) { return efuBits(std::atan2(efuF(v.u[1]), efuF(v.u[0]))); }
    inline uint32_t efuAtanXz(const Vec &v) { return efuBits(std::atan2(efuF(v.u[2]), efuF(v.u[0]))); }
    inline uint32_t efuSqrt(uint32_t f) { return efuBits(std::sqrt(std::fabs(efuF(f)))); }
    inline uint32_t efuRsqrt(uint32_t f) { return efuBits(1.0f / std::sqrt(std::fabs(efuF(f)))); }
    inline uint32_t efuRcpr(uint32_t f) { return efuBits(1.0f / efuF(f)); }
    inline uint32_t efuSin(uint32_t f) { return efuBits(std::sin(efuF(f))); }
    inline uint32_t efuAtan(uint32_t f) { return efuBits(std::atan(efuF(f))); }
    inline uint32_t efuExp(uint32_t f) { return efuBits(std::exp(-efuF(f))); }

    // One translated image: its pair count and words' hash (how the micro memory is recognised), its function (runs
    // from pc to the pair after the next E bit; returns where an MSCNT goes on).
    struct Program
    {
        uint32_t pairs;
        uint64_t hash;
        const char *name;
        uint32_t (*run)(R5900Context *, Vu1Io &, uint32_t pc);
    };
    extern const Program kPrograms[];
    extern const size_t kProgramCount;

    // Where VU1's XGKICK packets go (runtime/bofdq_gs.cpp): the next qwords of PATH1's GIF stream.
    using GifSink = void (*)(const uint8_t *data, size_t qwords);
    void setGifSink(GifSink sink);

    // VIF1's command at w[i] (a code, then its data): run, the index past it returned. DIRECT / DIRECTHL are not
    // handled here (the caller's).
    size_t command(const uint32_t *w, size_t i, size_t size);
    // The frame's counts (programs run, unknown programs, kicks), reset by the call.
    void frameStats(uint64_t &calls, uint64_t &kicks, uint64_t &unknown);
    // VU1's and VIF1's state in save states.
    void state(bozo::state::Archive &a);
} // namespace bofdq::vu1
