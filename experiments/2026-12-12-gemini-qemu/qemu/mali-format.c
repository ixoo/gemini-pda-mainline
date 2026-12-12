/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Mali-T880 pixel formats, surface layouts and texture sampling.
 *
 * Compressed texture formats are not here, and the GPU's feature registers say so. AFBC
 * surfaces only ever pass between GPU jobs, so this model writes every block uncompressed
 * and in its own pixel order: the headers are valid, the bodies are not the hardware's.
 */
#include "qemu/osdep.h"
#include <math.h>
#include "mali.h"

#define N       MALI_LANES
#define EACH    for (int i = 0; i < N; i++)

enum { SNORM, UINT, UNORM, SINT };

MaliFormat mali_format(MaliMem *m, uint32_t pixel)
{
    MaliFormat f = { .index = pixel >> 12 & 0xff, .srgb = pixel >> 20 & 1 };

    for (int c = 0; c < 4; c++) {
        f.order[c] = pixel >> (3 * c) & 7;
    }
    switch (f.index) {
    case 64: case 65: f.bytes = 2; break;
    case 67: case 69: case 71: case 73: case 77: case 89: case 91: f.bytes = 4; break;
    case 79: f.bytes = 8; break;
    case 81 ... 84: f.bytes = (f.index - 80) * 4; break;
    case 94: f.bytes = 16; break;           /* a position, on the rasteriser's grid */
    case 95: f.bytes = 0; break;
    case 96 ... 223: {
        unsigned bits = (f.index >> 3 & 3) + 1;

        switch (f.index & 7) {
        case 7:
            bits *= f.index >> 5 == 4 ? 64 : f.index >> 5 == 5 ? 32 : 16;
            if (f.index >> 5 != 4 && f.index >> 5 != 3) {
                break;
            }
            /* fall through */
        case 6:
            mali_fault(m, MALI_INVALID_ENC, "pixel format %d", f.index);
        default:
            bits <<= f.index & 7;
            break;
        }
        f.bytes = (bits + 7) / 8;
        break;
    }
    default:
        mali_fault(m, MALI_INVALID_ENC, "pixel format %d", f.index);
    }
    return f;
}

bool mali_format_is_int(const MaliFormat *f)
{
    int i = f->index;

    return i == 71 || i == 73 ||
           (i >= 96 && (i >> 5 == 4 || i >> 5 == 6) && (i & 7) != 7);
}

static float from_srgb(uint8_t v)
{
    static float table[256];

    if (unlikely(!table[255])) {
        for (int i = 0; i < 256; i++) {
            float x = i / 255.0f;

            table[i] = x <= 0.04045f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f);
        }
    }
    return table[v];
}

float mali_to_srgb(float x)
{
    x = fminf(fmaxf(x, 0.0f), 1.0f);
    return x <= 0.0031308f ? x * 12.92f : 1.055f * powf(x, 1 / 2.4f) - 0.055f;
}

static float small_float(uint32_t v, int mantissa)
{
    int e = v >> mantissa & 31;
    float m = (v & ((1 << mantissa) - 1)) / (float)(1 << mantissa);

    return e == 31 ? (m ? NAN : INFINITY) : e ? ldexpf(1 + m, e - 15) : ldexpf(m, -14);
}

static uint32_t to_small_float(float x, int mantissa)
{
    int e;
    uint32_t v;

    if (isnan(x)) {
        return (31 << mantissa) | 1;
    }
    if (x <= 0) {
        return 0;
    }
    if (isinf(x)) {
        return 31 << mantissa;
    }
    x = frexpf(x, &e) * 2;
    e += 14;
    if (e <= 0) {
        return (uint32_t)ldexpf(x, mantissa + e - 1);
    }
    v = (e << mantissa) + (uint32_t)((x - 1) * (1 << mantissa));
    return MIN(v, (31u << mantissa) - 1);
}

typedef union Word {
    float f;
    uint32_t u;
    int32_t i;
} Word;

static void unpack_raw(const MaliFormat *f, const uint8_t *p, Word v[4])
{
    uint32_t w = 0;
    int i = f->index, channels, kind, bits;

    if (f->bytes <= 4) {
        memcpy(&w, p, f->bytes);
    }
    switch (i) {
    case 64:
        v[0].f = (w & 31) / 31.0f;
        v[1].f = (w >> 5 & 63) / 63.0f;
        v[2].f = (w >> 11) / 31.0f;
        return;
    case 65:
        v[0].f = (w & 31) / 31.0f;
        v[1].f = (w >> 5 & 31) / 31.0f;
        v[2].f = (w >> 10 & 31) / 31.0f;
        v[3].f = w >> 15;
        return;
    case 67: case 71: case 69: case 73:
        for (int c = 0; c < 4; c++) {
            int n = c < 3 ? 10 : 2;
            uint32_t x = w >> (10 * c) & ((1 << n) - 1);
            int32_t s = (int32_t)(x << (32 - n)) >> (32 - n);

            if (i == 67) {
                v[c].f = x / (float)((1 << n) - 1);
            } else if (i == 71) {
                v[c].u = x;
            } else if (i == 73) {
                v[c].i = s;
            } else {
                v[c].f = fmaxf(s / (float)((1 << (n - 1)) - 1), -1);
            }
        }
        return;
    case 77:                                /* 24 bits of depth */
        v[0].f = (w & 0xffffff) / 16777215.0f;
        return;
    case 79:
        memcpy(&v[0], p, 4);
        return;
    case 89:
        v[0].f = small_float(w & 0x7ff, 6);
        v[1].f = small_float(w >> 11 & 0x7ff, 6);
        v[2].f = small_float(w >> 22, 5);
        return;
    case 91:
        for (int c = 0; c < 3; c++) {
            v[c].f = ldexpf(w >> (9 * c) & 511, (int)(w >> 27) - 24);
        }
        return;
    case 81 ... 84:
        memcpy(v, p, f->bytes);
        for (int c = 0; c < i - 80; c++) {
            v[c].f = v[c].i / 65536.0f;
        }
        return;
    case 94:
        memcpy(v, p, 16);
        return;
    case 95:
        return;
    }
    channels = (i >> 3 & 3) + 1;
    kind = (i >> 5) - 3;
    if ((i & 7) == 7) {
        if (kind == UNORM) {
            memcpy(v, p, 4 * channels);
        } else {
            for (int c = 0; c < channels; c++) {
                _Float16 h;

                memcpy(&h, p + 2 * c, 2);
                v[c].f = h;
            }
        }
        return;
    }
    bits = 1 << (i & 7);
    for (int c = 0; c < channels; c++) {
        uint32_t x = 0;
        int32_t s;

        if (bits >= 8) {
            memcpy(&x, p + c * bits / 8, bits / 8);
        } else {
            x = w >> (c * bits) & ((1 << bits) - 1);
        }
        s = (int32_t)(x << (32 - bits)) >> (32 - bits);
        switch (kind) {
        case UINT: v[c].u = x; break;
        case SINT: v[c].i = s; break;
        case UNORM: v[c].f = x / (float)(bits == 32 ? UINT32_MAX : (1u << bits) - 1); break;
        case SNORM: v[c].f = fmaxf(s / (float)((1u << (bits - 1)) - 1), -1); break;
        }
    }
}

void mali_unpack(const MaliFormat *f, const uint8_t *p, float out[4])
{
    Word v[6] = { 0 }, r[4];

    if (mali_format_is_int(f)) {
        v[5].u = 1;
    } else {
        v[5].f = 1;
    }
    if (f->index == 187 && !f->srgb) {              /* RGBA8, by far the most common */
        for (int c = 0; c < 4; c++) {
            v[c].f = p[c] * (1 / 255.0f);
        }
    } else if (f->index == 187 || f->index == 163) {
        for (int c = 0; c < f->bytes; c++) {
            v[c].f = f->srgb && c < 3 ? from_srgb(p[c]) : p[c] / 255.0f;
        }
    } else {
        unpack_raw(f, p, v);
        if (f->srgb) {
            for (int c = 0; c < 3; c++) {
                v[c].f = from_srgb(lrintf(v[c].f * 255));
            }
        }
    }
    for (int c = 0; c < 4; c++) {
        r[c] = v[f->order[c]];
    }
    memcpy(out, r, sizeof(r));
}

/* The reverse, for stores: in is RGBA, floats or integers as they are. */
void mali_pack(const MaliFormat *f, uint8_t *p, const uint32_t in[4], bool from_float)
{
    Word v[4] = { 0 };
    uint32_t w = 0;
    int i = f->index, channels, kind, bits;

    for (int c = 0; c < 4; c++) {
        if (f->order[c] < 4) {
            v[f->order[c]].u = in[c];
        }
    }
    switch (i) {
    case 64:
        w = (uint32_t)lrintf(fminf(fmaxf(v[0].f, 0), 1) * 31) |
            (uint32_t)lrintf(fminf(fmaxf(v[1].f, 0), 1) * 63) << 5 |
            (uint32_t)lrintf(fminf(fmaxf(v[2].f, 0), 1) * 31) << 11;
        memcpy(p, &w, 2);
        return;
    case 67:
        for (int c = 0; c < 4; c++) {
            w |= (uint32_t)lrintf(fminf(fmaxf(v[c].f, 0), 1) * (c < 3 ? 1023 : 3)) << (10 * c);
        }
        memcpy(p, &w, 4);
        return;
    case 89:
        w = to_small_float(v[0].f, 6) | to_small_float(v[1].f, 6) << 11 |
            to_small_float(v[2].f, 5) << 22;
        memcpy(p, &w, 4);
        return;
    case 94:
        memcpy(p, v, 16);
        return;
    }
    if (i < 96) {
        memset(p, 0, f->bytes);
        return;
    }
    channels = (i >> 3 & 3) + 1;
    kind = (i >> 5) - 3;
    if ((i & 7) == 7) {
        for (int c = 0; c < channels; c++) {
            _Float16 h = v[c].f;

            if (kind == UNORM) {
                memcpy(p + 4 * c, &v[c], 4);
            } else {
                memcpy(p + 2 * c, &h, 2);
            }
        }
        return;
    }
    bits = 1 << (i & 7);
    for (int c = 0; c < channels; c++) {
        uint32_t x = v[c].u;

        if (kind == UNORM) {
            double top = bits == 32 ? UINT32_MAX : (1u << bits) - 1;

            x = rint(fminf(fmaxf(v[c].f, 0), 1) * top);
        } else if (kind == SNORM) {
            x = (int32_t)rint(fminf(fmaxf(v[c].f, -1), 1) * (double)((1u << (bits - 1)) - 1));
        }
        if (bits >= 8) {
            memcpy(p + c * bits / 8, &x, bits / 8);
        } else {
            w |= (x & ((1 << bits) - 1)) << (c * bits);
            memcpy(p, &w, f->bytes);
        }
    }
}

/* Layouts. */

static const uint8_t spread_x[16] = {
    0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x14, 0x15, 0x40, 0x41, 0x44, 0x45, 0x50, 0x51, 0x54, 0x55,
};

static uint8_t solid[16];                           /* what a block never written holds */

uint8_t *mali_texel(MaliMem *m, int layout, const MaliSurface *s, unsigned bytes, unsigned x,
                    unsigned y, int access)
{
    uint64_t at;

    switch (layout) {
    case 1:
        at = s->ptr + (int64_t)(y >> 4) * s->row +
             (((x >> 4) << 8) + (spread_x[x & 15] ^ spread_x[y & 15] * 3)) * (uint64_t)bytes;
        break;
    case 2:
        at = s->ptr + (int64_t)y * s->row + (uint64_t)x * bytes;
        break;
    default: {
        uint64_t header = s->ptr + (int64_t)(y >> 4) * s->row + (x >> 4) * 16;
        uint32_t offset = *(uint32_t *)mali_ptr(m, header, access == MALI_WRITE ? MALI_READ :
                                                                                 access);

        if (!offset) {
            return solid;
        }
        at = s->ptr + offset + ((y & 15) * 16 + (x & 15)) * (uint64_t)bytes;
    }
    }
    return mali_ptr(m, at, access);
}

/* Sampling. */

static void fetch(MaliExec *e, const MaliTexture *t, const MaliSurface *s, unsigned x, unsigned y,
                  float out[4])
{
    mali_unpack(&t->format, mali_texel(e->m, t->layout, s, t->format.bytes, x, y, MALI_READ), out);
}

/* A wrapped coordinate, or -1 for the border. */
static int wrap(int mode, int x, int size)
{
    switch (mode) {
    case 8:
        x %= size;
        return x < 0 ? x + size : x;
    case 11:
        return x < 0 || x >= size ? -1 : x;
    case 12:
        x %= 2 * size;
        x = x < 0 ? x + 2 * size : x;
        return x < size ? x : 2 * size - 1 - x;
    case 13: case 14: case 15:
        x = x < 0 ? -x - 1 : x;
        if (mode == 15 && x >= size) {
            return -1;
        }
        break;
    }
    return MIN(MAX(x, 0), size - 1);
}

static bool compare(int func, float a, float b)
{
    return ((func & 1) && a < b) || ((func & 2) && a == b) || ((func & 4) && a > b);
}

typedef struct Lookup {
    MaliExec *e;
    const MaliTexture *t;
    const MaliSampler *s;
    int layer, face;
    int offset[3];
    bool shadow;
    float ref;
    int gather;                             /* the component to gather, or -1 */
} Lookup;

static void texel(const Lookup *l, int level, int x, int y, int z, float out[4])
{
    const MaliTexture *t = l->t;
    int w = MAX(t->w >> level, 1), h = MAX(t->h >> level, 1), d = MAX(t->d >> level, 1);

    x = wrap(l->s->wrap[0], x, w);
    y = t->dim == 1 ? 0 : wrap(l->s->wrap[1], y, h);
    z = t->dim == 3 ? wrap(l->s->wrap[2], z, d) : 0;
    if (x < 0 || y < 0 || z < 0) {
        memcpy(out, l->s->border, 16);
    } else {
        int faces = t->dim == 0 ? 6 : 1;
        MaliSurface s = t->surface[((l->layer * t->levels + level) * faces + l->face) *
                                   t->samples];

        s.ptr += (int64_t)z * s.slice;
        fetch(l->e, t, &s, x, y, out);
    }
    if (l->shadow) {
        out[0] = out[1] = out[2] = compare(l->s->compare, out[0], l->ref);
        out[3] = 1;
    }
}

/* One level, filtered. Weights have 8 bits, as in the hardware's class. */
static void sample_level(const Lookup *l, int level, const float uvw[3], bool nearest,
                         float out[4])
{
    const MaliTexture *t = l->t;
    int size[3] = { MAX(t->w >> level, 1), MAX(t->h >> level, 1), MAX(t->d >> level, 1) };
    int at[3] = { 0 }, frac[3] = { 0 };
    int dims = t->dim == 0 ? 2 : t->dim;

    for (int k = 0; k < dims; k++) {
        float x = l->s->normalized ? uvw[k] * size[k] : uvw[k];

        x = isfinite(x) ? fminf(fmaxf(x, -4194304.0f), 4194304.0f) : 0;
        if (nearest && l->gather < 0) {
            at[k] = floorf(x);
        } else {
            int f = floorf(x * 256 - 128 + 0.5f);

            at[k] = f >> 8;
            frac[k] = f & 255;
        }
        at[k] += l->offset[k];
    }
    if (l->gather >= 0) {
        static const int8_t corner[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
        float v[4];

        for (int k = 0; k < 4; k++) {
            texel(l, level, at[0] + corner[k][0], at[1] + corner[k][1], at[2], v);
            out[k] = v[l->gather];
        }
        return;
    }
    memset(out, 0, 16);
    for (int k = 0; k < 1 << dims; k++) {
        int weight[3];
        float v[4], f;

        for (int n = 0; n < 3; n++) {
            weight[n] = k >> n & 1 ? frac[n] : 256 - frac[n];
        }
        if (!weight[0] || !weight[1] || !weight[2]) {
            continue;
        }
        texel(l, level, at[0] + (k & 1), at[1] + (k >> 1 & 1), at[2] + (k >> 2), v);
        if (weight[0] == 256 && weight[1] == 256 && weight[2] == 256) {
            memcpy(out, v, 16);
            return;
        }
        f = weight[0] * weight[1] * weight[2] * (1 / 16777216.0f);
        for (int c = 0; c < 4; c++) {
            out[c] += v[c] * f;
        }
    }
}

/*
 * sample_level() for the common case, an RGBA8 2D surface: the same arithmetic without the
 * general unpacking. Returns false at the edges, which need wrapping.
 */
static bool sample_rgba8(const Lookup *l, int level, const float uvw[3], bool nearest,
                         float out[4])
{
    const MaliTexture *t = l->t;
    const MaliSurface *s = &t->surface[l->layer * t->levels + level];
    int w = MAX(t->w >> level, 1), h = MAX(t->h >> level, 1), x, y, fx = 0, fy = 0;
    float u = l->s->normalized ? uvw[0] * w : uvw[0], v = l->s->normalized ? uvw[1] * h : uvw[1];
    float c[4] = { 0 }, raw[6];

    if (!(u >= 0 && u < w && v >= 0 && v < h)) {
        return false;
    }
    if (nearest) {
        x = u;
        y = v;
    } else {
        x = floorf(u * 256 - 128 + 0.5f);
        y = floorf(v * 256 - 128 + 0.5f);
        fx = x & 255;
        fy = y & 255;
        x >>= 8;
        y >>= 8;
    }
    if (x < 0 || y < 0 || x + !!fx >= w || y + !!fy >= h) {
        return false;
    }
    for (int k = 0; k < 4; k++) {
        int weight = (k & 1 ? fx : 256 - fx) * (k >> 1 ? fy : 256 - fy);
        const uint8_t *p;

        if (weight) {
            p = mali_texel(l->e->m, t->layout, s, 4, x + (k & 1), y + (k >> 1), MALI_READ);
            for (int n = 0; n < 4; n++) {
                c[n] += p[n] * (float)weight;
            }
        }
    }
    for (int n = 0; n < 4; n++) {
        raw[n] = c[n] * (1 / (255.0f * 65536));
    }
    raw[4] = 0;
    raw[5] = 1;
    for (int n = 0; n < 4; n++) {
        out[n] = raw[t->format.order[n]];
    }
    return true;
}

/* The level of detail for each 2x2 pixels, before bias and clamping. */
static void level_of_detail(const MaliTexture *t, const MaliSampler *s, const MaliVec coord[4],
                            MaliVec *lod)
{
    float w = s->normalized ? t->w : 1, h = s->normalized ? t->h : 1;

    for (int y = 0; y < 8; y += 2) {
        for (int x = 0; x < 8; x += 2) {
            int i = y * 8 + x;
            float ux = (coord[0].f[i + 1] - coord[0].f[i]) * w;
            float vx = (coord[1].f[i + 1] - coord[1].f[i]) * h;
            float uy = (coord[0].f[i + 8] - coord[0].f[i]) * w;
            float vy = (coord[1].f[i + 8] - coord[1].f[i]) * h;
            float rho = fmaxf(ux * ux + vx * vx, uy * uy + vy * vy);
            float v = rho > 0 && isfinite(rho) ? 0.5f * log2f(rho) : -126;

            lod->f[i] = lod->f[i + 1] = lod->f[i + 8] = lod->f[i + 9] = v;
        }
    }
}

void mali_sample(MaliExec *e, const MaliTexture *t, const MaliSampler *s, int op, int mode,
                 const MaliVec coord[4], const MaliVec *lod_in, float bias,
                 const MaliVec offset[3], MaliVec out[4])
{
    Lookup l = { .e = e, .t = t, .s = s, .gather = mode >= 8 ? mode - 8 : mode == 6 ? 0 : -1,
                 .shadow = mode == 5 || mode == 6 };
    bool trivial = t->levels == 1 && s->mag_nearest == s->min_nearest;
    /* Lanes that only fill up the block need no texels, but a neighbour's derivatives do. */
    uint64_t need = e->mask;
    bool rgba8 = t->format.index == 187 && !t->format.srgb && t->dim == 2 && t->samples == 1 &&
                 !offset && !l.shadow && l.gather < 0;
    MaliVec lod;

    memset(out, 0, 4 * sizeof(*out));
    if (!t->surface) {
        return;                                     /* an absent texture reads as 0 */
    }
    if (op == 4) {
        EACH {
            int x = coord[0].i[i], y = coord[1].i[i], z = coord[2].i[i], layer = coord[3].i[i];
            int level = lod_in ? lod_in->i[i] : (int)bias, sample = 0;
            MaliSurface surface;
            float v[4];

            if (!(need >> i & 1)) {
                continue;
            }
            if (offset) {
                x += offset[0].i[i];
                y += offset[1].i[i];
                z += offset[2].i[i];
            }
            if (t->samples > 1) {
                sample = z;
                z = 0;
            }
            if (level < 0 || level >= t->levels || layer < 0 || layer >= t->layers ||
                sample < 0 || sample >= t->samples || x < 0 || x >= MAX(t->w >> level, 1) ||
                y < 0 || (t->dim != 1 && y >= MAX(t->h >> level, 1)) ||
                (t->dim == 3 && (z < 0 || z >= MAX(t->d >> level, 1)))) {
                continue;                           /* outside reads give 0 */
            }
            surface = t->surface[(layer * t->levels + level) * t->samples + sample];
            if (t->dim == 3) {
                surface.ptr += (int64_t)z * surface.slice;
            }
            fetch(e, t, &surface, x, t->dim == 1 ? 0 : y, v);
            for (int c = 0; c < 4; c++) {
                out[c].f[i] = v[c];
            }
        }
        return;
    }

    if (op == 1 && e->fragment && !trivial) {
        level_of_detail(t, s, coord, &lod);
    } else {
        memset(&lod, 0, sizeof(lod));
    }
    if (lod_in) {
        EACH { lod.f[i] += lod_in->f[i]; }
    } else {
        EACH { lod.f[i] += bias; }
    }

    EACH {
        float uvw[3] = { coord[0].f[i], coord[1].f[i], coord[2].f[i] }, v[4], x;
        bool minify;

        if (!(need >> i & 1)) {
            continue;
        }
        if (offset) {
            for (int c = 0; c < 3; c++) {
                l.offset[c] = offset[c].i[i];
            }
        }
        l.ref = uvw[2];
        l.layer = t->layers > 1 ? MIN(MAX(lrintf(coord[3].f[i]), 0), (long)t->layers - 1) : 0;
        if (t->dim == 0) {                          /* as the shader's cube operation left it */
            l.face = MIN(MAX((int)(uvw[0] / 2), 0), 5);
            uvw[0] -= 2 * l.face;
        }
        x = fminf(fmaxf(lod.f[i] + s->bias, s->min_lod), s->max_lod);
        minify = lod.f[i] + s->bias > 0;
        x = fminf(fmaxf(x, 0), t->levels - 1);
        if (s->mipmap >= 2 && x != floorf(x)) {
            float next[4], f = roundf((x - floorf(x)) * 256) / 256;

            sample_level(&l, x, uvw, minify ? s->min_nearest : s->mag_nearest, v);
            if (f > 0) {
                sample_level(&l, (int)x + 1, uvw, s->min_nearest, next);
                for (int c = 0; c < 4; c++) {
                    v[c] += (next[c] - v[c]) * f;
                }
            }
        } else {
            int level = lrintf(x);
            bool nearest = minify ? s->min_nearest : s->mag_nearest;

            if (!rgba8 || !sample_rgba8(&l, level, uvw, nearest, v)) {
                sample_level(&l, level, uvw, nearest, v);
            }
        }
        for (int c = 0; c < 4; c++) {
            out[c].f[i] = v[c];
        }
    }
}
