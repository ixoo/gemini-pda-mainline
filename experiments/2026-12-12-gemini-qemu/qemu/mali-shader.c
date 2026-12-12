/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Mali-T880 shader cores: an interpreter for Midgard code.
 *
 * The encodings are those Mesa's Midgard compiler and disassembler document. A shader is
 * decoded once and then runs on 64 threads together. Threads that branch apart wait for
 * each other: the ones with the lowest program counter run first. Arithmetic is the host's
 * single precision, rounded to half where the code asks for it, so results can differ from
 * the hardware in the last bit. An instruction that is not here ends the job with a fault.
 */
#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/host-utils.h"
#include <math.h>
#include "qemu/memalign.h"
#include "mali.h"

#define N               MALI_LANES
#define EACH            for (int i = 0; i < N; i++)
#define MAX_QUADWORDS   16384

typedef struct Op Op;

/* One component of a source, as the operation wants it: 32 bits wide. */
typedef struct Operand {
    const MaliVec *constant;
    uint8_t reg, comp;              /* comp counts in units of the source's size */
    uint8_t load;
    bool abs, neg;
} Operand;

enum { L_32, L_F16, L_S16, L_U16, L_S8, L_U8, L_REP16, L_SHL16, L_REP8, L_SHL8,
       L_S32_64, L_U32_64, L_64 };

typedef void AluFn(MaliVec *restrict d, const MaliVec *a, const MaliVec *b, const MaliVec *c);

struct Op {
    void (*run)(MaliExec *e, const Op *op);
    union {
        struct {
            AluFn *fn;
            uint8_t code, size, shrink, outmod, reduce, count;
            uint8_t reg;
            bool float_out, dst_float16;
            struct {
                uint8_t comp, shift;        /* of the destination, in words and bits */
            } dst[16];
            Operand *src;                   /* [count][3], or [1][reduce * 2] */
        } alu;
        struct {
            uint8_t code, reg, mask, swizzle, arg_comp, arg_reg, index_format, index_comp,
                    index_reg, index_shift;
            bool toggle;
            int32_t offset;
        } ls;
        struct {
            uint8_t op, mode, in, out, in_swizzle, mask, swizzle, outmod, lod, offset_reg;
            bool in_full, in_upper, out_full, out_upper, lod_reg, has_offset;
            int8_t offset[3];
            float bias;
            uint16_t texture, sampler;
            bool texture_reg, sampler_reg;
        } tex;
        struct {
            uint8_t kind, cond;
            bool names_target;              /* a write-out whose bundle sets r1.z */
            int target;                     /* bundle, or END */
        } br;
    };
};

#define END     INT_MAX

typedef struct Bundle {
    uint32_t at;                    /* quadword */
    int next;
    unsigned count;
    bool branches;
    Op *op;
} Bundle;

struct MaliShader {
    GArray *bundles;
    GPtrArray *memory;
};

static void *keep(MaliShader *s, size_t size)
{
    void *p = qemu_memalign(64, size);

    memset(p, 0, size);
    g_ptr_array_add(s->memory, p);
    return p;
}

/* The lanes that execute now. */
static void set_mask(MaliExec *e, uint64_t mask)
{
    if (e->mask != mask) {
        e->mask = mask;
        EACH { e->lanes.u[i] = -(uint32_t)(mask >> i & 1); }
    }
}

static void store(MaliExec *e, unsigned reg, unsigned comp, const MaliVec *v)
{
    MaliVec *d = &e->r[reg == 28 || reg == 29 ? reg + 4 : reg][comp];

    if (e->mask == e->all) {
        *d = *v;
    } else {
        EACH { d->u[i] = (v->u[i] & e->lanes.u[i]) | (d->u[i] & ~e->lanes.u[i]); }
    }
}

/* Arithmetic. Everything narrower than 64 bits is computed in 32. */

#define F1(name, expr) static void name(MaliVec *restrict d, const MaliVec *a, \
        const MaliVec *b, const MaliVec *c) \
    { EACH { float x = a->f[i]; d->f[i] = expr; } }
#define F2(name, expr) static void name(MaliVec *restrict d, const MaliVec *a, \
        const MaliVec *b, const MaliVec *c) \
    { EACH { float x = a->f[i], y = b->f[i]; d->f[i] = expr; } }
#define FC(name, expr) static void name(MaliVec *restrict d, const MaliVec *a, \
        const MaliVec *b, const MaliVec *c) \
    { EACH { float x = a->f[i], y = b->f[i]; d->i[i] = -(expr); } }
#define FI(name, expr) static void name(MaliVec *restrict d, const MaliVec *a, \
        const MaliVec *b, const MaliVec *c) \
    { EACH { float x = a->f[i]; d->u[i] = expr; } }
#define U2(name, expr) static void name(MaliVec *restrict d, const MaliVec *a, \
        const MaliVec *b, const MaliVec *c) \
    { EACH { uint32_t x = a->u[i], y = b->u[i]; d->u[i] = expr; } }
#define S2(name, expr) static void name(MaliVec *restrict d, const MaliVec *a, \
        const MaliVec *b, const MaliVec *c) \
    { EACH { int32_t x = a->i[i], y = b->i[i]; d->u[i] = expr; } }

F2(fn_fadd, x + y)
F2(fn_fmul, x * y)
F2(fn_fmin, fminf(x, y))
F2(fn_fmax, fmaxf(x, y))
F2(fn_fabsmin, fminf(fabsf(x), fabsf(y)))
F2(fn_fabsmax, fmaxf(fabsf(x), fabsf(y)))
static void fn_fmov(MaliVec *restrict d, const MaliVec *a, const MaliVec *b, const MaliVec *c)
{
    *d = *b;
}
F1(fn_froundeven, rintf(x))
F1(fn_froundaway, roundf(x))
F1(fn_ftrunc, truncf(x))
F1(fn_ffloor, floorf(x))
F1(fn_fceil, ceilf(x))
F1(fn_frcp, 1.0f / x)
F1(fn_frsqrt, 1.0f / sqrtf(x))
F1(fn_fsqrt, sqrtf(x))
F1(fn_fexp2, exp2f(x))
F1(fn_flog2, log2f(x))
F1(fn_fsinpi, sinf(x * (float)M_PI))
F1(fn_fcospi, cosf(x * (float)M_PI))
FC(fn_feq, x == y)
FC(fn_fne, x != y)
FC(fn_flt, x < y)
FC(fn_fle, x <= y)
#define TO_S(x) (int32_t)fminf(fmaxf(x, -2147483648.0f), 2147483520.0f)
#define TO_U(x) (uint32_t)fminf(fmaxf(x, 0.0f), 4294967040.0f)
FI(fn_f2i_rte, TO_S(rintf(x)))
FI(fn_f2i_rtz, TO_S(x))
FI(fn_f2i_rtn, TO_S(floorf(x)))
FI(fn_f2i_rtp, TO_S(ceilf(x)))
FI(fn_f2u_rte, TO_U(rintf(x)))
FI(fn_f2u_rtz, TO_U(x))
FI(fn_f2u_rtn, TO_U(floorf(x)))
FI(fn_f2u_rtp, TO_U(ceilf(x)))
U2(fn_iadd, x + y)
U2(fn_ishladd, (x << 1) + y)
U2(fn_isub, x - y)
U2(fn_ishlsub, (x << 1) - y)
U2(fn_uaddsat, x + y < x ? ~0u : x + y)
U2(fn_usubsat, x > y ? x - y : 0)
S2(fn_iaddsat, MIN(MAX((int64_t)x + y, INT32_MIN), INT32_MAX))
S2(fn_isubsat, MIN(MAX((int64_t)x - y, INT32_MIN), INT32_MAX))
U2(fn_imul, x * y)
S2(fn_imin, MIN(x, y))
S2(fn_imax, MAX(x, y))
U2(fn_umin, MIN(x, y))
U2(fn_umax, MAX(x, y))
S2(fn_iavg, ((int64_t)x + y) >> 1)
U2(fn_uavg, ((uint64_t)x + y) >> 1)
S2(fn_iravg, ((int64_t)x + y + 1) >> 1)
U2(fn_uravg, ((uint64_t)x + y + 1) >> 1)
S2(fn_iasr, x >> (y & 31))
U2(fn_ilsr, x >> (y & 31))
U2(fn_ishl, x << (y & 31))
U2(fn_iand, x & y)
U2(fn_ior, x | y)
U2(fn_inand, ~(x & y))
U2(fn_inor, ~(x | y))
U2(fn_iandnot, x & ~y)
U2(fn_iornot, x | ~y)
U2(fn_ixor, x ^ y)
U2(fn_inxor, ~(x ^ y))
U2(fn_iclz, ((void)y, clz32(x)))
U2(fn_ipopcnt, ((void)y, ctpop32(x)))
U2(fn_imov, ((void)x, y))
S2(fn_iabsdiff, x > y ? (uint32_t)x - y : (uint32_t)y - x)
U2(fn_uabsdiff, x > y ? x - y : y - x)
U2(fn_ieq, -(x == y))
U2(fn_ine, -(x != y))
U2(fn_ult, -(x < y))
U2(fn_ule, -(x <= y))
S2(fn_ilt, -(x < y))
S2(fn_ile, -(x <= y))

static void fn_csel(MaliVec *restrict d, const MaliVec *a, const MaliVec *b, const MaliVec *c)
{
    EACH { d->u[i] = c->u[i] ? a->u[i] : b->u[i]; }
}

static void fn_i2f(MaliVec *restrict d, const MaliVec *a, const MaliVec *b, const MaliVec *c)
{
    EACH { d->f[i] = a->i[i]; }
}

static void fn_u2f(MaliVec *restrict d, const MaliVec *a, const MaliVec *b, const MaliVec *c)
{
    EACH { d->f[i] = a->u[i]; }
}

/* How an operation takes its sources and gives its result. */
enum { FF = 1, FS = 2, SF = 4, UF = 8, SS = 16, UU = 32, MASK_OUT = 64, CSEL = 128 };

#define DOT(n)      (0x10 | (n))
#define ALL(n)      (0x20 | (n))
#define ANY(n)      (0x40 | (n))

static const struct {
    AluFn *fn;
    uint8_t kind, reduce;
} alu_ops[256] = {
    [0x10 ... 0x13] = { fn_fadd, FF }, [0x14 ... 0x17] = { fn_fmul, FF },
    [0x28 ... 0x29] = { fn_fmin, FF }, [0x2a ... 0x2b] = { fn_fabsmin, FF },
    [0x2c ... 0x2d] = { fn_fmax, FF }, [0x2e ... 0x2f] = { fn_fabsmax, FF },
    [0x30 ... 0x33] = { fn_fmov, FF }, [0x34] = { fn_froundeven, FF },
    [0x35] = { fn_ftrunc, FF }, [0x36] = { fn_ffloor, FF }, [0x37] = { fn_fceil, FF },
    [0x3c] = { fn_fmul, FF, DOT(3) }, [0x3e] = { fn_fmul, FF, DOT(4) },
    [0x40] = { fn_iadd, SS }, [0x41] = { fn_ishladd, SS }, [0x46] = { fn_isub, SS },
    [0x47] = { fn_ishlsub, SS }, [0x48] = { fn_iaddsat, SS }, [0x49] = { fn_uaddsat, UU },
    [0x4e] = { fn_isubsat, SS }, [0x4f] = { fn_usubsat, UU }, [0x58] = { fn_imul, SS },
    [0x59] = { fn_imul, SS }, [0x5a] = { fn_imul, UU },
    [0x60] = { fn_imin, SS }, [0x61] = { fn_umin, UU }, [0x62] = { fn_imax, SS },
    [0x63] = { fn_umax, UU }, [0x64] = { fn_iavg, SS }, [0x65] = { fn_uavg, UU },
    [0x66] = { fn_iravg, SS }, [0x67] = { fn_uravg, UU },
    [0x68] = { fn_iasr, SS }, [0x69] = { fn_ilsr, UU }, [0x6e] = { fn_ishl, UU },
    [0x70] = { fn_iand, UU }, [0x71] = { fn_ior, UU }, [0x72] = { fn_inand, UU },
    [0x73] = { fn_inor, UU }, [0x74] = { fn_iandnot, UU }, [0x75] = { fn_iornot, UU },
    [0x76] = { fn_ixor, UU }, [0x77] = { fn_inxor, UU }, [0x78] = { fn_iclz, UU },
    [0x7a] = { fn_ipopcnt, UU }, [0x7b] = { fn_imov, UU }, [0x7c] = { fn_iabsdiff, SS },
    [0x7d] = { fn_uabsdiff, UU },
    [0x80] = { fn_feq, FS }, [0x81] = { fn_fne, FS }, [0x82] = { fn_flt, FS },
    [0x83] = { fn_fle, FS },
    [0x88] = { fn_feq, FS, ALL(4) }, [0x89] = { fn_fne, FS, ALL(4) },
    [0x8a] = { fn_flt, FS, ALL(4) }, [0x8b] = { fn_fle, FS, ALL(4) },
    [0x90] = { fn_feq, FS, ANY(4) }, [0x91] = { fn_fne, FS, ANY(4) },
    [0x92] = { fn_flt, FS, ANY(4) }, [0x93] = { fn_fle, FS, ANY(4) },
    [0x98] = { fn_f2i_rte, FS }, [0x99] = { fn_f2i_rtz, FS }, [0x9a] = { fn_f2i_rtn, FS },
    [0x9b] = { fn_f2i_rtp, FS }, [0x9c] = { fn_f2u_rte, FS }, [0x9d] = { fn_f2u_rtz, FS },
    [0x9e] = { fn_f2u_rtn, FS }, [0x9f] = { fn_f2u_rtp, FS },
    [0xa0] = { fn_ieq, UU }, [0xa1] = { fn_ine, UU }, [0xa2] = { fn_ult, UU },
    [0xa3] = { fn_ule, UU }, [0xa4] = { fn_ilt, SS }, [0xa5] = { fn_ile, SS },
    [0xa8] = { fn_ieq, UU, ALL(4) }, [0xa9] = { fn_ine, UU, ALL(4) },
    [0xaa] = { fn_ult, UU, ALL(4) }, [0xab] = { fn_ule, UU, ALL(4) },
    [0xac] = { fn_ilt, SS, ALL(4) }, [0xad] = { fn_ile, SS, ALL(4) },
    [0xb0] = { fn_ieq, UU, ANY(4) }, [0xb1] = { fn_ine, UU, ANY(4) },
    [0xb2] = { fn_ult, UU, ANY(4) }, [0xb3] = { fn_ule, UU, ANY(4) },
    [0xb4] = { fn_ilt, SS, ANY(4) }, [0xb5] = { fn_ile, SS, ANY(4) },
    [0xb8 ... 0xbb] = { fn_i2f, SF }, [0xbc ... 0xbf] = { fn_u2f, UF },
    [0xc0] = { fn_csel, UU | CSEL }, [0xc1] = { fn_csel, UU | CSEL },
    [0xc4] = { fn_csel, FF | CSEL }, [0xc5] = { fn_csel, FF | CSEL },
    [0xc6] = { fn_froundaway, FF },
    [0xf0] = { fn_frcp, FF }, [0xf2] = { fn_frsqrt, FF }, [0xf3] = { fn_fsqrt, FF },
    [0xf4] = { fn_fexp2, FF }, [0xf5] = { fn_flog2, FF }, [0xf6] = { fn_fsinpi, FF },
    [0xf7] = { fn_fcospi, FF },
};

static const MaliVec *load(MaliExec *e, const Operand *o, MaliVec *restrict t)
{
    const MaliVec *v = e->r[o->reg];
    unsigned c = o->comp;

    if (o->constant) {
        return o->constant;
    }
    switch (o->load) {
    case L_32:
        v += c;
        if (!o->abs && !o->neg) {
            return v;
        }
        *t = *v;
        break;
    case L_F16:
        v += c / 2;
        if (c & 1) {
            EACH { t->f[i] = ((union { uint16_t u; _Float16 f; }){ v->u[i] >> 16 }).f; }
        } else {
            EACH { t->f[i] = ((union { uint16_t u; _Float16 f; }){ v->u[i] }).f; }
        }
        break;
    case L_S16:
        v += c / 2;
        c = c & 1 ? 0 : 16;
        EACH { t->i[i] = (int32_t)(v->u[i] << c) >> 16; }
        return t;
    case L_U16: case L_REP16: case L_SHL16:
        v += c / 2;
        c = c & 1 ? 16 : 0;
        EACH { t->u[i] = v->u[i] >> c & 0xffff; }
        if (o->load == L_REP16) {
            EACH { t->u[i] |= t->u[i] << 16; }
        } else if (o->load == L_SHL16) {
            EACH { t->u[i] <<= 16; }
        }
        return t;
    case L_S8:
        v += c / 4;
        c = 24 - c % 4 * 8;
        EACH { t->i[i] = (int32_t)(v->u[i] << c) >> 24; }
        return t;
    case L_U8: case L_REP8: case L_SHL8:
        v += c / 4;
        c = c % 4 * 8;
        EACH { t->u[i] = v->u[i] >> c & 0xff; }
        if (o->load == L_REP8) {
            EACH { t->u[i] |= t->u[i] << 8; }
        } else if (o->load == L_SHL8) {
            EACH { t->u[i] <<= 8; }
        }
        return t;
    }
    if (o->abs) {
        EACH { t->u[i] &= 0x7fffffff; }
    }
    if (o->neg) {
        EACH { t->u[i] ^= 0x80000000; }
    }
    return t;
}

static void clamp_float(MaliVec *v, int outmod)
{
    switch (outmod) {
    case 1: EACH { v->f[i] = fmaxf(v->f[i], 0.0f); } break;
    case 2: EACH { v->f[i] = fminf(fmaxf(v->f[i], -1.0f), 1.0f); } break;
    case 3: EACH { v->f[i] = fminf(fmaxf(v->f[i], 0.0f), 1.0f); } break;
    }
}

/* Puts a 32-bit result in its place, narrowing it if it goes into a smaller component. */
static void finish(MaliExec *e, const Op *op, int n, MaliVec *restrict v)
{
    unsigned size = op->alu.size >> op->alu.shrink;
    unsigned shift = op->alu.dst[n].shift;
    uint32_t keep_bits;
    MaliVec *d;

    if (op->alu.float_out) {
        clamp_float(v, op->alu.outmod);
        if (size == 16) {
            EACH { v->u[i] = ((union { _Float16 f; uint16_t u; }){ v->f[i] }).u; }
        }
    } else if (op->alu.shrink && size < 32) {
        int32_t top = (1 << (size - 1)) - 1;

        switch (op->alu.outmod) {
        case 0: EACH { v->i[i] = MIN(MAX(v->i[i], -top - 1), top); } break;
        case 1: EACH { v->u[i] = MIN(v->u[i], top * 2 + 1); } break;
        case 3: EACH { v->u[i] >>= size; } break;
        }
    }
    if (size == 32) {
        store(e, op->alu.reg, op->alu.dst[n].comp, v);
        return;
    }
    d = &e->r[op->alu.reg == 28 || op->alu.reg == 29 ? op->alu.reg + 4 : op->alu.reg]
             [op->alu.dst[n].comp];
    keep_bits = MAKE_64BIT_MASK(shift, size);
    EACH {
        uint32_t m = keep_bits & e->lanes.u[i];

        d->u[i] = (v->u[i] << shift & m) | (d->u[i] & ~m);
    }
}

static void run_alu(MaliExec *e, const Op *op)
{
    const Operand *src = op->alu.src;
    MaliVec out[16], ta, tb, tc;
    int count = op->alu.count;

    /* Every source is read before the first result is written. */
    for (int n = 0; n < count; n++, src += 3) {
        op->alu.fn(&out[n], load(e, &src[0], &ta), load(e, &src[1], &tb),
                   op->alu.code >= 0xc0 && op->alu.code <= 0xc5 ? load(e, &src[2], &tc) : NULL);
    }
    for (int n = 0; n < count; n++) {
        finish(e, op, n, &out[n]);
    }
}

/* One component at a time is enough, and saves the copies: csel, moves to a scalar, ... */
static void run_alu1(MaliExec *e, const Op *op)
{
    const Operand *src = op->alu.src;
    MaliVec out, ta, tb, tc;

    op->alu.fn(&out, load(e, &src[0], &ta), load(e, &src[1], &tb),
               op->alu.code >= 0xc0 && op->alu.code <= 0xc5 ? load(e, &src[2], &tc) : NULL);
    finish(e, op, 0, &out);
}

/* Dot products and all/any comparisons: one result, in every written component. */
static void run_reduce(MaliExec *e, const Op *op)
{
    const Operand *src = op->alu.src;
    MaliVec sum, v, ta, tb;
    int terms = op->alu.reduce & 0xf;

    op->alu.fn(&sum, load(e, &src[0], &ta), load(e, &src[1], &tb), NULL);
    for (int n = 1; n < terms; n++) {
        src += 3;
        op->alu.fn(&v, load(e, &src[0], &ta), load(e, &src[1], &tb), NULL);
        switch (op->alu.reduce & ~0xf) {
        case DOT(0): EACH { sum.f[i] += v.f[i]; } break;
        case ALL(0): EACH { sum.u[i] &= v.u[i]; } break;
        case ANY(0): EACH { sum.u[i] |= v.u[i]; } break;
        }
    }
    for (int n = 0; n < op->alu.count; n++) {
        v = sum;
        finish(e, op, n, &v);
    }
}

static uint64_t load64(MaliExec *e, const Operand *o, int lane)
{
    const MaliVec *v = o->constant ?: e->r[o->reg];

    if (o->constant) {
        return v[0].u[lane] | (uint64_t)v[1].u[lane] << 32;
    }
    switch (o->load) {
    case L_S32_64: return (int64_t)v[o->comp].i[lane];
    case L_U32_64: return v[o->comp].u[lane];
    }
    return v[o->comp * 2].u[lane] | (uint64_t)v[o->comp * 2 + 1].u[lane] << 32;
}

static void run_alu64(MaliExec *e, const Op *op)
{
    MaliVec out[2][2];

    for (int n = 0; n < op->alu.count; n++) {
        const Operand *src = op->alu.src + n * 3;

        EACH {
            uint64_t x = load64(e, &src[0], i), y = load64(e, &src[1], i), v = 0;

            switch (op->alu.code) {
            case 0x40: v = x + y; break;
            case 0x41: v = (x << 1) + y; break;
            case 0x46: v = x - y; break;
            case 0x47: v = (x << 1) - y; break;
            case 0x58: case 0x59: case 0x5a: case 0x5b: v = x * y; break;
            case 0x68: v = (int64_t)x >> (y & 63); break;
            case 0x69: v = x >> (y & 63); break;
            case 0x6e: v = x << (y & 63); break;
            case 0x70: v = x & y; break;
            case 0x71: v = x | y; break;
            case 0x76: v = x ^ y; break;
            case 0x7b: v = y; break;
            case 0xa0: v = -(uint64_t)(x == y); break;
            case 0xa1: v = -(uint64_t)(x != y); break;
            case 0xa2: v = -(uint64_t)(x < y); break;
            case 0xa3: v = -(uint64_t)(x <= y); break;
            case 0xa4: v = -(uint64_t)((int64_t)x < (int64_t)y); break;
            case 0xa5: v = -(uint64_t)((int64_t)x <= (int64_t)y); break;
            }
            if (op->alu.shrink && op->alu.outmod == 3) {
                v >>= 32;
            }
            out[n][0].u[i] = v;
            out[n][1].u[i] = v >> 32;
        }
    }
    for (int n = 0; n < op->alu.count; n++) {
        store(e, op->alu.reg, op->alu.dst[n].comp, &out[n][0]);
        if (!op->alu.shrink) {
            store(e, op->alu.reg, op->alu.dst[n].comp + 1, &out[n][1]);
        }
    }
}

/* Loads and stores. */

/* What the index register adds to an address, or 0. */
static int64_t ls_index(MaliExec *e, const Op *op, int lane)
{
    const MaliVec *v;

    if (op->ls.index_reg == 7) {
        return 0;
    }
    v = op->ls.index_reg < 2 ? &e->r[26 + op->ls.index_reg][op->ls.index_comp] :
        &e->id[(op->ls.index_reg - 4) % 3][op->ls.index_comp];
    switch (op->ls.index_format) {
    case 1: return (v->u[lane] | (uint64_t)v[1].u[lane] << 32) << op->ls.index_shift;
    case 3: return (int64_t)v->i[lane] << op->ls.index_shift;
    }
    return (uint64_t)v->u[lane] << op->ls.index_shift;
}

static uint64_t ls_address(MaliExec *e, const Op *op, int lane)
{
    const MaliVec *v = &e->r[26 + (op->ls.arg_reg & 1)][op->ls.arg_comp];
    uint64_t base;

    switch (op->ls.arg_reg) {
    case 0: case 1:
        base = v[0].u[lane] | (op->ls.toggle ? (uint64_t)v[1].u[lane] << 32 : 0);
        break;
    case 3:
        if (!e->d->tls_size || op->ls.arg_comp >= 2) {
            mali_fault(e->m, MALI_INVALID_ENC, "shader uses storage it was not given");
        }
        /*
         * Each thread has its part. Which core and thread runs a job is our choice: the slot
         * decides the core, so that jobs on different slots stay apart.
         */
        base = e->d->tls + (uint64_t)(e->m->thread * N + lane) * e->d->tls_size;
        break;
    case 7:
        base = 0;
        break;
    default:
        mali_fault(e->m, MALI_INVALID_ENC, "load/store base register %d", op->ls.arg_reg);
    }
    return base + ls_index(e, op, lane) + op->ls.offset;
}

/* Writes what a load got, through its swizzle and mask. */
static void ls_result(MaliExec *e, const Op *op, const MaliVec v[4])
{
    for (int c = 0; c < 4; c++) {
        if (op->ls.mask >> c & 1) {
            store(e, op->ls.reg, c, &v[op->ls.swizzle >> (2 * c) & 3]);
        }
    }
}

static const uint8_t ls_bytes[8] = { 1, 2, 4, 8, 16 };     /* by the opcode's bits 2-4 */

/* One value of a load, as four words. */
static void ls_value(const Op *op, const uint8_t *p, unsigned bytes, uint32_t out[4])
{
    memset(out, 0, 16);
    memcpy(out, p, bytes);
    if ((op->ls.code & 3) == 1 && bytes < 4) {
        out[0] = bytes == 1 ? (int8_t)out[0] : (int16_t)out[0];
    }
}

static void run_load(MaliExec *e, const Op *op)
{
    unsigned bytes = ls_bytes[op->ls.code >> 2 & 7];
    MaliVec v[4];
    uint8_t raw[16];
    uint32_t w[4];

    EACH {
        if (e->mask >> i & 1) {
            mali_read(e->m, ls_address(e, op, i), raw, bytes);
            ls_value(op, raw, bytes, w);
            for (int c = 0; c < 4; c++) {
                v[c].u[i] = w[c];
            }
        }
    }
    ls_result(e, op, v);
}

static void run_load_ubo(MaliExec *e, const Op *op)
{
    unsigned bytes = ls_bytes[op->ls.code >> 2 & 7];
    unsigned ubo = op->ls.arg_comp | op->ls.arg_reg << 2 | op->ls.toggle << 5 |
                   op->ls.index_format << 6;
    uint32_t offset = op->ls.offset;
    uint64_t desc, base;
    uint32_t size, w[4];
    uint8_t raw[16];
    MaliVec v[4];

    if (ubo >= e->d->ubo_count) {
        mali_fault(e->m, MALI_DATA_INVALID, "uniform buffer %u of %u", ubo, e->d->ubo_count);
    }
    mali_read(e->m, e->d->ubos + ubo * 8, &desc, 8);
    base = desc >> 12 << 4;
    size = ((desc & 0xfff) + 1) * 16;

    for (int i = 0; i < N; i++) {
        int64_t at = offset;

        if (op->ls.index_reg != 7) {
            if (!(e->mask >> i & 1)) {
                continue;
            }
            at += e->r[26 + (op->ls.index_reg & 1)][op->ls.index_comp].u[i] <<
                  op->ls.index_shift;
        }
        memset(raw, 0, sizeof(raw));
        /*
         * What lies outside reads as 0. Inferred: Mesa reads two words with a
         * 128-bit load that runs past the end, so the words inside must count.
         */
        if (at >= 0 && at < size) {
            mali_read(e->m, base + at, raw, MIN(bytes, size - at));
        }
        ls_value(op, raw, bytes, w);
        if (op->ls.index_reg == 7) {                /* the same for every lane */
            for (int c = 0; c < 4; c++) {
                for (int j = 0; j < N; j++) {
                    v[c].u[j] = w[c];
                }
            }
            break;
        }
        for (int c = 0; c < 4; c++) {
            v[c].u[i] = w[c];
        }
    }
    ls_result(e, op, v);
}

static void run_store(MaliExec *e, const Op *op)
{
    unsigned bytes = ls_bytes[op->ls.code >> 2 & 7];
    unsigned unit = bytes >= 4 ? bytes / 4 : bytes;
    const MaliVec *v = e->r[26 + (op->ls.reg & 1)];
    uint64_t lanes = e->mask;

    /* A thread that only serves its neighbours still has its own storage, where registers go. */
    if (op->ls.arg_reg != 3) {
        lanes &= ~e->killed & e->cover;
    }
    EACH {
        uint32_t w[4];
        uint64_t at;

        if (!(lanes >> i & 1)) {
            continue;
        }
        at = ls_address(e, op, i);
        for (int c = 0; c < 4; c++) {
            w[c] = v[op->ls.swizzle >> (2 * c) & 3].u[i];
        }
        for (unsigned b = 0; b < bytes; b += unit) {
            if (bytes < 4 || (op->ls.mask >> (b / unit) & 1)) {
                mali_write(e->m, at + b, (uint8_t *)w + b, unit);
            }
        }
    }
}

static void run_lea(MaliExec *e, const Op *op)
{
    MaliVec v[4] = {};

    EACH {
        uint64_t at = e->mask >> i & 1 ? ls_address(e, op, i) : 0;

        v[0].u[i] = at;
        v[1].u[i] = at >> 32;
    }
    ls_result(e, op, v);
}

static void run_atomic(MaliExec *e, const Op *op)
{
    const MaliVec *v = &e->r[26 + (op->ls.swizzle >> 2 & 1)][op->ls.swizzle & 3];
    MaliVec out[4] = {};

    EACH {
        uint32_t *p, x = v->u[i], old;
        uint64_t at;

        if (!((e->mask & ~e->killed & e->cover) >> i & 1)) {
            continue;
        }
        at = ls_address(e, op, i);
        if (at & 3) {
            mali_fault(e->m, MALI_DATA_INVALID, "atomic on 0x%" PRIx64, at);
        }
        p = (uint32_t *)mali_ptr(e->m, at, MALI_WRITE);
        switch (op->ls.code & 0x3c) {
        case 0x00: old = qatomic_fetch_add(p, x); break;
        case 0x04: old = qatomic_fetch_and(p, x); break;
        case 0x08: old = qatomic_fetch_or(p, x); break;
        case 0x0c: old = qatomic_fetch_xor(p, x); break;
        case 0x20: old = qatomic_xchg(p, x); break;
        case 0x24: old = qatomic_cmpxchg(p, v[1].u[i], x); break;
        default: {
            uint32_t now = qatomic_read(p), want;

            do {
                old = now;
                switch (op->ls.code & 0x3c) {
                case 0x10: want = MIN((int32_t)old, (int32_t)x); break;
                case 0x14: want = MIN(old, x); break;
                case 0x18: want = MAX((int32_t)old, (int32_t)x); break;
                default: want = MAX(old, x); break;
                }
                now = qatomic_cmpxchg(p, old, want);
            } while (now != old);
        }
        }
        out[0].u[i] = old;
    }
    ls_result(e, op, out);
}

/* Which element of an attribute buffer a vertex uses. */
static uint32_t element(const MaliAttr *a, uint32_t vertex, uint32_t start)
{
    uint32_t modulus;

    switch (a->type) {
    case 2:
        return (vertex >> a->r) + start;
    case 3:
        modulus = (2 * a->p + 1) << a->r;
        return vertex % modulus + start;
    case 4:
        return ((((uint64_t)a->numerator | 1u << 31) * (vertex + a->e)) >> (32 + a->r)) + start;
    case 34:                                        /* vertex and instance number */
        modulus = (2 * a->p + 1) << a->r;
        return vertex % modulus;
    case 36:
        return a->r == 31 ? 0 : a->numerator ?
               (((uint64_t)a->numerator | 1u << 31) * (vertex + a->e)) >> (32 + a->r) :
               vertex >> (a->r + 1);
    }
    return vertex + start;
}

static const MaliAttr *ls_attr(MaliExec *e, const Op *op, const MaliAttr *list, unsigned count)
{
    unsigned n = op->ls.offset >> 9;

    if (op->ls.index_reg != 7) {
        mali_fault(e->m, MALI_INVALID_ENC, "computed attribute index");
    }
    if (n >= count || !list[n].type) {
        return NULL;
    }
    return &list[n];
}

/* Converts four components to the kind a load or store wants: op codes end in f32, f16, u, i. */
static void to_half(MaliVec v[4])
{
    for (int c = 0; c < 2; c++) {
        EACH {
            union { _Float16 f[2]; uint32_t u; } h = { { v[2 * c].f[i], v[2 * c + 1].f[i] } };

            v[c].u[i] = h.u;
        }
    }
    memset(&v[2], 0, 2 * sizeof(v[2]));
}

static void run_load_attr(MaliExec *e, const Op *op)
{
    const MaliAttr *a = ls_attr(e, op, e->d->attr, e->d->attr_count);
    MaliVec v[4] = {};

    EACH {
        uint32_t vertex = e->linear + i;
        float f[4];
        uint8_t raw[32];
        uint64_t at;

        if (!a || !(e->mask >> i & 1)) {
            continue;
        }
        if (a->type >= 33) {
            v[0].u[i] = element(a, vertex, 0) + a->offset;
            continue;
        }
        at = (uint64_t)a->stride * element(a, vertex, e->d->offset_start) + a->offset;
        if (at + a->format.bytes > a->size) {
            continue;                               /* outside reads give 0 */
        }
        mali_read(e->m, a->base + at, raw, a->format.bytes);
        mali_unpack(&a->format, raw, f);
        if ((op->ls.code & 2) == 0 && mali_format_is_int(&a->format)) {
            mali_fault(e->m, MALI_INVALID_ENC, "float load of an integer attribute");
        }
        for (int c = 0; c < 4; c++) {
            v[c].f[i] = f[c];
        }
    }
    if ((op->ls.code & 3) == 1) {
        to_half(v);
    }
    ls_result(e, op, v);
}

static void run_store_varying(MaliExec *e, const Op *op)
{
    const MaliAttr *a = ls_attr(e, op, e->d->varying, e->d->varying_count);
    const MaliVec *v = e->r[26 + (op->ls.reg & 1)];

    if (!a || a->type >= 33) {
        return;
    }
    EACH {
        uint32_t w[4];
        uint8_t raw[32];
        uint64_t at;

        if (!(e->mask >> i & 1)) {
            continue;
        }
        for (int c = 0; c < 4; c++) {
            unsigned from = op->ls.swizzle >> (2 * c) & 3;

            if ((op->ls.code & 3) == 1) {           /* halves: the swizzle picks pairs */
                from = op->ls.swizzle >> (2 * (c / 2)) & 3;
                w[c] = ((union { float f; uint32_t u; }){
                    ((union { uint32_t u; _Float16 f[2]; }){ v[from].u[i] }).f[c & 1] }).u;
            } else {
                w[c] = v[from].u[i];
            }
        }
        at = (uint64_t)a->stride * (e->linear + i) + a->offset;
        if (at + a->format.bytes <= a->size) {
            mali_pack(&a->format, raw, w, (op->ls.code & 2) == 0);
            mali_write(e->m, a->base + at, raw, a->format.bytes);
        }
    }
}

static void run_load_varying(MaliExec *e, const Op *op)
{
    const MaliAttr *a = ls_attr(e, op, e->d->varying, e->d->varying_count);
    unsigned n = op->ls.offset >> 9, modifier = op->ls.offset & 7;
    bool flat = op->ls.offset >> 3 & 1;
    MaliVec v[4] = {};

    if (a && a->type >= 33) {
        switch (a->type) {
        case 37:
            v[0] = e->x;
            v[1] = e->y;
            v[2] = e->z;
            v[3] = e->w;
            break;
        case 38:
            EACH { v[0].u[i] = e->front; }
            break;
        default:
            mali_fault(e->m, MALI_INVALID_ENC, "point coordinates");
        }
    } else if (a && n < ARRAY_SIZE(e->at_vertex)) {
        float (*at)[4] = e->at_vertex[n];

        for (int k = 0; k < 3 && !(e->varyings_loaded >> n & 1); k++) {
            uint64_t from = (uint64_t)a->stride * e->vertex[k] + a->offset;
            uint8_t raw[32];

            memset(at[k], 0, sizeof(at[k]));
            if (from + a->format.bytes <= a->size) {
                mali_read(e->m, a->base + from, raw, a->format.bytes);
                mali_unpack(&a->format, raw, at[k]);
            }
        }
        e->varyings_loaded |= 1u << n;
        for (int c = 0; c < 4; c++) {
            if (flat) {
                EACH { v[c].f[i] = at[e->flat][c]; }
            } else {
                float p = at[0][c], q = at[1][c] - p, r = at[2][c] - p;

                EACH { v[c].f[i] = p + e->b1.f[i] * q + e->b2.f[i] * r; }
            }
        }
    }
    if (modifier) {                                 /* divide by y, z or w */
        for (int c = 0; c < (int)modifier; c++) {
            EACH { v[c].f[i] /= v[modifier].f[i]; }
        }
        EACH { v[modifier].f[i] = 1.0f; }
    }
    if ((op->ls.code & 3) == 1) {
        to_half(v);
    }
    ls_result(e, op, v);
}

/* The vec4 in r26 or r27 that the operations below take. */
static void run_project(MaliExec *e, const Op *op)
{
    const MaliVec *a = e->r[26 + (op->ls.arg_reg & 1)];
    int by = op->ls.code - 0x10;
    MaliVec v[4];

    for (int c = 0; c < 4; c++) {
        EACH { v[c].f[i] = a[c].f[i] / a[by].f[i]; }
    }
    ls_result(e, op, v);
}

/* Cube coordinates: x carries the face in its integer part, as mali_sample() takes it. */
static void run_cubemap(MaliExec *e, const Op *op)
{
    const MaliVec *a = e->r[26 + (op->ls.arg_reg & 1)];
    MaliVec v[4] = {};

    EACH {
        float x = a[0].f[i], y = a[1].f[i], z = a[2].f[i], s, t, m;
        int face;

        if (fabsf(x) >= fabsf(y) && fabsf(x) >= fabsf(z)) {
            face = x < 0;
            m = fabsf(x);
            s = x < 0 ? z : -z;
            t = -y;
        } else if (fabsf(y) >= fabsf(z)) {
            face = 2 + (y < 0);
            m = fabsf(y);
            s = x;
            t = y < 0 ? -z : z;
        } else {
            face = 4 + (z < 0);
            m = fabsf(z);
            s = z < 0 ? -x : x;
            t = -y;
        }
        v[0].f[i] = 2 * face + (s / m + 1) / 2;
        v[1].f[i] = (t / m + 1) / 2;
    }
    ls_result(e, op, v);
}

static void run_load_tile(MaliExec *e, const Op *op)
{
    MaliVec v[4];

    if (!e->load_tile) {
        mali_fault(e->m, MALI_INVALID_ENC, "tile buffer load outside a fragment job");
    }
    e->load_tile(e, op->ls.index_comp | op->ls.index_reg << 2, op->ls.code == 0xba, v);
    if (op->ls.code == 0xb9) {
        to_half(v);
    }
    ls_result(e, op, v);
}

static void run_load_special(MaliExec *e, const Op *op)
{
    MaliVec v[4] = {};

    switch (op->ls.offset >> 9) {
    case 96: EACH { v[0].u[i] = e->cover >> i & 1; } break;
    case 97: break;                                 /* sample 0 */
    default:
        mali_fault(e->m, MALI_INVALID_ENC, "special register %d", op->ls.offset >> 9);
    }
    ls_result(e, op, v);
}

/* Textures. */

static void tex_in(MaliExec *e, unsigned reg, bool full, bool upper, unsigned c, MaliVec *v)
{
    const Operand o = {
        .reg = 32 + reg, .comp = full ? c : c + 4 * upper, .load = full ? L_32 : L_F16,
    };
    const MaliVec *p = load(e, &o, v);

    if (p != v) {
        *v = *p;
    }
}

static unsigned tex_handle(MaliExec *e, unsigned handle, bool from_reg)
{
    MaliVec v;

    if (!from_reg) {
        return handle;
    }
    tex_in(e, handle >> 1 & 1, handle & 1, handle >> 2 & 1, handle >> 3 & 3, &v);
    return v.u[e->mask ? ctz64(e->mask) : 0];
}

static void run_tex(MaliExec *e, const Op *op)
{
    unsigned t = tex_handle(e, op->tex.texture, op->tex.texture_reg);
    unsigned s = tex_handle(e, op->tex.sampler, op->tex.sampler_reg);
    MaliVec in[4], lod, offset[3], out[4];

    for (int c = 0; c < 4; c++) {
        tex_in(e, op->tex.in, op->tex.in_full, op->tex.in_upper,
               op->tex.in_swizzle >> (2 * c) & 3, &in[c]);
    }
    if (op->tex.op == 13) {                         /* derivatives within 2x2 pixels */
        for (int c = 0; c < 4; c++) {
            EACH {
                int step = op->tex.mode == 0 ? 1 : 8, at = i & ~step;

                out[c].f[i] = in[c].f[at + step] - in[c].f[at];
            }
        }
    } else {
        if (t >= e->d->texture_count || s >= e->d->sampler_count) {
            mali_fault(e->m, MALI_DATA_INVALID, "texture %u of %u, sampler %u of %u", t,
                       e->d->texture_count, s, e->d->sampler_count);
        }
        if (op->tex.lod_reg) {
            unsigned l = op->tex.lod;

            tex_in(e, l >> 1 & 1, l & 1, l >> 2 & 1, l >> 3 & 3, &lod);
        }
        for (int c = 0; c < 3; c++) {
            if (op->tex.offset_reg) {
                tex_in(e, op->tex.offset[0] >> 1 & 1, op->tex.offset[0] & 1,
                       op->tex.offset[0] >> 2 & 1, op->tex.offset[1] >> (2 * c) & 3, &offset[c]);
            } else {
                EACH { offset[c].i[i] = op->tex.offset[c]; }
            }
        }
        mali_sample(e, &e->d->texture[t], &e->d->sampler[s], op->tex.op, op->tex.mode, in,
                    op->tex.lod_reg ? &lod : NULL, op->tex.bias,
                    op->tex.has_offset ? offset : NULL, out);
    }
    for (int c = 0; c < 4; c++) {
        MaliVec *v = &out[op->tex.swizzle >> (2 * c) & 3], *d, tmp = *v;

        if (!(op->tex.mask >> c & 1)) {
            continue;
        }
        clamp_float(&tmp, op->tex.outmod);
        if (op->tex.out_full) {
            d = &e->r[28 + op->tex.out][c];
            EACH { d->u[i] = (tmp.u[i] & e->lanes.u[i]) | (d->u[i] & ~e->lanes.u[i]); }
        } else {
            unsigned half = c + 4 * op->tex.out_upper, shift = half % 2 * 16;

            d = &e->r[28 + op->tex.out][half / 2];
            EACH {
                uint32_t h = ((union { _Float16 f; uint16_t u; }){ tmp.f[i] }).u;
                uint32_t m = 0xffffu << shift & e->lanes.u[i];

                d->u[i] = (h << shift & m) | (d->u[i] & ~m);
            }
        }
    }
}

static void run_nothing(MaliExec *e, const Op *op)
{
}

/* Decoding. */

typedef struct Decoder {
    MaliMem *m;
    MaliShader *s;
    uint64_t base;                  /* of quadword 0 */
    const MaliVec *constant;        /* the bundle's constants, broadcast */
    const uint32_t *words;
} Decoder;

/* Takes out a constant at decode time, through the same path as a register. */
static void fold(Decoder *d, Operand *o, const uint32_t raw[4])
{
    static __thread MaliExec scratch;
    MaliVec tmp, *v;
    const MaliVec *from;

    for (int c = 0; c < 4; c++) {
        EACH { scratch.r[0][c].u[i] = raw[c]; }
    }
    o->reg = 0;
    if (o->load >= L_S32_64) {
        uint64_t x = load64(&scratch, o, 0);

        v = keep(d->s, 2 * sizeof(*v));
        EACH {
            v[0].u[i] = x;
            v[1].u[i] = x >> 32;
        }
    } else {
        from = load(&scratch, o, &tmp);
        v = keep(d->s, sizeof(*v));
        *v = *from;
    }
    o->constant = v;
}

static int bits(uint64_t v, int at, int n)
{
    return extract64(v, at, n);
}

/* A vector source component. size is the operation's, in bits. */
static Operand vector_src(Decoder *d, uint32_t enc, int reg, int n, int size, bool flt, bool sgn)
{
    int mod = enc & 3, expand = enc >> 2 & 7, swz = enc >> 5 & 0xff;
    bool expands = expand >= 4;
    int from = expands ? size / 2 : size, total = 128 / from, at;
    static const uint8_t halves[8][2] = {       /* in quarters of the register */
        { 0, 2 }, { 0, 0 }, { 2, 2 }, { 2, 0 }, { 0, 1 }, { 2, 3 }, { 1, 0 }, { 3, 2 },
    };
    Operand o = { .reg = reg };

    if (size == 64) {
        at = (swz >> (4 * n) & 3) >> 1;
        if (expand == 5) {
            at += 2;
        }
        o.load = !expands ? L_64 : mod == 0 ? L_S32_64 : L_U32_64;
        o.comp = at;
    } else {
        int half = n >= (size == 8 ? 8 : 4);

        if (size == 8 && !expands) {
            at = (swz >> (2 * (n / 2 % 4)) & 3) * 2 + (n & 1);
        } else {
            at = swz >> (2 * (n % 4)) & 3;
        }
        if (total > 4) {
            at += halves[expand][half] * total / 4;
        }
        o.comp = at;
        if (flt) {
            o.load = from == 32 ? L_32 : from == 16 ? L_F16 : 255;
            o.abs = mod & 1;
            o.neg = mod >> 1;
        } else if (expands) {
            static const uint8_t from16[4] = { L_S16, L_U16, L_REP16, L_SHL16 };
            static const uint8_t from8[4] = { L_S8, L_U8, L_REP8, L_SHL8 };

            o.load = from == 16 ? from16[mod] : from8[mod];
        } else {
            o.load = from == 32 ? L_32 : from == 16 ? (sgn ? L_S16 : L_U16) : sgn ? L_S8 : L_U8;
        }
    }
    if (o.load == 255) {
        mali_fault(d->m, MALI_INVALID_ENC, "quarter-precision source");
    }
    if (reg == 26) {
        fold(d, &o, d->words);
    }
    return o;
}

static Operand scalar_src(Decoder *d, uint32_t enc, int reg, bool flt)
{
    int mod = enc & 3, comp = enc >> 3 & 7;
    bool full = enc >> 2 & 1;
    Operand o = { .reg = reg, .comp = full ? comp >> 1 : comp };

    if (flt) {
        o.load = full ? L_32 : L_F16;
        o.abs = mod & 1;
        o.neg = mod >> 1;
    } else {
        static const uint8_t from16[4] = { L_S16, L_U16, L_REP16, L_SHL16 };

        o.load = full ? L_32 : from16[mod];
    }
    if (reg == 26) {
        fold(d, &o, d->words);
    }
    return o;
}

static Operand immediate(Decoder *d, unsigned imm, bool flt, int size)
{
    MaliVec *v = keep(d->s, 2 * sizeof(*v));
    Operand o = { .constant = v };

    EACH {
        if (flt) {
            v[0].f[i] = ((union { uint16_t u; _Float16 f; }){ imm }).f;
        } else {
            v[0].i[i] = (int16_t)imm;
            v[1].i[i] = (int16_t)imm >> 15;
            if (size < 32) {                        /* as an unsigned operation reads it */
                v[0].u[i] &= (1u << size) - 1;
            }
        }
    }
    return o;
}

static void decode_alu(Decoder *d, Op *op, bool vector, uint64_t body, uint16_t regs)
{
    int code = body & 0xff, src1 = regs & 31, src2 = regs >> 5 & 31;
    bool imm = regs >> 15;
    uint8_t kind = alu_ops[code].kind, reduce = alu_ops[code].reduce;
    bool flt_in = kind & (FF | FS), sgn = kind & (SF | SS), flt_out = kind & (FF | SF | UF);
    int size = vector ? 8 << (body >> 8 & 3) : 32, count = 0;
    uint32_t enc1, enc2;
    int terms = reduce & 0xf;

    if (!alu_ops[code].fn) {
        mali_fault(d->m, MALI_INVALID_ENC, "ALU operation 0x%02x", code);
    }
    op->alu.fn = alu_ops[code].fn;
    op->alu.code = code;
    op->alu.size = size;
    op->alu.reduce = reduce;
    op->alu.reg = regs >> 10 & 31;
    op->alu.float_out = flt_out;

    if (vector) {
        int shrink = bits(body, 36, 2), mask = bits(body, 40, 8), comps = 128 / size;

        enc1 = bits(body, 10, 13);
        enc2 = bits(body, 23, 13);
        op->alu.outmod = bits(body, 38, 2);
        op->alu.shrink = shrink < 2;
        op->alu.src = keep(d->s, sizeof(Operand) * 3 * 16);
        for (int n = 0; n < comps; n++) {
            int bit = size >= 16 ? n * size / 16 : n / 2;
            int out = size >> op->alu.shrink;
            int at = (n + (shrink == 1 ? comps : 0)) * out;

            if (!(mask >> bit & 1)) {
                continue;
            }
            if (terms) {                            /* the sources do not depend on n */
                count++;
            } else {
                Operand *src = op->alu.src + 3 * count++;

                src[0] = vector_src(d, enc1, src1, n, size, flt_in, sgn);
                if (!imm) {
                    src[1] = vector_src(d, enc2, src2, n, size, flt_in, sgn);
                }
                if (code == 0xc0 || code == 0xc4) { /* a condition for each component */
                    src[2] = (Operand) {
                        .reg = 31, .comp = n, .load = size == 32 ? L_32 : size == 16 ? L_U16 : L_U8,
                    };
                } else if (kind & CSEL) {
                    src[2] = (Operand) { .reg = 31, .comp = 3, .load = L_32 };
                }
            }
            op->alu.dst[count - 1].comp = at / 32;
            op->alu.dst[count - 1].shift = at % 32;
        }
        for (int n = 0; n < terms; n++) {
            Operand *src = op->alu.src + 3 * n;

            src[0] = vector_src(d, enc1, src1, n, size, flt_in, sgn);
            if (!imm) {
                src[1] = vector_src(d, enc2, src2, n, size, flt_in, sgn);
            }
        }
        if (imm) {
            unsigned v = enc2 >> 2;
            Operand o = immediate(d, src2 << 11 | (v & 7) << 8 | (v >> 3 & 0xff), flt_in, size);

            for (int n = 0; n < 16; n++) {
                op->alu.src[3 * n + 1] = o;
            }
        }
    } else {
        bool full = bits(body, 28, 1);
        int comp = bits(body, 29, 3);
        Operand *src = keep(d->s, sizeof(Operand) * 3);

        enc1 = bits(body, 8, 6);
        enc2 = bits(body, 14, 11);
        op->alu.outmod = bits(body, 26, 2);
        op->alu.shrink = !full;
        op->alu.src = src;
        op->alu.dst[0].comp = comp >> 1;
        op->alu.dst[0].shift = full ? 0 : (comp & 1) * 16;
        count = 1;
        src[0] = scalar_src(d, enc1, src1, flt_in);
        if (imm) {
            src[1] = immediate(d, src2 << 11 | (enc2 & 3) << 9 | (enc2 & 4) << 6 |
                               (enc2 & 0x38) << 2 | enc2 >> 6, flt_in, 32);
        } else {
            src[1] = scalar_src(d, enc2 & 0x3f, src2, flt_in);
        }
        if (kind & CSEL) {
            src[2] = (Operand) { .reg = 31, .comp = 3, .load = L_32 };
        }
        if (terms) {
            mali_fault(d->m, MALI_INVALID_ENC, "scalar operation 0x%02x", code);
        }
    }
    op->alu.count = count;
    op->run = !count ? run_nothing : size == 64 ? run_alu64 : terms ? run_reduce :
              count == 1 ? run_alu1 : run_alu;
    if (size == 64) {
        static const uint8_t known[] = {
            0x40, 0x41, 0x46, 0x47, 0x58, 0x59, 0x5a, 0x5b, 0x68, 0x69, 0x6e, 0x70, 0x71, 0x76,
            0x7b, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5,
        };

        if (!memchr(known, code, sizeof(known))) {
            mali_fault(d->m, MALI_INVALID_ENC, "64-bit operation 0x%02x", code);
        }
    } else if (size == 8 && flt_in) {
        mali_fault(d->m, MALI_INVALID_ENC, "quarter-precision operation 0x%02x", code);
    }
}

static void decode_ls(Decoder *d, Op *op, uint64_t w)
{
    int code = w & 0xff;

    op->ls.code = code;
    op->ls.reg = bits(w, 8, 5);
    op->ls.mask = bits(w, 13, 4);
    op->ls.swizzle = bits(w, 17, 8);
    op->ls.arg_comp = bits(w, 25, 2);
    op->ls.arg_reg = bits(w, 27, 3);
    op->ls.toggle = bits(w, 30, 1);
    op->ls.index_format = bits(w, 31, 2);
    op->ls.index_comp = bits(w, 33, 2);
    op->ls.index_reg = bits(w, 35, 3);
    op->ls.index_shift = bits(w, 38, 4);
    op->ls.offset = sextract64(w, 42, 18);

    switch (code) {
    case 0x03: op->run = run_nothing; break;
    case 0x0c: op->run = run_lea; break;
    case 0x0e: op->run = run_cubemap; break;
    case 0x11 ... 0x13: op->run = run_project; break;
    case 0x40: case 0x44: case 0x48: case 0x4c: case 0x50: case 0x54: case 0x58: case 0x5c:
    case 0x60: case 0x64:
        op->run = run_atomic;
        break;
    case 0x80: case 0x81: case 0x84: case 0x85: case 0x88: case 0x8c: case 0x90:
        op->run = run_load;
        break;
    case 0x94 ... 0x97: op->run = run_load_attr; break;
    case 0x98 ... 0x9b: op->run = run_load_varying; break;
    case 0x9e: op->run = run_load_special; break;
    case 0xa0: case 0xa1: case 0xa4: case 0xa5: case 0xa8: case 0xac: case 0xb0:
        op->ls.offset = (w >> 44) & 0xffff;         /* in bytes, never negative */
        op->run = run_load_ubo;
        break;
    case 0xb8 ... 0xba: op->run = run_load_tile; break;
    case 0xc0: case 0xc1: case 0xc4: case 0xc5: case 0xc8: case 0xcc: case 0xd0:
        op->run = run_store;
        break;
    case 0xd4 ... 0xd7: op->run = run_store_varying; break;
    default:
        mali_fault(d->m, MALI_INVALID_ENC, "load/store operation 0x%02x", code);
    }
}

static void decode_tex(Decoder *d, Op *op, uint64_t lo, uint64_t hi)
{
    unsigned offset = bits(hi, 4, 12), bias = bits(hi, 16, 8);
    int bias_int = sextract64(hi, 24, 8);

    op->tex.op = bits(lo, 8, 4);
    op->tex.mode = bits(lo, 12, 4);
    op->tex.sampler_reg = bits(lo, 20, 1);
    op->tex.texture_reg = bits(lo, 21, 1);
    op->tex.lod_reg = bits(lo, 22, 1);
    op->tex.offset_reg = bits(lo, 23, 1);
    op->tex.in_full = bits(lo, 24, 1);
    op->tex.in = bits(lo, 25, 1);
    op->tex.in_upper = bits(lo, 26, 1);
    op->tex.in_swizzle = bits(lo, 27, 8);
    op->tex.out_full = bits(lo, 37, 1);
    op->tex.out = bits(lo, 40, 1);
    op->tex.out_upper = bits(lo, 41, 1);
    op->tex.mask = bits(lo, 42, 4);
    op->tex.outmod = bits(lo, 46, 2);
    op->tex.swizzle = bits(lo, 48, 8);
    op->tex.sampler = bits(hi, 32, 16);
    op->tex.texture = bits(hi, 48, 16);
    op->tex.lod = bias;
    op->tex.bias = op->tex.op == 4 ? (int)bias : bias_int + bias / 256.0f;
    if (op->tex.offset_reg) {
        op->tex.offset[0] = offset & 7;
        op->tex.offset[1] = offset >> 3 & 0xff;
        op->tex.has_offset = true;
    } else {
        for (int c = 0; c < 3; c++) {
            op->tex.offset[c] = sextract32(offset, 4 * c, 4);
        }
        op->tex.has_offset = offset != 0;
    }
    switch (op->tex.op) {
    case 1: case 2: case 4: case 13:
        op->run = run_tex;
        break;
    case 11:
        op->run = run_nothing;
        break;
    default:
        mali_fault(d->m, MALI_INVALID_ENC, "texture operation %d", op->tex.op);
    }
}

/* Finds the bundle at a quadword, or adds it to be decoded. */
static int bundle_at(Decoder *d, uint32_t at)
{
    Bundle b = { .at = at };

    for (int n = 0; n < (int)d->s->bundles->len; n++) {
        if (g_array_index(d->s->bundles, Bundle, n).at == at) {
            return n;
        }
    }
    if (at >= MAX_QUADWORDS || d->s->bundles->len >= 4096) {
        mali_fault(d->m, MALI_INVALID_PC, "the shader does not end");
    }
    g_array_append_val(d->s->bundles, b);
    return d->s->bundles->len - 1;
}

/* Targets are quadwords until every bundle is known; END stays. */
static void decode_bundle(Decoder *d, Bundle *b, unsigned tag, unsigned *quadwords)
{
    uint64_t q[8];
    uint32_t control;
    unsigned words, at, regs, size;
    static const struct {
        uint8_t bit;
        bool vector;
    } units[] = { { 17, true }, { 19, false }, { 21, true }, { 23, false }, { 25, true } };

    switch (tag) {
    case 2: case 3: case 4: case 5: size = 1; break;
    case 8 ... 15: size = (tag & 3) + 1; break;
    default:
        mali_fault(d->m, MALI_INVALID_ENC, "bundle tag %u", tag);
    }
    *quadwords = size;
    mali_read(d->m, d->base + b->at * 16ULL, q, size * 16);
    if ((q[0] & 15) != tag) {
        mali_fault(d->m, MALI_INVALID_ENC, "bundle tag %u where %u was announced",
                   (unsigned)(q[0] & 15), tag);
    }
    b->next = (q[0] >> 4 & 15) == 1 ? END : (int)(q[0] >> 4 & 15);
    b->op = keep(d->s, sizeof(Op) * 8);

    if (tag == 5) {
        decode_ls(d, &b->op[b->count++], q[0] >> 8 | q[1] << 56);
        decode_ls(d, &b->op[b->count++], q[1] >> 4);
        return;
    }
    if (tag < 5) {
        decode_tex(d, &b->op[b->count++], q[0], q[1]);
        return;
    }

    control = q[0];
    words = 2;
    for (int u = 0; u < ARRAY_SIZE(units); u++) {
        if (control >> units[u].bit & 1) {
            words += 1 + (units[u].vector ? 3 : 2);
        }
    }
    words += (control >> 26 & 1) + (control >> 27 & 1) * 3;
    if (size > (words + 7) / 8) {
        d->words = (uint32_t *)&q[2 * (size - 1)];
    } else {
        static const uint32_t none[4];

        d->words = none;
    }
    regs = 2;
    at = 2 + ctpop32(control & 0x02aa0000);
    for (int u = 0; u < ARRAY_SIZE(units); u++) {
        uint64_t body = 0;

        if (!(control >> units[u].bit & 1)) {
            continue;
        }
        memcpy(&body, (uint16_t *)q + at, units[u].vector ? 6 : 4);
        decode_alu(d, &b->op[b->count++], units[u].vector, body, ((uint16_t *)q)[regs++]);
        at += units[u].vector ? 3 : 2;
    }
    for (int extended = 0; extended < 2; extended++) {
        uint64_t w = 0;
        Op *op = &b->op[b->count];
        int offset;

        if (!(control >> (26 + extended) & 1)) {
            continue;
        }
        memcpy(&w, (uint16_t *)q + at, extended ? 6 : 2);
        at += extended ? 3 : 1;
        op->br.kind = w & 7;
        if (extended) {
            offset = sextract64(w, 9, 23);
            op->br.cond = bits(w, 32, 2);
        } else if (op->br.kind == 1) {
            offset = sextract64(w, 9, 7);
            op->br.cond = 3;
        } else {
            offset = sextract64(w, 7, 7);
            op->br.cond = bits(w, 14, 2);
        }
        switch (op->br.kind) {
        case 1: case 2: case 4: case 6: case 7:
            break;
        default:
            mali_fault(d->m, MALI_INVALID_ENC, "branch operation %d", op->br.kind);
        }
        op->br.target = b->at + size + offset;
        for (unsigned k = 0; k < b->count; k++) {
            const Op *alu = &b->op[k];

            for (int n = 0; alu->run && alu->alu.reg == 1 && n < alu->alu.count; n++) {
                op->br.names_target |= alu->alu.dst[n].comp == 2;
            }
        }
        b->branches = true;
        b->count++;
    }
}

MaliShader *mali_shader_load(MaliMem *m, uint64_t pc)
{
    MaliShader *s = g_new0(MaliShader, 1);
    sigjmp_buf outer;
    Decoder d = { .m = m, .s = s, .base = pc & ~15ULL };
    g_autoptr(GArray) tags = g_array_new(false, true, 1);

    s->bundles = g_array_new(false, true, sizeof(Bundle));
    s->memory = g_ptr_array_new_with_free_func(qemu_vfree);
    memcpy(&outer, &m->fail, sizeof(outer));
    if (sigsetjmp(m->fail, 0)) {
        memcpy(&m->fail, &outer, sizeof(outer));
        mali_shader_free(s);
        siglongjmp(m->fail, 1);
    }
    /* Quadword numbers are kept positive for code that branches back before its start. */
    bundle_at(&d, 0);
    g_array_set_size(tags, MAX_QUADWORDS);
    tags->data[0] = pc & 15;
    for (unsigned n = 0; n < s->bundles->len; n++) {
        Bundle b = g_array_index(s->bundles, Bundle, n);
        unsigned size;

        if (!tags->data[b.at]) {                    /* a branch target says its own tag */
            uint32_t w;

            mali_read(m, d.base + b.at * 16ULL, &w, 4);
            tags->data[b.at] = w & 15;
        }
        decode_bundle(&d, &b, tags->data[b.at], &size);
        if (b.next != END) {
            unsigned tag = b.next;

            b.next = bundle_at(&d, b.at + size);
            tags->data[b.at + size] = tag;
        }
        for (unsigned k = 0; k < b.count && b.branches; k++) {
            Op *op = &b.op[b.count - 1 - k];

            if (op->run) {
                break;
            }
            if (op->br.kind == 1 || op->br.kind == 2) {
                op->br.target = bundle_at(&d, op->br.target);
            }
        }
        g_array_index(s->bundles, Bundle, n) = b;
    }
    memcpy(&m->fail, &outer, sizeof(outer));
    return s;
}

void mali_shader_free(MaliShader *s)
{
    if (s) {
        g_array_free(s->bundles, true);
        g_ptr_array_free(s->memory, true);
        g_free(s);
    }
}

/* The threads of a batch that are not at the current bundle. */
typedef struct Waiting {
    int count;
    struct {
        int pc;
        uint64_t mask;
    } at[MALI_LANES + 2];
} Waiting;

static void wait_at(const Bundle *all, Waiting *w, int pc, uint64_t mask)
{
    if (!mask || pc == END) {
        return;
    }
    for (int n = 0; n < w->count; n++) {
        if (w->at[n].pc == pc) {
            w->at[n].mask |= mask;
            return;
        }
    }
    w->at[w->count].pc = pc;
    w->at[w->count++].mask = mask;
}

/* Takes the threads that are furthest behind. */
static uint64_t wait_pop(const Bundle *all, Waiting *w, int *pc)
{
    int best = 0;
    uint64_t mask;

    for (int n = 1; n < w->count; n++) {
        if (all[w->at[n].pc].at < all[w->at[best].pc].at) {
            best = n;
        }
    }
    *pc = w->at[best].pc;
    mask = w->at[best].mask;
    w->at[best] = w->at[--w->count];
    return mask;
}

void mali_shader_run(MaliExec *e, const MaliShader *s, uint64_t lanes)
{
    const Bundle *all = (const Bundle *)s->bundles->data;
    const MaliDraw *d = e->d;
    Waiting waiting = { 0 };
    unsigned steps = 0;
    int pc = 0;

    e->all = lanes;
    if (e->uniforms != d) {
        for (unsigned n = 0; n < d->uniform_count; n++) {
            uint32_t w[4];

            mali_read(e->m, d->push + n * 16, w, 16);
            for (int c = 0; c < 4; c++) {
                EACH { e->r[23 - n][c].u[i] = w[c]; }
            }
        }
        e->uniforms = d;
    }
    set_mask(e, lanes);

    while (pc != END) {
        const Bundle *b = &all[pc];
        int next = b->next;

        if (++steps % 4096 == 0) {
            uint32_t stop = mali_stopping(e->m);

            if (stop) {
                mali_fault(e->m, stop, "stopped");
            }
        }
        for (unsigned n = 0; n < b->count; n++) {
            const Op *op = &b->op[n];
            uint64_t taken;

            if (op->run) {
                op->run(e, op);
                continue;
            }
            taken = e->mask;
            if (op->br.cond != 3) {
                const MaliVec *c = &e->r[31][3];
                uint64_t set = 0;

                EACH { set |= (uint64_t)(c->u[i] != 0) << i; }
                taken &= op->br.cond == 2 ? set : ~set;
            }
            switch (op->br.kind) {
            case 4:
                e->killed |= taken;         /* they go on, to serve their neighbours */
                break;
            case 7:
                if (!e->writeout) {
                    mali_fault(e->m, MALI_INVALID_ENC, "write-out outside a fragment job");
                }
                e->writeout(e, taken, op->br.names_target && taken ?
                            e->r[1][2].u[ctz64(taken)] >> (e->r[1][2].u[ctz64(taken)] == 0xff ?
                                                           0 : 8) & 0xff : 0);
                break;
            case 1: case 2:
                if (taken == e->mask && !waiting.count) {
                    next = op->br.target;
                } else if (taken) {
                    uint64_t rest = e->mask & ~taken;

                    wait_at(all, &waiting, op->br.target, taken);
                    if (!rest) {
                        next = END;
                    }
                    set_mask(e, rest);
                }
                break;
            }
        }
        if (waiting.count) {
            wait_at(all, &waiting, next, e->mask);
            if (!waiting.count) {
                break;
            }
            set_mask(e, wait_pop(all, &waiting, &pc));
        } else {
            pc = next;
        }
    }
}
