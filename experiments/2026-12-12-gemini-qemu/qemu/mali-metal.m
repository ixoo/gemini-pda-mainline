/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Mali-T880 fragment jobs on the Mac's GPU, through Metal.
 *
 * Each draw's shader is translated to Metal, with the draw's texture formats, samplers and
 * blending built in, and compiled once. Textures are read from the guest's memory where
 * they are, through a list of their pages, and the finished pixels are written back there.
 *
 * A frame with anything in it that is not here goes to the interpreter as a whole:
 * depth and stencil, blend shaders, several targets, occlusion counters, buffer writes, and
 * the less common texture formats. So does a small one, which the interpreter does sooner
 * than Metal starts. mali-shader.c, mali-format.c and mali-job.c stay the reference.
 */
#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/log.h"
#include "mali-frame.h"
#include "mali-shader.h"
#include "mali-msl.h"
#import <Metal/Metal.h>

#define SMALL       (128 * 128)     /* pixels; Metal takes about half a millisecond */
#define ARENA       (32 << 20)      /* what the CPU hands over for one frame, at most */
#define PAGES       (4 << 20)
#define MAX_UBOS    16
#define MAX_TEX     16

/* As in mali-msl.h. */
typedef struct Args {
    uint32_t push, vary, vary_count, width, height, unused;
    float min_z, max_z;
    uint32_t ubo[MAX_UBOS], ubo_size[MAX_UBOS], tex[MAX_TEX];
} Args;

typedef struct Tri {
    int32_t x[3], y[3];
    float z[3], w[3], area;
    int32_t sign;
    uint32_t flat, front;
} Tri;

typedef struct Store {
    uint32_t width, height, x0, y0, x1, y1;
    uint32_t layout, row, clean, srgb, swizzle;
    uint32_t tiles, tiles_x;
    uint32_t surface, body, offset;
} Store;

typedef struct Batch {              /* triangles in a row with the same draw */
    const FragDraw *draw;
    char *source;
    uint32_t args, first, count;
    id<MTLRenderPipelineState> pipeline;
} Batch;

bool mali_use_metal;

static struct {
    bool tried, ready;
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLBuffer> ram, arena, pages;
    id<MTLComputePipelineState> store;
    id<MTLTexture> color, touched;
    NSMutableDictionary *pipelines; /* source -> pipeline, or NSNull if it does not compile */
    uint32_t arena_used, pages_used;
    const char *why;                /* the interpreter has to do this frame */
} metal;

static const char *const alu_names[256] = {
    [0x10 ... 0x13] = "fadd", [0x14 ... 0x17] = "fmul", [0x28 ... 0x29] = "fmin_",
    [0x2a ... 0x2b] = "fabsmin", [0x2c ... 0x2d] = "fmax_", [0x2e ... 0x2f] = "fabsmax",
    [0x30 ... 0x33] = "mov", [0x34] = "froundeven", [0x35] = "ftrunc", [0x36] = "ffloor",
    [0x37] = "fceil", [0x3c] = "fmul", [0x3e] = "fmul", [0x40] = "iadd", [0x41] = "ishladd",
    [0x46] = "isub", [0x47] = "ishlsub", [0x48] = "iaddsat", [0x49] = "uaddsat",
    [0x4e] = "isubsat", [0x4f] = "usubsat", [0x58 ... 0x5a] = "imul", [0x60] = "imin",
    [0x61] = "umin", [0x62] = "imax", [0x63] = "umax", [0x64] = "iavg", [0x65] = "uavg",
    [0x66] = "iravg", [0x67] = "uravg", [0x68] = "iasr", [0x69] = "ilsr", [0x6e] = "ishl",
    [0x70] = "iand", [0x71] = "ior", [0x72] = "inand", [0x73] = "inor", [0x74] = "iandnot",
    [0x75] = "iornot", [0x76] = "ixor", [0x77] = "inxor", [0x78] = "iclz", [0x7a] = "ipopcnt",
    [0x7b] = "mov", [0x7c] = "iabsdiff", [0x7d] = "uabsdiff",
    [0x80] = "feq", [0x81] = "fne", [0x82] = "flt", [0x83] = "fle",
    [0x88] = "feq", [0x89] = "fne", [0x8a] = "flt", [0x8b] = "fle",
    [0x90] = "feq", [0x91] = "fne", [0x92] = "flt", [0x93] = "fle",
    [0x98] = "f2i_rte", [0x99] = "f2i_rtz", [0x9a] = "f2i_rtn", [0x9b] = "f2i_rtp",
    [0x9c] = "f2u_rte", [0x9d] = "f2u_rtz", [0x9e] = "f2u_rtn", [0x9f] = "f2u_rtp",
    [0xa0] = "ieq", [0xa1] = "ine", [0xa2] = "ult", [0xa3] = "ule", [0xa4] = "ilt", [0xa5] = "ile",
    [0xa8] = "ieq", [0xa9] = "ine", [0xaa] = "ult", [0xab] = "ule", [0xac] = "ilt", [0xad] = "ile",
    [0xb0] = "ieq", [0xb1] = "ine", [0xb2] = "ult", [0xb3] = "ule", [0xb4] = "ilt", [0xb5] = "ile",
    [0xb8 ... 0xbb] = "i2f", [0xbc ... 0xbf] = "u2f", [0xc0 ... 0xc1] = "csel",
    [0xc4 ... 0xc5] = "csel", [0xc6] = "froundaway", [0xf0] = "frcp", [0xf2] = "frsqrt",
    [0xf3] = "fsqrt", [0xf4] = "fexp2", [0xf5] = "flog2", [0xf6] = "fsinpi", [0xf7] = "fcospi",
};

/* The translator. Registers are an array r[] of 34 * 4 words with constant indices. */

typedef struct Emit {
    GString *s;
    const FragDraw *draw;
    uint32_t varyings;              /* those the shader reads */
} Emit;

static void G_GNUC_PRINTF(2, 3) put(Emit *t, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    g_string_append_vprintf(t->s, fmt, ap);
    va_end(ap);
}

static int reg_word(int reg, int comp)
{
    return (reg == 28 || reg == 29 ? reg + 4 : reg) * 4 + comp;     /* as store() writes */
}

/* A source as 32 bits: what load() does. */
static char *source(const Operand *o)
{
    g_autofree char *v = NULL;
    int w = o->reg * 4, c = o->comp;

    if (o->constant) {
        return g_strdup_printf("0x%xu", o->constant->u[0]);
    }
    switch (o->load) {
    case L_32: v = g_strdup_printf("r[%d]", w + c); break;
    case L_F16: v = g_strdup_printf("U(H(r[%d], %d))", w + c / 2, c & 1); break;
    case L_S16: v = g_strdup_printf("uint(int(r[%d] << %d) >> 16)", w + c / 2, c & 1 ? 0 : 16); break;
    case L_U16: v = g_strdup_printf("half_of(r[%d], %d)", w + c / 2, c & 1); break;
    case L_REP16: v = g_strdup_printf("half_of(r[%d], %d) * 0x10001", w + c / 2, c & 1); break;
    case L_SHL16: v = g_strdup_printf("half_of(r[%d], %d) << 16", w + c / 2, c & 1); break;
    case L_S8: v = g_strdup_printf("uint(int(r[%d] << %d) >> 24)", w + c / 4, 24 - c % 4 * 8); break;
    case L_U8: v = g_strdup_printf("(r[%d] >> %d & 255)", w + c / 4, c % 4 * 8); break;
    case L_REP8: v = g_strdup_printf("(r[%d] >> %d & 255) * 0x101", w + c / 4, c % 4 * 8); break;
    case L_SHL8: v = g_strdup_printf("(r[%d] >> %d & 255) << 8", w + c / 4, c % 4 * 8); break;
    default: metal.why = "64-bit source"; return g_strdup("0");
    }
    if (o->abs || o->neg) {
        return g_strdup_printf("(%s%s%s)", v, o->abs ? " & 0x7fffffff" : "",
                               o->neg ? " ^ 0x80000000" : "");
    }
    return g_steal_pointer(&v);
}

/* Puts the variable named v in its place: what finish() does. */
static void finish(Emit *t, const Op *op, int n, const char *v)
{
    int size = op->alu.size >> op->alu.shrink, shift = op->alu.dst[n].shift;
    int at = reg_word(op->alu.reg, op->alu.dst[n].comp);
    uint32_t mask = MAKE_64BIT_MASK(shift, size);

    if (op->alu.float_out) {
        if (op->alu.outmod) {
            put(t, "%s = U(outmod(F(%s), %d)); ", v, v, op->alu.outmod);
        }
        if (size == 16) {
            put(t, "%s = to_half(F(%s)); ", v, v);
        }
    } else if (op->alu.shrink && size < 32) {
        int top = (1 << (size - 1)) - 1;

        switch (op->alu.outmod) {
        case 0: put(t, "%s = clamp(int(%s), %d, %d); ", v, v, -top - 1, top); break;
        case 1: put(t, "%s = min(%s, %uu); ", v, v, top * 2 + 1); break;
        case 3: put(t, "%s >>= %d; ", v, size); break;
        }
    }
    if (size == 32) {
        put(t, "r[%d] = %s;\n", at, v);
    } else {
        put(t, "r[%d] = (%s << %d & 0x%xu) | (r[%d] & 0x%xu);\n", at, v, shift, mask, at, ~mask);
    }
}

static void emit_call(Emit *t, const Op *op, const Operand *src)
{
    g_autofree char *a = source(&src[0]), *b = source(&src[1]);

    if (op->alu.code >= 0xc0 && op->alu.code <= 0xc5) {
        g_autofree char *c = source(&src[2]);

        put(t, "((%s) ? (%s) : (%s))", c, a, b);
    } else {
        put(t, "%s(%s, %s)", alu_names[op->alu.code], a, b);
    }
}

static void emit_alu(Emit *t, const Op *op)
{
    int terms = op->alu.reduce & 0xf;

    if (op->alu.size == 64) {
        metal.why = "64-bit arithmetic";
        return;
    }
    put(t, "{ ");
    if (terms) {
        put(t, "uint s = ");
        emit_call(t, op, op->alu.src);
        put(t, ", v; ");
        for (int n = 1; n < terms; n++) {
            put(t, (op->alu.reduce & 0xf0) == 0x10 ? "s = fadd(s, " :
                   (op->alu.reduce & 0xf0) == 0x20 ? "s &= (" : "s |= (");
            emit_call(t, op, op->alu.src + 3 * n);
            put(t, "); ");
        }
        for (int n = 0; n < op->alu.count; n++) {
            put(t, "v = s; ");
            finish(t, op, n, "v");
        }
    } else {
        /* Every source is read before the first result is written. */
        for (int n = 0; n < op->alu.count; n++) {
            put(t, "uint v%d = ", n);
            emit_call(t, op, op->alu.src + 3 * n);
            put(t, "; ");
        }
        for (int n = 0; n < op->alu.count; n++) {
            g_autofree char *v = g_strdup_printf("v%d", n);

            finish(t, op, n, v);
        }
    }
    put(t, "}\n");
}

/* The value of a load is in v[4]. */
static void ls_result(Emit *t, const Op *op)
{
    for (int c = 0; c < 4; c++) {
        if (op->ls.mask >> c & 1) {
            put(t, "r[%d] = v[%d]; ", reg_word(op->ls.reg, c), op->ls.swizzle >> (2 * c) & 3);
        }
    }
    put(t, "}\n");
}

static const uint8_t ls_bytes[8] = { 1, 2, 4, 8, 16 };

/* A thread's own storage holds spilled registers; it needs no address here. */
static bool local_slot(const Op *op, unsigned bytes)
{
    return op->ls.arg_reg == 3 && op->ls.index_reg == 7 && bytes >= 4 && op->ls.offset >= 0 &&
           op->ls.offset % 4 == 0 && op->ls.offset + bytes <= 1024;
}

static void emit_ls(Emit *t, const Op *op)
{
    unsigned bytes = ls_bytes[op->ls.code >> 2 & 7];
    unsigned n = op->ls.offset >> 9;
    const MaliDraw *d = &t->draw->d;
    const char *in = op->ls.arg_reg & 1 ? "108" : "104";

    switch (op->ls.code) {
    case 0x80: case 0x81: case 0x84: case 0x85: case 0x88: case 0x8c: case 0x90:
        if (!local_slot(op, bytes)) {
            metal.why = "load from a buffer";
            return;
        }
        put(t, "{ uint v[4] = { 0 }; ");
        for (unsigned k = 0; k < bytes / 4; k++) {
            put(t, "v[%d] = own[%d]; ", k, op->ls.offset / 4 + k);
        }
        break;
    case 0xc0: case 0xc1: case 0xc4: case 0xc5: case 0xc8: case 0xcc: case 0xd0:
        if (!local_slot(op, bytes)) {
            metal.why = "store to a buffer";
            return;
        }
        for (unsigned k = 0; k < bytes / 4; k++) {
            if (op->ls.mask >> k & 1) {
                put(t, "own[%d] = r[%d]; ", op->ls.offset / 4 + k,
                    (26 + (op->ls.reg & 1)) * 4 + (op->ls.swizzle >> (2 * k) & 3));
            }
        }
        put(t, "\n");
        return;
    case 0xa0: case 0xa1: case 0xa4: case 0xa5: case 0xa8: case 0xac: case 0xb0: {
        unsigned ubo = op->ls.arg_comp | op->ls.arg_reg << 2 | op->ls.toggle << 5 |
                       op->ls.index_format << 6;

        if (ubo >= MIN(d->ubo_count, MAX_UBOS) || bytes < 4) {
            metal.why = "uniform buffer";
            return;
        }
        put(t, "{ uint v[4] = { 0 }, at = %d", op->ls.offset);
        if (op->ls.index_reg != 7) {
            put(t, " + (r[%d] << %d)", (26 + (op->ls.index_reg & 1)) * 4 + op->ls.index_comp,
                op->ls.index_shift);
        }
        put(t, "; ");
        for (unsigned k = 0; k < bytes / 4; k++) {
            put(t, "v[%d] = ubo_word(e, a, %d, at + %d); ", k, ubo, k * 4);
        }
        break;
    }
    case 0x98: case 0x99: case 0x9a: case 0x9b: {
        const MaliAttr *a = n < d->varying_count && d->varying[n].type ? &d->varying[n] : NULL;
        int modifier = op->ls.offset & 7;

        put(t, "{ float4 f = 0; uint v[4] = { 0 }; ");
        if (op->ls.index_reg != 7 || (a && a->type >= 33 && a->type != 37 && a->type != 38)) {
            metal.why = "varying";
            return;
        }
        if (a && a->type == 37) {
            put(t, "f = float4(p.x, p.y, p.z, p.w); ");
        } else if (a && a->type == 38) {
            put(t, "f.x = F(uint(t.front)); ");
        } else if (a) {
            if (n >= 32) {
                metal.why = "varying";
                return;
            }
            t->varyings |= 1u << n;
            /* The list of those in use comes later; its place is known from the bits. */
            put(t, "f = varying(e, a, t, in.tri, slot%d, p, %d); ", n, op->ls.offset >> 3 & 1);
        }
        if (modifier) {
            for (int c = 0; c < modifier; c++) {
                put(t, "f[%d] /= f[%d]; ", c, modifier);
            }
            put(t, "f[%d] = 1; ", modifier);
        }
        if ((op->ls.code & 3) == 1) {
            put(t, "v[0] = to_half(f.x) | to_half(f.y) << 16; "
                   "v[1] = to_half(f.z) | to_half(f.w) << 16; ");
        } else {
            put(t, "for (int c = 0; c < 4; c++) { v[c] = U(f[c]); } ");
        }
        break;
    }
    case 0x9e:
        if (n != 96 && n != 97) {
            metal.why = "special register";
            return;
        }
        put(t, "{ uint v[4] = { 0 }; %s", n == 96 ? "v[0] = !simd_is_helper_thread(); " : "");
        break;
    case 0x11: case 0x12: case 0x13:
        put(t, "{ uint v[4]; for (int c = 0; c < 4; c++) { v[c] = U(F(r[%s + c]) / F(r[%s + %d])); } ",
            in, in, op->ls.code - 0x10);
        break;
    default:
        metal.why = "load or store operation";
        return;
    }
    ls_result(t, op);
}

static char *tex_in(int reg, bool full, bool upper, int c)
{
    return full ? g_strdup_printf("r[%d]", (32 + reg) * 4 + c) :
           g_strdup_printf("U(H(r[%d], %d))", (32 + reg) * 4 + c / 2 + 2 * upper, c & 1);
}

static void emit_tex(Emit *t, const Op *op)
{
    const MaliDraw *d = &t->draw->d;
    const MaliTexture *x;
    const MaliSampler *s;
    g_autofree char *in[4] = { NULL };
    int n = op->tex.texture, bits;

    for (int c = 0; c < 4; c++) {
        in[c] = tex_in(op->tex.in, op->tex.in_full, op->tex.in_upper,
                       op->tex.in_swizzle >> (2 * c) & 3);
    }
    if (op->tex.op == 13) {
        put(t, "{ float4 v = %s(float4(F(%s), F(%s), F(%s), F(%s))); ",
            op->tex.mode == 0 ? "dfdx" : "dfdy", in[0], in[1], in[2], in[3]);
        goto result;
    }
    if (op->tex.texture_reg || op->tex.sampler_reg || n >= MIN(d->texture_count, MAX_TEX) ||
        op->tex.sampler >= d->sampler_count) {
        metal.why = "texture operation";
        return;
    }
    x = &d->texture[n];
    s = &d->sampler[op->tex.sampler];
    bits = 8 << (x->format.index & 7) >> 3;
    put(t, "{ float4 v = 0; ");
    if (x->surface) {
        if (x->dim != 2 || x->layers != 1 || x->samples != 1 || x->format.index >> 5 != 5 ||
            bits != 8 || x->format.bytes == 3 || op->tex.has_offset || op->tex.mode == 5 ||
            op->tex.mode == 6 || op->tex.mode >= 8) {
            metal.why = "texture format or mode";
            return;
        }
        put(t, "const T x = { %d, %d, %d, %d, int4(%d, %d, %d, %d), %d, %d, %d, %d, %d, %d, "
               "F(0x%xu), F(0x%xu), F(0x%xu), float4(F(0x%xu), F(0x%xu), F(0x%xu), F(0x%xu)) }; ",
            x->levels, x->layout, x->format.bytes, x->format.srgb, x->format.order[0],
            x->format.order[1], x->format.order[2], x->format.order[3], s->wrap[0], s->wrap[1],
            s->normalized, s->mag_nearest, s->min_nearest, s->mipmap, *(uint32_t *)&s->bias,
            *(uint32_t *)&s->min_lod, *(uint32_t *)&s->max_lod, *(uint32_t *)&s->border[0],
            *(uint32_t *)&s->border[1], *(uint32_t *)&s->border[2], *(uint32_t *)&s->border[3]);
        if (op->tex.op == 4) {
            g_autofree char *level = g_strdup_printf("%d", (int)op->tex.bias);

            if (op->tex.lod_reg) {
                int l = op->tex.lod;

                if (!(l & 1)) {
                    metal.why = "fetch with a half-size level";
                    return;
                }
                g_free(level);
                level = tex_in(l >> 1 & 1, true, false, l >> 3 & 3);
            }
            put(t, "v = fetch(e, x, a.tex[%d], int2(%s, %s), %s); ", n, in[0], in[1], level);
        } else {
            put(t, "float2 uv = float2(F(%s), F(%s)); float lod = 0; ", in[0], in[1]);
            if (op->tex.op == 1 && (x->levels > 1 || s->mag_nearest != s->min_nearest)) {
                put(t, "{ float2 size = %d ? float2(e.arena[a.tex[%d]], e.arena[a.tex[%d] + 1]) : 1; "
                    "lod = lod_of(dfdx(uv) * size, dfdy(uv) * size); } ", s->normalized, n, n);
            }
            if (op->tex.lod_reg) {
                int l = op->tex.lod;
                g_autofree char *lod = tex_in(l >> 1 & 1, l & 1, l >> 2 & 1, l >> 3 & 3);

                put(t, "lod += F(%s); ", lod);
            } else {
                put(t, "lod += %a; ", op->tex.bias);
            }
            put(t, "v = sample(e, x, a.tex[%d], uv, lod); ", n);
        }
    }
result:
    for (int c = 0; c < 4; c++) {
        int from = op->tex.swizzle >> (2 * c) & 3, reg = (28 + op->tex.out) * 4;

        if (!(op->tex.mask >> c & 1)) {
            continue;
        }
        if (op->tex.out_full) {
            put(t, "r[%d] = U(outmod(v[%d], %d)); ", reg + c, from, op->tex.outmod);
        } else {
            int half = c + 4 * op->tex.out_upper;

            put(t, "r[%d] = to_half(outmod(v[%d], %d)) << %d | (r[%d] & 0x%xu); ", reg + half / 2,
                from, op->tex.outmod, half % 2 * 16, reg + half / 2,
                half % 2 ? 0xffffu : 0xffff0000u);
        }
    }
    put(t, "}\n");
}

/* One bundle. Where it goes next is left in pc if the shader has branches. */
static void emit_bundle(Emit *t, const Bundle *b, bool straight)
{
    int open = 0;

    for (unsigned k = 0; k < b->count; k++) {
        const Op *op = &b->op[k];
        const char *when;

        switch (op->unit) {
        case UNIT_ALU: emit_alu(t, op); continue;
        case UNIT_LS: emit_ls(t, op); continue;
        case UNIT_TEX: emit_tex(t, op); continue;
        case UNIT_NONE: continue;
        }
        when = op->br.cond == 3 ? "true" : op->br.cond == 2 ? "r[127] != 0" : "r[127] == 0";
        switch (op->br.kind) {
        case 4:
            put(t, "killed = killed || %s;\n", when);
            break;
        case 7:
            put(t, "if (%s%s) { wrote = true; out = float4(F(r[0]), F(r[1]), F(r[2]), F(r[3])); }\n",
                when, op->br.names_target ? " && r[6] != 255 && (r[6] >> 8 & 255) == 0" : "");
            break;
        case 1: case 2:
            put(t, "if (%s) { pc = %d; } else {\n", when, op->br.target == END ? -1 : op->br.target);
            open++;
            break;
        }
    }
    if (!straight) {
        put(t, "pc = %d;\n", b->next == END ? -1 : b->next);
    }
    while (open--) {
        put(t, "}\n");
    }
}

static int by_address(const void *a, const void *b, void *all)
{
    return (int)((const Bundle *)all)[*(const int *)a].at - (int)((const Bundle *)all)[*(const int *)b].at;
}

/* The Metal source for a draw, or NULL. */
static char *translate(const Frame *f, const FragDraw *d, uint32_t *varyings)
{
    const GArray *bundles = d->d.shader->bundles;
    const Bundle *all = (const Bundle *)bundles->data;
    const Target *target = &f->target[0];
    const Blend *b = &d->blend[0];
    g_autofree int *order = g_new(int, bundles->len);
    g_autofree bool *leader = g_new0(bool, bundles->len);
    Emit body = { .s = g_string_new(NULL), .draw = d };
    GString *s = g_string_new(NULL);
    bool branches = false, loops = false;
    static const uint8_t bits[7][4] = {
        { 0 }, { 8, 8, 8, 8 }, { 10, 10, 10, 2 }, { 10, 10, 10, 2 }, { 4, 4, 4, 4 }, { 5, 6, 5, 2 },
        { 5, 5, 5, 1 },
    };

    for (int n = 0; n < (int)bundles->len; n++) {
        order[n] = n;
        for (unsigned k = 0; k < all[n].count; k++) {
            const Op *op = &all[n].op[k];

            if (op->unit == UNIT_BRANCH && (op->br.kind == 1 || op->br.kind == 2)) {
                branches = true;
                if (op->br.target != END) {
                    leader[op->br.target] = true;
                    loops |= all[op->br.target].at <= all[n].at;
                }
                if (all[n].next != END) {
                    leader[all[n].next] = true;
                }
            }
        }
    }
    g_qsort_with_data(order, bundles->len, sizeof(int), by_address, (void *)all);
    leader[0] = true;
    for (int k = 0; k < (int)bundles->len; k++) {
        int n = order[k];

        if (branches && leader[n]) {
            put(&body, "%sif (pc == %d) {\n", k ? "}\n" : "", n);
        }
        emit_bundle(&body, &all[n], !branches);
    }
    if (branches) {
        put(&body, "}\n");
    }

    for (int n = 0, slot = 0; n < 32; n++) {
        if (body.varyings >> n & 1) {
            g_string_append_printf(s, "constant uint slot%d = %d;\n", n, slot++);
        }
    }
    g_string_append_printf(s,
        "fragment Out fs(V in [[stage_in]], float4 old [[color(0)]], uint touched [[color(1)]],\n"
        "    constant Args &a [[buffer(0)]], device const uint *arena [[buffer(1)]],\n"
        "    device const uint *pages [[buffer(2)]], device const uint *ram [[buffer(3)]],\n"
        "    device const Tri *tris [[buffer(4)]])\n{\n"
        "Env e = { arena, pages, ram };\n"
        "device const Tri &t = tris[in.tri];\n"
        "At p = place(t, a, in.pos.xy);\n"
        "uint r[136] = { 0 }, own[256] = { 0 };\n"
        "bool killed = false, wrote = false;\n"
        "float4 out = 0;\nint pc = 0;\n");
    if (d->misc >> 28 & 1) {
        g_string_append(s, "killed = p.z < a.min_z;\n");
    }
    if (d->misc >> 29 & 1) {
        g_string_append(s, "killed = killed || p.z > a.max_z;\n");
    }
    g_string_append(s, "p.z = fmin(fmax(p.z, a.min_z), a.max_z);\n");
    for (unsigned n = 0; n < MIN(d->d.uniform_count, 24); n++) {
        for (int c = 0; c < 4; c++) {
            g_string_append_printf(s, "r[%d] = arena[a.push + %d]; ", (23 - n) * 4 + c, n * 4 + c);
        }
    }
    g_string_append_printf(s, "\n%s%s%s", loops ? "while (pc >= 0) {\n" : "", body.s->str,
                           loops ? "}\n" : "");
    g_string_append_printf(s,
        "if (killed || !wrote) { return { old, touched }; }\n"
        "return { blend(0x%xu, F(0x%xu), %s, float4(%d, %d, %d, %d), %s, out, old), 1 };\n}\n",
        b->enable && target->write ? b->equation : 0, *(uint32_t *)&b->constant,
        b->opaque ? "true" : "false", (1 << bits[target->internal][0]) - 1,
        (1 << bits[target->internal][1]) - 1, (1 << bits[target->internal][2]) - 1,
        (1 << bits[target->internal][3]) - 1, target->srgb ? "true" : "false");
    g_string_free(body.s, true);
    *varyings = body.varyings;
    return g_string_free(s, false);
}

/* What the CPU hands over. */

static uint32_t arena(uint32_t words)
{
    uint32_t at = metal.arena_used;

    if ((at + words) * 4ULL > ARENA) {
        metal.why = "frame too large";
        return 0;
    }
    metal.arena_used += words;
    return at;
}

static uint32_t *words(void)
{
    return metal.arena.contents;
}

/* Makes a range reachable: its first word in the page list, and the offset in that page. */
static void add_surface(MaliMem *m, uint32_t at, uint64_t va, uint64_t size, int access)
{
    uint32_t *pages = metal.pages.contents;
    uint64_t total, end = va + size;
    uint8_t *ram = mali_ram(m, &total);

    words()[at] = metal.pages_used;
    words()[at + 1] = va & 0xfff;
    if ((metal.pages_used + size / 4096 + 2) * 4 > PAGES) {
        metal.why = "frame too large";
        return;
    }
    for (uint64_t p = va & ~0xfffULL; p < end; p += 4096) {
        pages[metal.pages_used++] = (mali_ptr(m, p, access) - ram) >> 12;
    }
}

static void add_texture(MaliMem *m, const MaliTexture *t, uint32_t at)
{
    words()[at] = t->w;
    words()[at + 1] = t->h;
    for (uint32_t l = 0; l < t->levels; l++) {
        const MaliSurface *s = &t->surface[l];
        uint32_t w = MAX(t->w >> l, 1), h = MAX(t->h >> l, 1), rows = (h + 15) / 16;
        uint64_t size;

        switch (t->layout) {
        case 1: size = (uint64_t)(rows - 1) * s->row + (w + 15) / 16 * 256 * t->format.bytes; break;
        case 2: size = (uint64_t)(h - 1) * s->row + w * t->format.bytes; break;
        default: {
            /* The blocks are in order behind the headers; any header tells where. */
            uint32_t n = 0, offset = 0, count = rows * (s->row / 16);

            size = count * 16;
            for (n = 0; n < count && !offset; n++) {
                mali_read(m, s->ptr + n * 16, &offset, 4);
            }
            if (offset) {
                size = offset + (uint64_t)(count - n + 1) * 256 * t->format.bytes;
            }
        }
        }
        if (s->row <= 0) {
            metal.why = "upside-down texture";
            return;
        }
        words()[at + 2 + l * 3 + 2] = s->row;
        add_surface(m, at + 2 + l * 3, s->ptr, size, MALI_READ);
    }
}

static void add_batch(const Frame *f, Batch *b)
{
    const FragDraw *d = b->draw;
    const Triangle *tri = &g_array_index(f->triangles, Triangle, b->first);
    uint32_t varyings = 0, count, at;
    Args *a;

    b->source = translate(f, d, &varyings);
    b->args = QEMU_ALIGN_UP(arena(sizeof(Args) / 4 + 8), 8);
    a = (Args *)(words() + b->args);
    *a = (Args) { .width = f->width, .height = f->height, .min_z = d->min_z, .max_z = d->max_z };
    if (metal.why) {
        return;
    }

    a->push = arena(d->d.uniform_count * 4);
    if (d->d.uniform_count) {
        mali_read(f->m, d->d.push, words() + a->push, d->d.uniform_count * 16);
    }
    for (unsigned n = 0; n < MIN(d->d.ubo_count, MAX_UBOS); n++) {
        uint64_t desc;

        mali_read(f->m, d->d.ubos + n * 8, &desc, 8);
        a->ubo_size[n] = desc ? ((desc & 0xfff) + 1) * 16 : 0;
        a->ubo[n] = arena(a->ubo_size[n] / 4);
        if (metal.why) {
            return;
        }
        mali_read(f->m, desc >> 12 << 4, words() + a->ubo[n], a->ubo_size[n]);
    }
    for (unsigned n = 0; n < MIN(d->d.texture_count, MAX_TEX); n++) {
        if (d->d.texture[n].surface) {
            a->tex[n] = arena(2 + 3 * d->d.texture[n].levels);
            if (metal.why) {
                return;
            }
            add_texture(f->m, &d->d.texture[n], a->tex[n]);
        }
    }

    count = ctpop32(varyings);
    a->vary_count = count;
    a->vary = at = arena(b->count * count * 12);
    if (metal.why) {
        return;
    }
    for (uint32_t k = 0; k < b->count; k++) {
        for (int n = 0; n < 32; n++) {
            const MaliAttr *v = &d->d.varying[n];

            if (!(varyings >> n & 1)) {
                continue;
            }
            for (int c = 0; c < 3; c++, at += 4) {
                uint64_t from = (uint64_t)v->stride * tri[k].vertex[c] + v->offset;
                uint8_t raw[32];
                float value[4] = { 0 };

                if (from + v->format.bytes <= v->size) {
                    mali_read(f->m, v->base + from, raw, v->format.bytes);
                    mali_unpack(&v->format, raw, value);
                }
                memcpy(words() + at, value, 16);
            }
        }
    }
}

static const char *unsupported(const Frame *f)
{
    const Target *t = &f->target[0];

    if (f->targets != 1 || t->raw || !t->write || t->bytes != 4 || t->format != 19) {
        return "render target";
    }
    if (t->surface.row <= 0) {
        return "upside-down target";
    }
    if (f->z.write || f->s.write) {
        return "depth or stencil kept";
    }
    for (int n = 0; n < (int)f->triangles->len; n++) {
        const FragDraw *d = g_array_index(f->triangles, Triangle, n).draw;

        if (!d->d.shader || (d->blend[0].shader && d->blend[0].enable)) {
            return "draw without a shader, or a blend shader";
        }
        if ((d->misc >> 24 & 7) != 7 || (d->misc >> 27 & 1) || (d->stencil_misc >> 16 & 1)) {
            return "depth or stencil test";
        }
        if ((d->stencil_misc >> 21 & 7) != 7 || (d->occlusion && (d->flags >> 3 & 3))) {
            return "alpha test or occlusion counter";
        }
    }
    return NULL;
}

/* The Metal side. No fault can be taken from here on, so objects are safe. */

static bool start(MaliMem *m)
{
    uint64_t size;
    uint8_t *ram = mali_ram(m, &size);
    MTLCompileOptions *options = [MTLCompileOptions new];
    NSError *error = nil;
    id<MTLLibrary> library;

    metal.device = MTLCreateSystemDefaultDevice();
    metal.queue = [metal.device newCommandQueue];
    metal.ram = [metal.device newBufferWithBytesNoCopy:ram length:size
                 options:MTLResourceStorageModeShared deallocator:nil];
    metal.arena = [metal.device newBufferWithLength:ARENA options:MTLResourceStorageModeShared];
    metal.pages = [metal.device newBufferWithLength:PAGES options:MTLResourceStorageModeShared];
    metal.pipelines = [NSMutableDictionary new];
    if (!metal.ram || !metal.arena || !metal.pages) {
        qemu_log("mali: Metal cannot reach the guest's memory\n");
        return false;
    }
    options.mathMode = MTLMathModeSafe;
    library = [metal.device newLibraryWithSource:@(msl_common) options:options error:&error];
    if (library) {
        metal.store = [metal.device newComputePipelineStateWithFunction:
                       [library newFunctionWithName:@"store"] error:&error];
    }
    if (!metal.store) {
        qemu_log("mali: Metal: %s\n", error.localizedDescription.UTF8String);
        return false;
    }
    return true;
}

static id<MTLRenderPipelineState> pipeline(const char *source)
{
    NSString *key = @(source);
    id found = metal.pipelines[key];
    MTLCompileOptions *options;
    MTLRenderPipelineDescriptor *d;
    NSError *error = nil;
    id<MTLLibrary> library;

    if (found) {
        return found == NSNull.null ? nil : found;
    }
    options = [[MTLCompileOptions new] autorelease];
    options.mathMode = MTLMathModeSafe;
    library = [[metal.device newLibraryWithSource:[@(msl_common) stringByAppendingString:key]
                options:options error:&error] autorelease];
    if (library) {
        d = [[MTLRenderPipelineDescriptor new] autorelease];
        d.vertexFunction = [[library newFunctionWithName:@"vs"] autorelease];
        d.fragmentFunction = [[library newFunctionWithName:@"fs"] autorelease];
        d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA32Float;
        d.colorAttachments[1].pixelFormat = MTLPixelFormatR8Uint;
        found = [[metal.device newRenderPipelineStateWithDescriptor:d error:&error] autorelease];
    }
    if (!found) {
        qemu_log("mali: Metal: %s\n%s", error.localizedDescription.UTF8String, source);
    }
    metal.pipelines[key] = found ?: NSNull.null;
    return found;
}

static id<MTLTexture> attachment(id<MTLTexture> old, MTLPixelFormat format, int w, int h)
{
    MTLTextureDescriptor *d;

    if (old && old.width == w && old.height == h) {
        return old;
    }
    [old release];
    d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h
         mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModePrivate;
    return [metal.device newTextureWithDescriptor:d];
}

static bool draw(const Frame *f, GArray *batches, uint32_t tris, uint32_t store)
{
    const Target *t = &f->target[0];
    MTLRenderPassDescriptor *pass;
    id<MTLCommandBuffer> commands;
    id<MTLRenderCommandEncoder> render;
    id<MTLComputeCommandEncoder> compute;

    for (int n = 0; n < (int)batches->len; n++) {
        Batch *b = &g_array_index(batches, Batch, n);

        b->pipeline = pipeline(b->source);
        if (!b->pipeline) {
            metal.why = "a shader that does not compile";
            return false;
        }
    }
    metal.color = attachment(metal.color, MTLPixelFormatRGBA32Float, f->width, f->height);
    metal.touched = attachment(metal.touched, MTLPixelFormatR8Uint, f->width, f->height);

    pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = metal.color;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor =
        MTLClearColorMake(*(float *)&t->clear[0], *(float *)&t->clear[1], *(float *)&t->clear[2],
                          *(float *)&t->clear[3]);
    pass.colorAttachments[1].texture = metal.touched;
    pass.colorAttachments[1].loadAction = MTLLoadActionClear;

    commands = [metal.queue commandBuffer];
    render = [commands renderCommandEncoderWithDescriptor:pass];
    [render setFragmentBuffer:metal.arena offset:0 atIndex:1];
    [render setFragmentBuffer:metal.pages offset:0 atIndex:2];
    [render setFragmentBuffer:metal.ram offset:0 atIndex:3];
    [render setCullMode:MTLCullModeNone];
    for (int n = 0; n < (int)batches->len; n++) {
        Batch *b = &g_array_index(batches, Batch, n);
        int x0 = MAX(b->draw->x0, f->x0), y0 = MAX(b->draw->y0, f->y0);
        int x1 = MIN(b->draw->x1, f->x1), y1 = MIN(b->draw->y1, f->y1);

        if (x0 > x1 || y0 > y1) {
            continue;
        }
        [render setScissorRect:(MTLScissorRect) { x0, y0, x1 - x0 + 1, y1 - y0 + 1 }];
        [render setRenderPipelineState:b->pipeline];
        [render setVertexBuffer:metal.arena offset:b->args * 4 atIndex:0];
        [render setFragmentBuffer:metal.arena offset:b->args * 4 atIndex:0];
        [render setVertexBuffer:metal.arena offset:tris * 4 + b->first * sizeof(Tri) atIndex:4];
        [render setFragmentBuffer:metal.arena offset:tris * 4 + b->first * sizeof(Tri) atIndex:4];
        [render drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:b->count * 3];
    }
    [render endEncoding];

    compute = [commands computeCommandEncoder];
    [compute setComputePipelineState:metal.store];
    [compute setBuffer:metal.arena offset:store * 4 atIndex:0];
    [compute setBuffer:metal.arena offset:0 atIndex:1];
    [compute setBuffer:metal.pages offset:0 atIndex:2];
    [compute setBuffer:metal.ram offset:0 atIndex:3];
    [compute setTexture:metal.color atIndex:0];
    [compute setTexture:metal.touched atIndex:1];
    [compute dispatchThreads:MTLSizeMake((f->width + 15) / 16, (f->height + 15) / 16, 1)
       threadsPerThreadgroup:MTLSizeMake(8, 4, 1)];
    [compute endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    if (commands.error) {
        qemu_log("mali: Metal: %s\n", commands.error.localizedDescription.UTF8String);
        metal.why = "Metal error";
        return false;
    }
    return true;
}

bool mali_metal_render(const Frame *f)
{
    const Target *t = &f->target[0];
    static GArray *batches;
    static const char *told[32];
    uint32_t tris, store, tiles;
    Store *s;
    Tri *out;
    uint64_t size;

    if (!mali_use_metal) {
        return false;
    }
    if (!metal.tried) {
        metal.tried = true;
        metal.ready = start(f->m);
        batches = g_array_new(false, true, sizeof(Batch));
    }
    if (!metal.ready || (f->x1 - f->x0 + 1) * (f->y1 - f->y0 + 1) < SMALL) {
        return false;
    }
    metal.why = unsupported(f);
    if (metal.why) {
        goto out;
    }
    metal.arena_used = metal.pages_used = 0;
    for (int n = 0; n < (int)batches->len; n++) {
        g_free(g_array_index(batches, Batch, n).source);
    }
    g_array_set_size(batches, 0);

    tris = arena(f->triangles->len * sizeof(Tri) / 4);
    if (metal.why) {
        goto out;
    }
    out = (Tri *)(words() + tris);
    for (int n = 0; n < (int)f->triangles->len; n++) {
        const Triangle *p = &g_array_index(f->triangles, Triangle, n);
        Batch *last = batches->len ? &g_array_index(batches, Batch, batches->len - 1) : NULL;

        for (int k = 0; k < 3; k++) {
            out[n].x[k] = p->x[k];
            out[n].y[k] = p->y[k];
            out[n].z[k] = p->z[k];
            out[n].w[k] = p->w[k];
        }
        out[n].area = fabs((double)((p->x[1] - p->x[0]) * (p->y[2] - p->y[0]) -
                                    (p->x[2] - p->x[0]) * (p->y[1] - p->y[0])));
        out[n].sign = p->negative ? -1 : 1;
        out[n].flat = p->flat;
        out[n].front = p->front;
        if (last && last->draw == p->draw) {
            last->count++;
        } else {
            Batch b = { .draw = p->draw, .first = n, .count = 1 };

            g_array_append_val(batches, b);
        }
    }
    for (int n = 0; n < (int)batches->len && !metal.why; n++) {
        add_batch(f, &g_array_index(batches, Batch, n));
    }
    store = QEMU_ALIGN_UP(arena(sizeof(Store) / 4 + 8), 8);
    tiles = arena(f->bins_x * f->bins_y);
    if (metal.why) {
        goto out;
    }
    for (int n = 0; n < f->bins_x * f->bins_y; n++) {
        words()[tiles + n] = mali_tile_enabled(f, f->m, n % f->bins_x * TILE, n / f->bins_x * TILE);
    }
    s = (Store *)(words() + store);
    *s = (Store) {
        .width = f->width, .height = f->height, .x0 = f->x0, .y0 = f->y0, .x1 = f->x1, .y1 = f->y1,
        .layout = t->layout, .row = t->surface.row, .clean = t->clean, .srgb = t->srgb,
        .swizzle = t->swizzle, .tiles = tiles, .tiles_x = f->bins_x, .surface = arena(2),
        .body = arena(2), .offset = t->body - t->surface.ptr,
    };
    size = (f->height + 15) / 16 * (uint64_t)(t->layout == 2 ? t->surface.row * 16 :
                                              t->surface.row);
    if (t->layout == 2) {
        size = (f->height - 1) * (uint64_t)t->surface.row + f->width * 4;
    }
    add_surface(f->m, s->surface, t->surface.ptr, size, MALI_WRITE);
    if (t->layout == 12) {
        add_surface(f->m, s->body, t->body,
                    (f->height + 15) / 16 * (uint64_t)(t->surface.row / 16) * 1024, MALI_WRITE);
    }
    if (metal.why) {
        goto out;
    }
    @autoreleasepool {
        if (draw(f, batches, tris, store)) {
            return true;
        }
    }
out:
    for (int n = 0; n < ARRAY_SIZE(told); n++) {        /* each reason once */
        if (told[n] == metal.why) {
            break;
        } else if (!told[n]) {
            told[n] = metal.why;
            qemu_log_mask(LOG_UNIMP, "mali: not on Metal: %s\n", metal.why);
            break;
        }
    }
    return false;
}
