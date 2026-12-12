/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Mali-T880 jobs: chains, vertices, triangles and tiles.
 *
 * The real tiler sorts primitives into a polygon list in a heap. Nothing but the GPU reads
 * that list, so here it holds the addresses of the tiler jobs, and the fragment job does the
 * sorting. Everything the fragment job needs is still in memory then, as the driver keeps it
 * until the fragment job is done.
 *
 * Not here, and a fault if a job asks for it: multisampling, points and lines, and shaders
 * in the parts mali-shader.c names.
 */
#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/host-utils.h"
#include "qemu/log.h"
#include "qemu/memalign.h"
#include "qemu/thread.h"
#include <math.h>
#include "mali.h"

#define N           MALI_LANES
#define EACH        for (int i = 0; i < N; i++)
#define TILE        64
#define WORKERS     8
#define MAX_TARGETS 4
#define LIST_FIRST  64              /* where the tiler's list starts after its count */

static uint32_t rd32(MaliMem *m, uint64_t va)
{
    uint32_t v;

    mali_read(m, va, &v, 4);
    return v;
}

static uint64_t rd64(MaliMem *m, uint64_t va)
{
    uint64_t v;

    mali_read(m, va, &v, 8);
    return v;
}

static float as_float(uint32_t v)
{
    return ((union { uint32_t u; float f; }){ v }).f;
}

/* What a chain decoded: freed when it ends, however it ends. */
typedef struct Chain {
    GHashTable *shaders;            /* address -> MaliShader */
    GPtrArray *memory;
    MaliExec *exec;
} Chain;

static void free_shader(gpointer p)
{
    mali_shader_free(p);
}

static void chain_init(Chain *c)
{
    c->shaders = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, free_shader);
    c->memory = g_ptr_array_new_with_free_func(g_free);
}

static void chain_done(Chain *c)
{
    g_clear_pointer(&c->shaders, g_hash_table_unref);
    if (c->memory) {
        g_ptr_array_free(c->memory, true);
        c->memory = NULL;
    }
}

static void *keep(Chain *c, size_t size)
{
    void *p = g_malloc0(size);

    g_ptr_array_add(c->memory, p);
    return p;
}

static MaliShader *get_shader(Chain *c, MaliMem *m, uint64_t pc)
{
    MaliShader *s = g_hash_table_lookup(c->shaders, &pc);

    if (!s) {
        s = mali_shader_load(m, pc);
        g_hash_table_insert(c->shaders, g_memdup2(&pc, 8), s);
    }
    return s;
}

/* Descriptors. */

static MaliAttr *load_attrs(Chain *c, MaliMem *m, uint64_t list, uint64_t buffers, unsigned count)
{
    MaliAttr *a = keep(c, count * sizeof(*a));

    for (unsigned n = 0; n < count; n++) {
        uint64_t desc = rd64(m, list + n * 8), at, b;
        uint32_t w[4];

        at = buffers + (desc & 0x1ff) * 16;
        mali_read(m, at, w, 16);
        b = w[0] | (uint64_t)w[1] << 32;
        if (!b && !w[2] && !w[3]) {
            continue;                               /* never set up */
        }
        a[n].type = b & 0x3f;
        if (extract32(desc, 10, 22) >> 12 == 0) {
            a[n].type = 0;
            continue;
        }
        a[n].format = mali_format(m, extract32(desc, 10, 22));
        a[n].offset = desc >> 32;
        if (a[n].type >= 33 && a[n].type < 64) {
            a[n].type = b & 0xff;
            a[n].offset += w[3];
            a[n].numerator = w[2];
            a[n].r = b >> 56 & 31;
            a[n].p = b >> 61;
            continue;
        }
        a[n].base = (b >> 6 & MAKE_64BIT_MASK(0, 50)) << 6;
        a[n].stride = w[2];
        a[n].size = w[3];
        a[n].r = b >> 56 & 31;
        a[n].p = b >> 61;
        a[n].e = b >> 61 & 1;
        switch (a[n].type) {
        case 1: case 2: case 3:
            break;
        case 4:
            mali_read(m, at + 16, w, 16);
            a[n].numerator = w[1];
            break;
        default:
            mali_fault(m, MALI_INVALID_ENC, "attribute buffer type %d", a[n].type);
        }
    }
    return a;
}

static void load_texture(Chain *c, MaliMem *m, uint64_t at, MaliTexture *t)
{
    uint32_t w[8], swizzle;
    MaliFormat f;
    unsigned count;

    if (!at) {
        return;
    }
    mali_read(m, at, w, 32);
    t->dim = w[2] >> 22 & 3;
    t->layout = w[2] >> 24 & 15;
    t->w = (w[0] & 0xffff) + 1;
    t->h = (w[0] >> 16) + 1;
    t->d = t->dim == 3 ? (w[1] & 0xffff) + 1 : 1;
    t->samples = t->dim == 3 ? 1 : (w[1] & 0xffff) + 1;
    t->layers = (w[1] >> 16) + 1;
    t->levels = (w[3] >> 24) + 1;
    if (t->layout != 1 && t->layout != 2 && t->layout != 12) {
        mali_fault(m, MALI_INVALID_ENC, "texture layout %d", t->layout);
    }
    f = t->format = mali_format(m, w[2] & 0x3fffff);
    swizzle = w[4] & 0xfff;
    for (int k = 0; k < 4; k++) {
        unsigned from = swizzle >> (3 * k) & 7;

        t->format.order[k] = from < 4 ? f.order[from] : from;
    }
    count = t->layers * t->levels * t->samples * (t->dim == 0 ? 6 : 1);
    if (count > 65536) {
        mali_fault(m, MALI_DATA_INVALID, "%u surfaces in a texture", count);
    }
    t->surface = keep(c, count * sizeof(MaliSurface));
    for (unsigned n = 0; n < count; n++) {
        uint32_t s[4];

        mali_read(m, at + 32 + n * 16, s, 16);
        t->surface[n].ptr = s[0] | (uint64_t)s[1] << 32;
        t->surface[n].row = s[2];
        t->surface[n].slice = s[3];
        if (t->layout == 12) {
            t->surface[n].ptr &= ~63ULL;            /* the low bits are AFBC flags */
        }
    }
}

static void load_sampler(MaliMem *m, uint64_t at, MaliSampler *s)
{
    uint32_t w[8];

    mali_read(m, at, w, 32);
    s->mag_nearest = w[0] & 1;
    s->min_nearest = w[0] >> 1 & 1;
    s->mipmap = w[0] >> 3 & 3;
    s->normalized = w[0] >> 5 & 1;
    s->bias = (int16_t)(w[0] >> 16) / 256.0f;
    s->min_lod = (w[1] & 0xffff) / 256.0f;
    s->max_lod = (w[1] >> 16) / 256.0f;
    for (int k = 0; k < 3; k++) {
        s->wrap[k] = w[2] >> (4 * k) & 15;
    }
    s->compare = w[2] >> 12 & 7;
    memcpy(s->border, &w[4], 16);
}

/* The parts of Draw and Renderer State that every stage has. */
static void load_draw(Chain *c, MaliMem *m, const uint32_t w[30], const uint32_t rsd[16],
                      MaliDraw *d)
{
    uint64_t q[15], pc = rsd[0] | (uint64_t)rsd[1] << 32, tls;
    uint32_t storage;

    memcpy(q, w, sizeof(q));
    d->offset_start = w[1];
    d->ubos = q[3];
    d->push = q[6];
    d->sampler_count = rsd[2] & 0xffff;
    d->texture_count = rsd[2] >> 16;
    d->attr_count = rsd[3] & 0xffff;
    d->varying_count = rsd[3] >> 16;
    d->ubo_count = rsd[4] & 0xff;
    d->uniform_count = rsd[4] >> 21 & 31;
    if (d->uniform_count > 23) {
        mali_fault(m, MALI_INVALID_ENC, "%u uniform registers", d->uniform_count);
    }
    if (!(pc & ~15ULL)) {
        return;
    }
    d->attr = load_attrs(c, m, q[9], q[8], d->attr_count);
    d->varying = load_attrs(c, m, q[11], q[10], d->varying_count);
    d->texture = keep(c, d->texture_count * sizeof(MaliTexture));
    for (unsigned n = 0; n < d->texture_count; n++) {
        load_texture(c, m, rd64(m, q[4] + n * 8), &d->texture[n]);
    }
    d->sampler = keep(c, d->sampler_count * sizeof(MaliSampler));
    for (unsigned n = 0; n < d->sampler_count; n++) {
        load_sampler(m, q[5] + n * 32, &d->sampler[n]);
    }
    tls = q[14] & ~63ULL;                           /* the low bits describe a framebuffer */
    if (tls) {
        storage = rd32(m, tls);
        d->tls = rd64(m, tls + 8);
        d->tls_size = d->tls ? 16u << (storage & 31) : 0;
    }
    d->shader = get_shader(c, m, pc);
}

/* Invocation: six sizes packed into 32 bits; gives group size and group count. */
static void load_invocation(MaliMem *m, uint64_t at, uint32_t size[6])
{
    uint32_t w[2], shift[7];

    mali_read(m, at, w, 8);
    shift[0] = 0;
    shift[1] = w[1] & 31;
    shift[2] = w[1] >> 5 & 31;
    shift[3] = w[1] >> 10 & 63;
    shift[4] = w[1] >> 16 & 63;
    shift[5] = w[1] >> 22 & 63;
    shift[6] = 32;
    for (int n = 0; n < 6; n++) {
        uint32_t to = MIN(shift[n + 1], 32), from = MIN(shift[n], to);

        size[n] = to > from ? (uint32_t)(((uint64_t)w[0] >> from) &
                                         MAKE_64BIT_MASK(0, to - from)) + 1 : 1;
    }
}

/* Vertex and compute jobs. */

static void run_compute(Chain *c, MaliMem *m, uint64_t job, bool vertex)
{
    uint32_t w[30], rsd[16], size[6], total, group;
    MaliDraw *d = keep(c, sizeof(*d));
    MaliExec *e = c->exec;
    uint64_t all;

    load_invocation(m, job + 32, size);
    mali_read(m, job + 64, w, sizeof(w));
    mali_read(m, w[14] | (uint64_t)w[15] << 32, rsd, sizeof(rsd));
    load_draw(c, m, w, rsd, d);
    if (!d->shader) {
        return;
    }
    e->m = m;
    e->d = d;
    e->uniforms = NULL;
    e->fragment = false;
    e->writeout = NULL;
    e->load_tile = NULL;

    if (vertex) {
        /* Groups of one thread: the second count has the vertices, the third the instances. */
        uint32_t padded = (2 * (w[0] >> 21 & 7) + 1) << (w[0] >> 16 & 31);

        for (uint32_t instance = 0; instance < size[5]; instance++) {
            for (uint32_t v = 0; v < size[4]; v += N) {
                uint32_t n = MIN(size[4] - v, N);

                e->linear = instance * padded + v;
                e->killed = 0;
                e->cover = MAKE_64BIT_MASK(0, n);
                mali_shader_run(e, d->shader, e->cover);
            }
        }
        return;
    }
    group = size[0] * size[1] * size[2];
    if ((rsd[4] >> 11 & 1) && group > N) {
        mali_fault(m, MALI_INVALID_ENC, "barrier in a group of %u threads", group);
    }
    /* Whole groups run together, so that a barrier between them holds. */
    total = size[3] * size[4] * size[5];
    for (uint32_t g = 0; g < total; g++) {
        for (uint32_t first = 0; first < group; first += N) {
            uint32_t n = MIN(group - first, N);

            all = MAKE_64BIT_MASK(0, n);
            for (uint32_t i = 0; i < n; i++) {
                uint32_t t = first + i;
                uint32_t local[3] = { t % size[0], t / size[0] % size[1],
                                      t / size[0] / size[1] };
                uint32_t at[3] = { g % size[3], g / size[3] % size[4],
                                   g / size[3] / size[4] };

                for (int k = 0; k < 3; k++) {
                    e->id[0][k].u[i] = local[k];
                    e->id[1][k].u[i] = at[k];
                    e->id[2][k].u[i] = at[k] * size[k] + local[k];
                }
            }
            e->linear = g * group + first;
            e->killed = 0;
            e->cover = all;
            mali_shader_run(e, d->shader, all);
        }
    }
}

/* A tiler job: noted in the polygon list, for the fragment job. */
static void run_tiler(MaliMem *m, uint64_t job)
{
    /* Draw's last pointer is the framebuffer, whose tiler context is 56 bytes in. */
    uint64_t fbd = rd64(m, job + 64 + 112) & ~63ULL, list;
    uint32_t size = rd32(m, fbd + 56), count;

    list = rd64(m, fbd + 64);
    count = rd32(m, list);
    if (count == 0xa0000000) {                      /* as the driver marks an empty list */
        count = 0;
    }
    if (LIST_FIRST + (count + 1) * 8ULL > size) {
        mali_fault(m, 0x60, "no room for tiler job %u in %u bytes", count, size);
    }
    mali_write(m, list + LIST_FIRST + count * 8ULL, &job, 8);
    count++;
    mali_write(m, list, &count, 4);
}

/* Fragment jobs. */

typedef struct Blend {
    bool enable, shader, srgb;
    uint32_t equation;
    float constant;
    MaliShader *code;
    bool opaque;                    /* replaces all of the pixel */
} Blend;

typedef struct FragDraw {
    MaliDraw d;
    int x0, y0, x1, y1;             /* inclusive scissor */
    float min_z, max_z;
    uint32_t flags, properties, misc, stencil_misc, stencil[2];
    float alpha_ref, depth_units, depth_factor, depth_clamp;
    uint64_t occlusion;
    bool early;
    Blend blend[MAX_TARGETS];
} FragDraw;

typedef struct Triangle {
    const FragDraw *draw;
    uint32_t vertex[3];
    uint8_t flat;
    bool front, negative;
    int64_t x[3], y[3];             /* in 1/256 pixels */
    float z[3], w[3];
    int x0, y0, x1, y1;             /* inclusive bounds */
} Triangle;

typedef struct Target {
    uint32_t internal, format, layout, swizzle, bytes;
    bool write, srgb, clean, raw;
    MaliSurface surface;            /* for AFBC, the headers */
    uint64_t body;
    uint32_t clear[4];
} Target;

typedef struct Frame {
    Chain *c;
    MaliMem *m;
    int width, height;
    int x0, y0, x1, y1;             /* inclusive bounds, in pixels */
    uint64_t map;
    uint32_t map_row;
    bool has_map;
    int targets;
    Target target[MAX_TARGETS];
    float clear_z;
    uint8_t clear_s;
    struct {
        bool write, clean;
        uint32_t format, layout, bytes;
        MaliSurface surface;
        uint64_t body;
    } z, s;
    GArray *triangles;
    GArray **bins;                  /* triangle numbers, by tile */
    int bins_x, bins_y;
    int next;                       /* tile to render */
    uint32_t status;                /* of the first worker that failed */
} Frame;

/* One tile's pixels, in 8x8 blocks of lanes. */
typedef struct TileBlock {
    MaliVec color[MAX_TARGETS][4], z, s;
} TileBlock;

typedef struct Worker {
    MaliMem m;
    MaliExec e;
    TileBlock block[(TILE / 8) * (TILE / 8)];
    uint16_t touched;               /* 16x16 pixel parts that something was drawn in */
    /* The block that is being shaded. */
    const Frame *frame;
    const FragDraw *draw;
    TileBlock *at;
    MaliVec out[MAX_TARGETS][4], out_z, out_s;
    uint64_t wrote[MAX_TARGETS], wrote_any;
    int reading;                    /* the target a blend shader runs for */
} Worker;

static bool compare(int func, float a, float b)
{
    return ((func & 1) && a < b) || ((func & 2) && a == b) || ((func & 4) && a > b);
}

static uint8_t stencil_op(int op, uint8_t v, uint8_t ref)
{
    switch (op) {
    case 1: return ref;
    case 2: return 0;
    case 3: return ~v;
    case 4: return v + 1;
    case 5: return v - 1;
    case 6: return v == 255 ? v : v + 1;
    case 7: return v == 0 ? v : v - 1;
    }
    return v;
}

/* Depth and stencil tests; updates both buffers. Returns the lanes that pass. */
static uint64_t test_zs(Worker *t, const Triangle *tri, uint64_t lanes, const MaliVec *z,
                        const MaliVec *s)
{
    const FragDraw *d = t->draw;
    int func = d->misc >> 24 & 7, front = tri->front ? 0 : 1;
    bool write_z = d->misc >> 27 & 1, stencil = d->stencil_misc >> 16 & 1;
    uint32_t side = d->stencil[front];
    uint8_t mask = d->stencil_misc >> (8 * front);
    uint64_t pass = 0;

    if (func == 7 && !write_z && !stencil) {
        return lanes;
    }
    EACH {
        bool ok_s = true, ok_z;

        if (!(lanes >> i & 1)) {
            continue;
        }
        ok_z = compare(func, z->f[i], t->at->z.f[i]);
        if (stencil) {
            uint8_t ref = s ? s->u[i] : side & 0xff, read = side >> 8, old = t->at->s.u[i];
            uint8_t new;

            ok_s = compare(side >> 16 & 7, ref & read, old & read);
            new = stencil_op(side >> (!ok_s ? 19 : !ok_z ? 22 : 25) & 7, old, ref);
            t->at->s.u[i] = (old & ~mask) | (new & mask);
        }
        if (ok_s && ok_z) {
            pass |= 1ULL << i;
            if (write_z) {
                t->at->z.f[i] = z->f[i];
            }
        }
    }
    return pass;
}

/* The output of a shader, kept until it is done. */
static void writeout(MaliExec *e, uint64_t lanes, unsigned rt)
{
    Worker *t = e->tile;

    t->wrote_any |= lanes;
    EACH {
        if (lanes >> i & 1) {
            t->out_z.u[i] = e->r[1][0].u[i];
            t->out_s.u[i] = e->r[1][1].u[i];
        }
    }
    if (rt == 0xff) {
        return;
    }
    if (rt >= MAX_TARGETS) {
        mali_fault(e->m, MALI_INVALID_ENC, "write to render target %u", rt);
    }
    t->wrote[rt] |= lanes;
    for (int c = 0; c < 4; c++) {
        EACH {
            if (lanes >> i & 1) {
                t->out[rt][c].u[i] = e->r[0][c].u[i];
            }
        }
    }
}

/* How many bits the tile buffer keeps of each component. */
static int tile_bits(uint32_t internal, int c)
{
    switch (internal) {
    case 1: return 8;
    case 2: return c < 3 ? 10 : 2;
    case 3: return c < 3 ? 10 : 2;
    case 4: return 4;
    case 5: return c == 1 ? 6 : c < 3 ? 5 : 2;
    default: return c < 3 ? 5 : 1;
    }
}

static void quantize(MaliVec *v, int bits)
{
    float top = (1 << bits) - 1, step = 1 / top;

    EACH { v->f[i] = rintf(fminf(fmaxf(v->f[i], 0.0f), 1.0f) * top) * step; }
}

/* What a blend shader or a fragment shader reads back. */
static void load_tile(MaliExec *e, unsigned rt, bool raw, MaliVec out[4])
{
    Worker *t = e->tile;

    if (t->reading >= 0) {
        rt = t->reading;
    }
    if (rt >= t->frame->targets) {
        mali_fault(e->m, MALI_INVALID_ENC, "read of render target %u", rt);
    }
    memcpy(out, t->at->color[rt], 4 * sizeof(MaliVec));
    if (raw && !t->frame->target[rt].raw) {
        int at[5] = { 0 };

        for (int c = 0; c < 4; c++) {               /* as the tile buffer packs it */
            at[c + 1] = at[c] + tile_bits(t->frame->target[rt].internal, c);
        }
        if (at[4] != 32) {
            mali_fault(e->m, MALI_INVALID_ENC, "raw read of a tile in format %u",
                       t->frame->target[rt].internal);
        }
        EACH {
            uint32_t v = 0;

            for (int c = 0; c < 4; c++) {
                v |= (uint32_t)lrintf(t->at->color[rt][c].f[i] *
                                      ((1 << (at[c + 1] - at[c])) - 1)) << at[c];
            }
            out[0].u[i] = out[1].u[i] = out[2].u[i] = out[3].u[i] = v;
        }
    }
}

/* One half of the blend equation: A + B * C, with signs. */
static void blend_function(uint32_t f, float constant, const MaliVec *src, const MaliVec *dst,
                           const MaliVec *src_a, const MaliVec *dst_a, MaliVec *restrict out)
{
    MaliVec a, b, c;

    switch (f & 3) {
    case 2: a = *src; break;
    case 3: a = *dst; break;
    default: memset(&a, 0, sizeof(a)); break;
    }
    switch (f >> 4 & 3) {
    case 0: EACH { b.f[i] = src->f[i] - dst->f[i]; } break;
    case 1: EACH { b.f[i] = src->f[i] + dst->f[i]; } break;
    case 2: b = *src; break;
    case 3: b = *dst; break;
    }
    switch (f >> 8 & 7) {
    case 2: c = *src; break;
    case 3: c = *dst; break;
    case 4: EACH { c.f[i] = 2 * src->f[i]; } break;
    case 5: c = *src_a; break;
    case 6: c = *dst_a; break;
    case 7: EACH { c.f[i] = constant; } break;
    default: memset(&c, 0, sizeof(c)); break;
    }
    if (f >> 3 & 1) {
        EACH { a.f[i] = -a.f[i]; }
    }
    if (f >> 7 & 1) {
        EACH { b.f[i] = -b.f[i]; }
    }
    if (f >> 11 & 1) {
        EACH { c.f[i] = 1 - c.f[i]; }
    }
    EACH { out->f[i] = a.f[i] + b.f[i] * c.f[i]; }
}

static void store_color(Worker *t, int rt, int c, uint64_t lanes, const MaliVec *v)
{
    MaliVec *d = &t->at->color[rt][c];

    if (lanes == UINT64_MAX) {
        *d = *v;
    } else {
        EACH {
            uint32_t m = -(uint32_t)(lanes >> i & 1);

            d->u[i] = (v->u[i] & m) | (d->u[i] & ~m);
        }
    }
}

static void blend(Worker *t, int rt, uint64_t lanes)
{
    const Target *target = &t->frame->target[rt];
    const Blend *b = &t->draw->blend[rt];
    MaliVec *src = t->out[rt];
    uint32_t mask;

    if (!b->enable || !target->write || !lanes) {
        return;
    }
    if (b->shader) {
        /* It takes the colour in r0 and writes the packed pixel there. */
        MaliExec *e = &t->e;
        const MaliDraw *old = e->d;

        for (int c = 0; c < 4; c++) {
            e->r[0][c] = src[c];
        }
        t->reading = rt;
        t->wrote[rt] = 0;
        mali_shader_run(e, b->code, lanes);
        t->reading = -1;
        e->d = old;
        lanes &= t->wrote[rt];
        if (target->raw) {
            for (int c = 0; c < 4; c++) {
                store_color(t, rt, c, lanes, &src[c]);
            }
            return;
        }
        for (int c = 0, at = 0; c < 4; c++) {
            int bits = tile_bits(target->internal, c);
            MaliVec v;

            EACH { v.f[i] = (src[0].u[i] >> at & ((1 << bits) - 1)) / (float)((1 << bits) - 1); }
            store_color(t, rt, c, lanes, &v);
            at += bits;
        }
        return;
    }
    if (target->raw) {                              /* no equation applies to these */
        for (int c = 0; c < 4; c++) {
            store_color(t, rt, c, lanes, &src[c]);
        }
        return;
    }
    mask = b->equation >> 28;
    for (int c = 0; c < 4; c++) {
        EACH { src[c].f[i] = fminf(fmaxf(src[c].f[i], 0.0f), 1.0f); }
    }
    {
        MaliVec *dst = t->at->color[rt], out[4];

        for (int c = 0; c < 4; c++) {
            if (!(mask >> c & 1)) {
                continue;
            }
            if (b->opaque) {
                out[c] = src[c];
            } else {
                blend_function(c < 3 ? b->equation & 0xfff : b->equation >> 12 & 0xfff,
                               b->constant, &src[c], &dst[c], &src[3], &dst[3], &out[c]);
            }
            if (!target->srgb || c == 3) {
                quantize(&out[c], tile_bits(target->internal, c));
            }
        }
        for (int c = 0; c < 4; c++) {
            if (mask >> c & 1) {
                store_color(t, rt, c, lanes, &out[c]);
            }
        }
    }
}

/* Shades the lanes of one 8x8 block that a triangle covers. */
static void shade(Worker *t, const Triangle *tri, int px, int py, uint64_t cover)
{
    const FragDraw *d = t->draw;
    MaliExec *e = &t->e;
    const double area = fabs((double)((tri->x[1] - tri->x[0]) * (tri->y[2] - tri->y[0]) -
                                      (tri->x[2] - tri->x[0]) * (tri->y[1] - tri->y[0])));
    const float low = fminf(fminf(tri->z[0], tri->z[1]), tri->z[2]);
    const float high = fmaxf(fmaxf(tri->z[0], tri->z[1]), tri->z[2]);
    uint64_t live = 0;
    float edge[3], dx[3], dy[3];

    /* Linear weights of the three vertices, from the edge across from each. */
    for (int k = 0; k < 3; k++) {
        int a = (k + 1) % 3, b = (k + 2) % 3;
        double ex = tri->x[b] - tri->x[a], ey = tri->y[b] - tri->y[a];
        double sign = tri->negative ? -1 : 1;

        edge[k] = sign * (ex * (py * 256.0 + 128 - tri->y[a]) -
                          ey * (px * 256.0 + 128 - tri->x[a])) / area;
        dx[k] = sign * -ey * 256 / area;
        dy[k] = sign * ex * 256 / area;
    }
    EACH {
        float x = i % 8, y = i / 8;
        float l1 = edge[1] + dx[1] * x + dy[1] * y;
        float l2 = edge[2] + dx[2] * x + dy[2] * y;
        float w = tri->w[0] + l1 * (tri->w[1] - tri->w[0]) + l2 * (tri->w[2] - tri->w[0]);
        float z = tri->z[0] + l1 * (tri->z[1] - tri->z[0]) + l2 * (tri->z[2] - tri->z[0]);
        float r = 1 / w;

        e->x.f[i] = px + x + 0.5f;
        e->y.f[i] = py + y + 0.5f;
        e->z.f[i] = fminf(fmaxf(z, low), high);     /* so that rounding adds no depth */
        e->w.f[i] = w;
        e->b1.f[i] = l1 * tri->w[1] * r;
        e->b2.f[i] = l2 * tri->w[2] * r;
    }
    if (d->stencil_misc >> (tri->front ? 28 : 29) & 1) {
        float slope = fmaxf(fabsf(dx[0] * tri->z[0] + dx[1] * tri->z[1] + dx[2] * tri->z[2]),
                            fabsf(dy[0] * tri->z[0] + dy[1] * tri->z[1] + dy[2] * tri->z[2]));
        float bias = d->depth_units + d->depth_factor * slope;

        if (d->depth_clamp > 0) {
            bias = fminf(bias, d->depth_clamp);
        } else if (d->depth_clamp < 0) {
            bias = fmaxf(bias, d->depth_clamp);
        }
        EACH { e->z.f[i] += bias; }
    }
    if (d->misc >> 28 & 1) {
        EACH { cover &= ~((uint64_t)(e->z.f[i] < d->min_z) << i); }
    }
    if (d->misc >> 29 & 1) {
        EACH { cover &= ~((uint64_t)(e->z.f[i] > d->max_z) << i); }
    }
    EACH { e->z.f[i] = fminf(fmaxf(e->z.f[i], d->min_z), d->max_z); }

    if (d->early) {
        cover = test_zs(t, tri, cover, &e->z, NULL);
    }
    if (!cover) {
        return;
    }
    if (!d->d.shader) {
        goto passed;
    }
    /* 2x2 pixels run together, because texturing compares neighbours. */
    for (int k = 0; k < 4; k++) {
        static const int step[4] = { 0, 1, 8, 9 };

        live |= cover >> step[k] & 0x0055005500550055ULL;
    }
    live |= live << 1;
    live |= live << 8;

    e->d = &d->d;
    e->front = tri->front;
    memcpy(e->vertex, tri->vertex, sizeof(e->vertex));
    e->flat = tri->flat;
    e->killed = 0;
    e->cover = cover;
    memset(t->wrote, 0, sizeof(t->wrote));
    t->wrote_any = 0;
    t->reading = -1;
    mali_shader_run(e, d->d.shader, live);

    cover &= ~e->killed & t->wrote_any;
    if ((d->stencil_misc >> 21 & 7) != 7) {
        int func = d->stencil_misc >> 21 & 7;

        EACH {
            if (!compare(func, t->out[0][3].f[i], d->alpha_ref)) {
                cover &= ~(1ULL << i);
            }
        }
    }
    if (!d->early) {
        bool z = (d->properties >> 8 & 3) == 3, s = d->properties >> 28 & 1;

        cover = test_zs(t, tri, cover, z ? &t->out_z : &e->z, s ? &t->out_s : NULL);
    }
    if (!cover) {
        return;
    }
    for (int rt = 0; rt < t->frame->targets; rt++) {
        blend(t, rt, cover & t->wrote[rt]);
    }
passed:
    if (d->occlusion && (d->flags >> 3 & 3)) {
        uint64_t *p = (uint64_t *)mali_ptr(&t->m, d->occlusion, MALI_WRITE);

        qatomic_add(p, ctpop64(cover));
    }
    t->touched |= 1 << (py % TILE / 16 * 4 + px % TILE / 16);
}

static void draw_triangle(Worker *t, const Triangle *tri, int tx, int ty)
{
    const FragDraw *d = tri->draw;
    const Frame *f = t->frame;
    int x0 = MAX(MAX(tri->x0, d->x0), MAX(tx, f->x0));
    int y0 = MAX(MAX(tri->y0, d->y0), MAX(ty, f->y0));
    int x1 = MIN(MIN(tri->x1, d->x1), MIN(tx + TILE - 1, f->x1));
    int y1 = MIN(MIN(tri->y1, d->y1), MIN(ty + TILE - 1, f->y1));
    int64_t a[3], b[3], c[3];

    if (x0 > x1 || y0 > y1) {
        return;
    }
    t->draw = d;
    t->e.varyings_loaded = 0;
    /* Edge functions, positive inside; pixels on a top or left edge count as inside. */
    for (int k = 0; k < 3; k++) {
        int p = k, q = (k + 1) % 3;
        int64_t ex = tri->x[q] - tri->x[p], ey = tri->y[q] - tri->y[p];

        if (tri->negative) {
            ex = -ex;
            ey = -ey;
        }
        a[k] = -ey * 256;
        b[k] = ex * 256;
        c[k] = ex * (128 - tri->y[p]) - ey * (128 - tri->x[p]);
        if (!(ey < 0 || (ey == 0 && ex > 0))) {
            c[k]--;
        }
    }
    for (int y = y0 & ~7; y <= y1; y += 8) {
        for (int x = x0 & ~7; x <= x1; x += 8) {
            uint64_t cover = UINT64_MAX;

            for (int k = 0; k < 3 && cover; k++) {
                int64_t e = a[k] * x + b[k] * y + c[k];
                int64_t low = e + MIN(a[k], 0) * 7 + MIN(b[k], 0) * 7;
                int64_t high = e + MAX(a[k], 0) * 7 + MAX(b[k], 0) * 7;

                if (high < 0) {
                    cover = 0;
                } else if (low < 0) {
                    uint64_t in = 0;

                    EACH { in |= (uint64_t)(e + a[k] * (i % 8) + b[k] * (i / 8) >= 0) << i; }
                    cover &= in;
                }
            }
            if (cover && (x < x0 || x + 7 > x1 || y < y0 || y + 7 > y1)) {
                uint64_t in = 0;

                EACH {
                    int px = x + i % 8, py = y + i / 8;

                    in |= (uint64_t)(px >= x0 && px <= x1 && py >= y0 && py <= y1) << i;
                }
                cover &= in;
            }
            if (cover) {
                t->at = &t->block[((y - ty) / 8) * (TILE / 8) + (x - tx) / 8];
                shade(t, tri, x, y, cover);
            }
        }
    }
}

/* Gives an AFBC block its header, with the block's body uncompressed. */
static void afbc_header(Worker *t, const MaliSurface *s, uint64_t body, unsigned bytes, int x,
                        int y)
{
    unsigned n = (y / 16) * (s->row / 16) + x / 16;
    uint32_t offset = body - s->ptr + n * 256 * bytes;
    uint64_t sizes = 0;
    uint32_t w[4] = { offset };

    for (int k = 0; k < 16; k++) {                  /* size 1 is an uncompressed 4x4 part */
        sizes |= k < 10 ? 1ULL << (6 * k) : 0;
    }
    w[1] = sizes;
    w[2] = sizes >> 32;
    w[2] |= 1u << 28 | 1u << 2;
    w[3] = 0x04104104 >> 2;
    mali_write(&t->m, s->ptr + (int64_t)(y / 16) * s->row + (x / 16) * 16, w, 16);
}

static const uint8_t raw_bytes[16] = { 1, 2, 3, 4, 6, 8, 12, 16 };

static void pack_color(const Target *target, const TileBlock *b, int rt, int i, uint8_t *p)
{
    uint32_t v[4], w;
    int bits[4] = { 8, 8, 8, 8 };

    for (int c = 0; c < 4; c++) {
        v[c] = b->color[rt][c].u[i];
    }
    if (target->raw) {
        memcpy(p, v, target->bytes);
        return;
    }
    switch (target->format) {
    case 20: bits[0] = bits[1] = bits[2] = bits[3] = 4; break;
    case 21: bits[0] = bits[2] = 5; bits[1] = 6; bits[3] = 0; break;
    case 24: bits[0] = bits[1] = bits[2] = 10; bits[3] = 2; break;
    case 28: bits[0] = bits[1] = bits[2] = 5; bits[3] = 1; break;
    }
    w = 0;
    for (int n = 0, at = 0; n < 4; n++) {           /* component n in memory */
        unsigned from = target->swizzle >> (3 * n) & 7;
        float f = from < 4 ? as_float(v[from]) : from == 5;

        if (target->srgb && from < 3) {
            f = mali_to_srgb(f);
        }
        if (bits[n]) {
            w |= (uint32_t)lrintf(fminf(fmaxf(f, 0), 1) * ((1 << bits[n]) - 1)) << at;
        }
        at += bits[n];
    }
    memcpy(p, &w, target->bytes);
}

static void write_tile(Worker *t, int tx, int ty)
{
    const Frame *f = t->frame;

    for (int part = 0; part < 16; part++) {
        int px = tx + part % 4 * 16, py = ty + part / 4 * 16;
        bool drawn = t->touched >> part & 1;
        int w = MIN(16, f->width - px), h = MIN(16, f->height - py);

        if (w <= 0 || h <= 0 || px > f->x1 || py > f->y1 || px + 15 < f->x0 || py + 15 < f->y0) {
            continue;
        }
        for (int rt = 0; rt < f->targets; rt++) {
            const Target *target = &f->target[rt];

            if (!target->write || !(drawn || target->clean)) {
                continue;
            }
            if (target->layout == 12) {
                afbc_header(t, &target->surface, target->body, target->bytes, px, py);
            }
            for (int y = py; y < py + h; y++) {
                for (int x = px; x < px + w; x++) {
                    uint8_t *p = mali_texel(&t->m, target->layout, &target->surface,
                                            target->bytes, x, y, MALI_WRITE);

                    pack_color(target, &t->block[(y - ty) / 8 * (TILE / 8) + (x - tx) / 8], rt,
                               y % 8 * 8 + x % 8, p);
                }
            }
        }
        for (int k = 0; k < 2; k++) {
            const typeof(f->z) *zs = k ? (const void *)&f->s : &f->z;

            if (!zs->write || !(drawn || zs->clean)) {
                continue;
            }
            if (zs->layout == 12) {
                afbc_header(t, &zs->surface, zs->body, zs->bytes, px, py);
            }
            for (int y = py; y < py + h; y++) {
                for (int x = px; x < px + w; x++) {
                    const TileBlock *b = &t->block[(y - ty) / 8 * (TILE / 8) + (x - tx) / 8];
                    int i = y % 8 * 8 + x % 8;
                    uint32_t z24 = lrint((double)b->z.f[i] * 0xffffff), v[2] = { b->z.u[i] };
                    uint8_t *p = mali_texel(&t->m, zs->layout, &zs->surface, zs->bytes, x, y,
                                            MALI_WRITE);

                    if (k) {
                        *p = b->s.u[i];
                        continue;
                    }
                    switch (zs->format) {
                    case 1: v[0] = lrintf(b->z.f[i] * 65535); break;
                    case 2: case 4: v[0] = z24; break;
                    case 5: v[0] = z24 | b->s.u[i] << 24; break;
                    case 6: v[0] = z24 << 8; break;
                    case 7: v[0] = z24 << 8 | b->s.u[i]; break;
                    case 15: v[1] = b->s.u[i]; break;
                    }
                    memcpy(p, v, zs->bytes);
                }
            }
        }
    }
}

static bool tile_enabled(Worker *t, int tx, int ty)
{
    const Frame *f = t->frame;
    bool any = false;

    if (!f->has_map) {
        return true;
    }
    /* A bit for each 32x32 pixels. */
    for (int k = 0; k < 4; k++) {
        int x = tx / 32 + k % 2, y = ty / 32 + k / 2;
        uint8_t v;

        mali_read(&t->m, f->map + y * (uint64_t)f->map_row + x / 8, &v, 1);
        any |= v >> (x % 8) & 1;
    }
    return any;
}

static void render_tile(Worker *t, int n)
{
    const Frame *f = t->frame;
    int tx = n % f->bins_x * TILE, ty = n / f->bins_x * TILE;
    const GArray *bin = f->bins[n];
    uint32_t stop = mali_stopping(&t->m);

    if (stop) {
        mali_fault(&t->m, stop, "stopped");
    }
    if (tx > f->x1 || ty > f->y1 || tx + TILE <= f->x0 || ty + TILE <= f->y0 ||
        !tile_enabled(t, tx, ty)) {
        return;
    }
    t->touched = 0;
    for (int k = 0; k < ARRAY_SIZE(t->block); k++) {
        TileBlock *b = &t->block[k];

        for (int rt = 0; rt < f->targets; rt++) {
            for (int c = 0; c < 4; c++) {
                EACH { b->color[rt][c].u[i] = f->target[rt].clear[c]; }
            }
        }
        EACH {
            b->z.f[i] = f->clear_z;
            b->s.u[i] = f->clear_s;
        }
    }
    for (int k = 0; bin && k < bin->len; k++) {
        draw_triangle(t, &g_array_index(f->triangles, Triangle, g_array_index(bin, int, k)), tx,
                      ty);
    }
    write_tile(t, tx, ty);
}

/* The render threads. There is one GPU, and one fragment job at a time. */
static struct {
    QemuMutex lock;
    QemuCond work, done;
    Frame *frame;
    int generation, busy, threads;
} pool;

static void *worker_thread(void *opaque)
{
    Worker *t = qemu_memalign(64, sizeof(*t));
    int seen = 0;

    memset(t, 0, sizeof(*t));
    qemu_mutex_lock(&pool.lock);
    for (;;) {
        Frame *f;
        int n, total;

        while (pool.generation == seen) {
            qemu_cond_wait(&pool.work, &pool.lock);
        }
        seen = pool.generation;
        f = pool.frame;
        qemu_mutex_unlock(&pool.lock);

        t->m.g = f->m->g;
        t->m.slot = f->m->slot;
        t->m.as = f->m->as;
        t->m.thread = 3 + (intptr_t)opaque;
        t->m.seen = f->m->seen;
        memset(t->m.tlb, 0, sizeof(t->m.tlb));
        t->frame = f;
        t->e.m = &t->m;
        t->e.tile = t;
        t->e.fragment = true;
        t->e.writeout = writeout;
        t->e.load_tile = load_tile;
        t->e.uniforms = NULL;
        total = f->bins_x * f->bins_y;
        if (sigsetjmp(t->m.fail, 0)) {
            qatomic_cmpxchg(&f->status, 0, t->m.status);
        } else {
            while (!qatomic_read(&f->status) && (n = qatomic_fetch_inc(&f->next)) < total) {
                render_tile(t, n);
            }
        }

        qemu_mutex_lock(&pool.lock);
        if (--pool.busy == 0) {
            qemu_cond_signal(&pool.done);
        }
    }
    return NULL;
}

static void render(Frame *f)
{
    if (!pool.threads) {
        qemu_mutex_init(&pool.lock);
        qemu_cond_init(&pool.work);
        qemu_cond_init(&pool.done);
        pool.threads = MIN(WORKERS, MAX(g_get_num_processors(), 1));
        for (intptr_t n = 0; n < pool.threads; n++) {
            QemuThread thread;

            qemu_thread_create(&thread, "mali core", worker_thread, (void *)n,
                               QEMU_THREAD_DETACHED);
        }
    }
    qemu_mutex_lock(&pool.lock);
    pool.frame = f;
    pool.busy = pool.threads;
    pool.generation++;
    qemu_cond_broadcast(&pool.work);
    while (pool.busy) {
        qemu_cond_wait(&pool.done, &pool.lock);
    }
    qemu_mutex_unlock(&pool.lock);
}

/* Takes the tiler jobs apart into triangles. */

typedef struct Vertices {
    Frame *f;
    const FragDraw *draw;
    uint64_t position;
    uint32_t base;                  /* added to each index */
    bool cull_front, cull_back, ccw;
} Vertices;

static void add_triangle(Vertices *v, uint32_t a, uint32_t b, uint32_t c, int flat)
{
    Frame *f = v->f;
    Triangle t = { .draw = v->draw, .flat = flat };
    uint32_t index[3] = { a, b, c };
    float lo[2] = { INFINITY, INFINITY }, hi[2] = { -INFINITY, -INFINITY };
    int64_t area;
    int number;

    for (int k = 0; k < 3; k++) {
        float p[4];

        t.vertex[k] = index[k] + v->base;
        mali_read(f->m, v->position + t.vertex[k] * 16ULL, p, 16);
        if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[3]) || p[3] <= 0) {
            /* The hardware clips at the eye; no desktop draw reaches it. */
            qemu_log_mask(LOG_UNIMP, "mali: triangle through the eye plane left out\n");
            return;
        }
        for (int n = 0; n < 2; n++) {
            p[n] = fminf(fmaxf(p[n], -1048576.0f), 1048576.0f);
            lo[n] = fminf(lo[n], p[n]);
            hi[n] = fmaxf(hi[n], p[n]);
        }
        t.x[k] = llrintf(p[0] * 256);
        t.y[k] = llrintf(p[1] * 256);
        t.z[k] = p[2];
        t.w[k] = p[3];
    }
    area = (t.x[1] - t.x[0]) * (t.y[2] - t.y[0]) - (t.x[2] - t.x[0]) * (t.y[1] - t.y[0]);
    if (!area) {
        return;
    }
    t.negative = area < 0;
    t.front = (area < 0) == v->ccw;                 /* y points down */
    if (t.front ? v->cull_front : v->cull_back) {
        return;
    }
    t.x0 = MAX(MAX(floorf(lo[0]), v->draw->x0), f->x0);
    t.y0 = MAX(MAX(floorf(lo[1]), v->draw->y0), f->y0);
    t.x1 = MIN(MIN(ceilf(hi[0]), v->draw->x1), f->x1);
    t.y1 = MIN(MIN(ceilf(hi[1]), v->draw->y1), f->y1);
    if (t.x0 > t.x1 || t.y0 > t.y1) {
        return;
    }
    number = f->triangles->len;
    g_array_append_val(f->triangles, t);
    for (int y = t.y0 / TILE; y <= t.y1 / TILE; y++) {
        for (int x = t.x0 / TILE; x <= t.x1 / TILE; x++) {
            GArray **bin = &f->bins[y * f->bins_x + x];

            if (!*bin) {
                *bin = g_array_new(false, false, sizeof(int));
            }
            g_array_append_val(*bin, number);
        }
    }
}

static void load_tiler_job(Frame *f, uint64_t job)
{
    MaliMem *m = f->m;
    FragDraw *d = keep(f->c, sizeof(*d));
    Vertices v = { .f = f, .draw = d };
    uint32_t prim[6], w[30], rsd[16], view[8], size[6], count, restart, *index;
    uint64_t state;
    bool first_provokes, has_restart;
    int mode;

    load_invocation(m, job + 32, size);
    mali_read(m, job + 40, prim, sizeof(prim));
    mali_read(m, job + 64, w, sizeof(w));
    state = w[14] | (uint64_t)w[15] << 32;
    mali_read(m, state, rsd, sizeof(rsd));
    load_draw(f->c, m, w, rsd, &d->d);
    mali_read(m, w[24] | (uint64_t)w[25] << 32, view, sizeof(view));

    d->flags = w[0];
    d->occlusion = w[26] | (uint64_t)w[27] << 32;
    d->x0 = MAX(view[6] & 0xffff, (int)fmaxf(as_float(view[0]), 0));
    d->y0 = MAX(view[6] >> 16, (int)fmaxf(as_float(view[1]), 0));
    d->x1 = MIN(view[7] & 0xffff, as_float(view[2]) < 65535 ? (int)as_float(view[2]) : 65535);
    d->y1 = MIN(view[7] >> 16, as_float(view[3]) < 65535 ? (int)as_float(view[3]) : 65535);
    d->min_z = as_float(view[4]);
    d->max_z = as_float(view[5]);
    d->properties = rsd[4];
    d->depth_units = as_float(rsd[5]);
    d->depth_factor = as_float(rsd[6]);
    d->depth_clamp = as_float(rsd[7]);
    d->misc = rsd[8];
    d->stencil_misc = rsd[9];
    d->stencil[0] = rsd[10];
    d->stencil[1] = rsd[11];
    d->alpha_ref = as_float(rsd[12]);
    /* A shader that can change depth or coverage has to come before the tests. */
    d->early = !d->d.shader || (rsd[4] >> 10 & 1) ||
               ((rsd[4] >> 8 & 3) != 3 && !(rsd[4] >> 28 & 1) && !(rsd[4] >> 12 & 1) &&
                (rsd[9] >> 21 & 7) == 7 && !(rsd[4] >> 13 & 1));
    if (rsd[9] >> 17 & 1) {
        mali_fault(m, MALI_INVALID_ENC, "alpha to coverage");
    }
    for (int rt = 0; rt < f->targets; rt++) {
        Blend *b = &d->blend[rt];
        uint32_t q[4];

        mali_read(m, state + 64 + rt * 16, q, 16);
        b->shader = q[0] >> 1 & 1;
        b->enable = q[0] >> 9 & 1;
        b->srgb = q[0] >> 10 & 1;
        b->equation = q[2];
        b->constant = as_float(q[3]);
        if (b->shader && b->enable) {
            b->code = get_shader(f->c, m, q[2] | (uint64_t)q[3] << 32);
        }
        /* Either way of writing "the source": A + B * 0, or 0 + B * 1. */
        b->opaque = true;
        for (int half = 0; half < 2; half++) {
            uint32_t e = q[2] >> (12 * half) & 0xfff;

            b->opaque &= (e & 0x70f) == 0x102 && !(e >> 11) ? true : (e & 0xfff) == 0x921;
        }
        if (q[0] >> 8 & 1) {
            mali_fault(m, MALI_INVALID_ENC, "alpha to one");
        }
    }

    v.position = w[4] | (uint64_t)w[5] << 32;
    v.ccw = w[0] >> 5 & 1;
    v.cull_front = w[0] >> 6 & 1;
    v.cull_back = w[0] >> 7 & 1;

    mode = prim[0] & 0xff;
    first_provokes = prim[0] >> 15 & 1;
    count = prim[3] + 1;
    has_restart = prim[0] >> 19 & 3;
    if (count > 1 << 24) {
        mali_fault(m, MALI_DATA_INVALID, "%u indices", count);
    }
    index = keep(f->c, count * 4);
    switch (prim[0] >> 8 & 7) {
    case 0:
        for (uint32_t n = 0; n < count; n++) {
            index[n] = n;
        }
        restart = UINT32_MAX;
        has_restart = false;
        break;
    case 1: case 2: case 3: {
        int bytes = 1 << ((prim[0] >> 8 & 7) - 1);
        g_autofree uint8_t *raw = NULL;
        uint64_t at = prim[4] | (uint64_t)prim[5] << 32;

        for (uint32_t n = 0; n < count; n++) {
            uint32_t i = 0;

            mali_read(m, at + (uint64_t)n * bytes, &i, bytes);
            index[n] = i;
        }
        restart = (prim[0] >> 19 & 3) == 1 ? UINT32_MAX >> (32 - 8 * bytes) : prim[2];
        break;
    }
    default:
        mali_fault(m, MALI_INVALID_ENC, "index type");
    }

    for (uint32_t instance = 0; instance < size[5]; instance++) {
        uint32_t padded = (2 * (w[0] >> 21 & 7) + 1) << (w[0] >> 16 & 31), start = 0;

        v.base = instance * padded + (prim[0] >> 8 & 7 ? prim[1] : 0);
        for (uint32_t n = 0; n <= count; n++) {
            uint32_t *i = index + start, run = n - start;

            if (n < count && !(has_restart && index[n] == restart)) {
                continue;
            }
            switch (mode) {
            case 8:
                for (uint32_t k = 0; k + 2 < run; k += 3) {
                    add_triangle(&v, i[k], i[k + 1], i[k + 2], first_provokes ? 0 : 2);
                }
                break;
            case 10:
                for (uint32_t k = 0; k + 2 < run; k++) {
                    /* Every other one turns the other way round. */
                    if (k & 1) {
                        add_triangle(&v, i[k], i[k + 2], i[k + 1], first_provokes ? 0 : 1);
                    } else {
                        add_triangle(&v, i[k], i[k + 1], i[k + 2], first_provokes ? 0 : 2);
                    }
                }
                break;
            case 12: case 13:
                for (uint32_t k = 1; k + 1 < run; k++) {
                    add_triangle(&v, i[0], i[k], i[k + 1], first_provokes ? 1 : 2);
                }
                break;
            case 14:
                for (uint32_t k = 0; k + 3 < run; k += 4) {
                    add_triangle(&v, i[k], i[k + 1], i[k + 3], first_provokes ? 0 : 2);
                    add_triangle(&v, i[k + 1], i[k + 2], i[k + 3], first_provokes ? 0 : 2);
                }
                break;
            default:
                mali_fault(m, MALI_INVALID_ENC, "draw mode %d", mode);
            }
            start = n + 1;
        }
    }
}

static void load_target(Frame *f, uint64_t at, Target *t)
{
    uint32_t w[16];
    MaliMem *m = f->m;

    mali_read(m, at, w, sizeof(w));
    t->internal = w[0] >> 26;
    t->raw = t->internal == 0 || t->internal >= 32;
    t->write = w[1] & 1;
    t->format = w[1] >> 3 & 31;
    t->srgb = w[1] >> 14 & 1;
    t->swizzle = w[1] >> 16 & 0xfff;
    t->clean = w[1] >> 31;
    memcpy(t->clear, &w[12], 16);
    if (!t->raw) {
        for (int c = 0, at_bit = 0; c < 4; c++) {
            /* The clear colour has the tile's layout, with room for dithering bits. */
            static const uint8_t room[7][4] = {
                { 0 }, { 8, 8, 8, 8 }, { 10, 10, 10, 2 }, { 10, 10, 10, 2 }, { 8, 8, 8, 8 },
                { 10, 10, 10, 2 }, { 10, 10, 10, 2 },
            };
            int n = room[t->internal][c], used = MIN(t->internal == 3 && c < 3 ? 8 :
                                                     t->internal == 5 && c == 3 ? 2 :
                                                     tile_bits(t->internal, c), n);
            uint32_t v = w[12] >> at_bit & ((1 << n) - 1);
            float x;

            if (t->internal > 6) {
                mali_fault(m, MALI_INVALID_ENC, "tile format %u", t->internal);
            }
            x = fminf((v / (float)(1 << (n - used))) / ((1 << used) - 1), 1);
            if (t->srgb && c < 3) {                 /* blending is linear */
                x = x <= 0.04045f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f);
            }
            t->clear[c] = ((union { float f; uint32_t u; }){ x }).u;
            at_bit += n;
        }
    }
    if (!t->write) {
        return;
    }
    if (w[0] >> 24 & 1) {
        mali_fault(m, MALI_INVALID_ENC, "YUV render target");
    }
    if (t->raw) {
        t->bytes = t->format < 16 ? raw_bytes[t->format] : 0;
    } else {
        switch (t->format) {
        case 16: t->bytes = 1; break;
        case 17: case 20: case 21: case 28: t->bytes = 2; break;
        case 18: t->bytes = 3; break;
        case 19: case 24: t->bytes = 4; break;
        }
    }
    if (!t->bytes) {
        mali_fault(m, MALI_INVALID_ENC, "render target format %u", t->format);
    }
    switch (w[1] >> 10 & 3) {
    case 0: case 2:
        t->layout = (w[1] >> 10 & 3) ? 2 : 1;
        t->surface.ptr = w[8] | (uint64_t)w[9] << 32;
        t->surface.row = w[10];
        break;
    case 3:
        t->layout = 12;
        t->surface.ptr = w[4] | (uint64_t)w[5] << 32;
        t->surface.row = (f->width + 15) / 16 * 16;
        t->body = w[8] | (uint64_t)w[9] << 32;
        break;
    default:
        mali_fault(m, MALI_INVALID_ENC, "render target layout");
    }
}

static void load_zs(Frame *f, uint64_t at, uint32_t params)
{
    static const uint8_t bytes[16] = { [1] = 2, [2] = 3, [4 ... 7] = 4, [14] = 4, [15] = 8 };
    uint32_t w[16];
    int layout;

    mali_read(f->m, at, w, sizeof(w));
    layout = w[3] >> 4 & 3;
    f->z.write = params >> 18 & 1;
    f->z.clean = w[3] >> 10 & 1;
    f->z.format = w[3] & 15;
    f->z.bytes = bytes[f->z.format];
    f->z.layout = layout == 0 ? 1 : layout == 2 ? 2 : 12;
    f->z.surface.ptr = w[4] | (uint64_t)w[5] << 32;
    f->z.surface.row = w[6];
    if (layout == 3) {
        f->z.surface.row = (f->width + 15) / 16 * 16;
        f->z.body = w[8] | (uint64_t)w[9] << 32;
    }
    if (!f->z.bytes || !f->z.surface.ptr) {
        f->z.write = false;
    }
    /* Stencil in a surface of its own; its format says whether there is one. */
    if ((params >> 8 & 1) && (w[3] >> 16 & 15) && layout != 3) {
        f->s.write = true;
        f->s.clean = w[3] >> 10 & 1;
        f->s.bytes = 1;
        f->s.layout = (w[3] >> 20 & 3) == 2 ? 2 : 1;
        f->s.surface.ptr = w[8] | (uint64_t)w[9] << 32;
        f->s.surface.row = w[10];
        if ((w[3] >> 16 & 15) != 1) {
            mali_fault(f->m, MALI_INVALID_ENC, "stencil format %u", w[3] >> 16 & 15);
        }
    }
}

static void run_fragment(Chain *c, MaliMem *m, uint64_t job)
{
    Frame f = { .c = c, .m = m };
    uint32_t w[8], p[6], count;
    uint64_t tag, fbd, at, list;
    sigjmp_buf outer;

    mali_read(m, job + 32, w, sizeof(w));
    tag = w[2] | (uint64_t)w[3] << 32;
    fbd = tag & ~63ULL;
    if (!(tag & 1)) {
        mali_fault(m, MALI_INVALID_ENC, "framebuffer 0x%" PRIx64, tag);
    }
    mali_read(m, fbd + 32, p, sizeof(p));
    f.width = (p[0] & 0xffff) + 1;
    f.height = (p[0] >> 16) + 1;
    f.x0 = MAX(p[1] & 0xffff, (w[0] & 0xfff) * 16);
    f.y0 = MAX(p[1] >> 16, (w[0] >> 16 & 0xfff) * 16);
    f.x1 = MIN(MIN(p[2] & 0xffff, (w[1] & 0xfff) * 16 + 15), f.width - 1);
    f.y1 = MIN(MIN(p[2] >> 16, (w[1] >> 16 & 0xfff) * 16 + 15), f.height - 1);
    f.has_map = w[1] >> 31;
    f.map = w[4] | (uint64_t)w[5] << 32;
    f.map_row = w[6] & 0xff;
    if (p[3] & 7) {
        mali_fault(m, MALI_INVALID_ENC, "%u samples", 1 << (p[3] & 7));
    }
    f.targets = (p[3] >> 19 & 15) + 1;
    if (f.targets > MAX_TARGETS) {
        mali_fault(m, MALI_INVALID_ENC, "%d render targets", f.targets);
    }
    f.clear_s = p[4];
    f.clear_z = as_float(p[5]);
    if (p[4] & (1 << 9 | 1 << 19)) {
        mali_fault(m, MALI_INVALID_ENC, "depth or stencil preload");
    }
    at = fbd + 128;
    if (p[4] >> 21 & 1) {
        load_zs(&f, at, p[4]);
        at += 64;
    }
    for (int rt = 0; rt < f.targets; rt++) {
        load_target(&f, at + rt * 64, &f.target[rt]);
    }

    f.bins_x = (f.width + TILE - 1) / TILE;
    f.bins_y = (f.height + TILE - 1) / TILE;
    f.bins = g_new0(GArray *, f.bins_x * f.bins_y);
    f.triangles = g_array_new(false, false, sizeof(Triangle));
    memcpy(&outer, &m->fail, sizeof(outer));
    if (sigsetjmp(m->fail, 0)) {
        f.status = m->status;
    } else {
        list = rd64(m, fbd + 64);
        count = rd32(m, list);
        if (count != 0xa0000000 && (rd32(m, fbd + 60) & 0xffff) != 0x8000) {
            for (uint32_t n = 0; n < count; n++) {
                load_tiler_job(&f, rd64(m, list + LIST_FIRST + n * 8ULL));
            }
        }
        render(&f);
    }
    memcpy(&m->fail, &outer, sizeof(outer));
    for (int n = 0; n < f.bins_x * f.bins_y; n++) {
        if (f.bins[n]) {
            g_array_free(f.bins[n], true);
        }
    }
    g_free(f.bins);
    g_array_free(f.triangles, true);
    if (f.status) {
        m->status = f.status;                       /* already logged */
        siglongjmp(m->fail, 1);
    }
}

/* Chains. */

static void run_job(Chain *c, MaliMem *m, uint64_t job, int type)
{
    switch (type) {
    case 1: case 3:                                 /* nothing to do, or nothing cached */
        return;
    case 2: {
        uint64_t to = rd64(m, job + 32), value;

        switch (rd32(m, job + 40)) {
        case 3: value = 0; break;
        case 1: case 2: value = g_get_monotonic_time() * 13; break;
        default:
            mali_fault(m, MALI_INVALID_ENC, "write value type");
        }
        mali_write(m, to, &value, 8);
        return;
    }
    case 4: run_compute(c, m, job, false); return;
    case 5: run_compute(c, m, job, true); return;
    case 7: run_tiler(m, job); return;
    case 9: run_fragment(c, m, job); return;
    }
    mali_fault(m, MALI_INVALID_ENC, "job type %d", type);
}

uint32_t mali_run_chain(MaliMem *m, uint64_t head, uint64_t *tail)
{
    static const uint32_t done_status = MALI_DONE;
    static __thread MaliExec *exec;
    static __thread Chain chain;
    static __thread unsigned long *done;
    volatile uint64_t job = head;
    volatile bool again = true;
    uint32_t stop;

    if (!exec) {
        exec = qemu_memalign(64, sizeof(*exec));
        memset(exec, 0, sizeof(*exec));
        done = g_malloc(65536 / 8);
    }
    memset(done, 0, 65536 / 8);
    chain_init(&chain);
    chain.exec = exec;
    if (sigsetjmp(m->fail, 0)) {
        chain_done(&chain);
        *tail = job;
        return m->status;
    }
    /* Jobs run in order, except that one whose dependencies come later waits for them. */
    while (again) {
        bool waits = false, ran = false;

        job = head;
        while (job) {
            uint32_t w[8];
            unsigned index;

            mali_read(m, job, w, sizeof(w));
            index = w[4] >> 16;
            *tail = job;
            stop = mali_stopping(m);
            if (stop && !waits) {
                chain_done(&chain);
                return stop;
            }
            if (w[0] != MALI_DONE && !test_bit(index, done)) {
                uint16_t d1 = w[5], d2 = w[5] >> 16;

                if ((d1 && !test_bit(d1, done)) || (d2 && !test_bit(d2, done))) {
                    waits = true;
                } else {
                    run_job(&chain, m, job, w[4] >> 1 & 0x7f);
                    mali_write(m, job, &done_status, 4);
                    ran = true;
                }
            }
            if (!waits || w[0] == MALI_DONE) {
                set_bit(index, done);
            } else if (ran) {
                /* Marked below, once this job is known to have run. */
                uint32_t status = rd32(m, job);

                if (status == MALI_DONE) {
                    set_bit(index, done);
                }
            }
            job = w[6] | (uint64_t)w[7] << 32;
        }
        if (waits && !ran) {
            job = head;
            mali_fault(m, MALI_CONFIG_FAULT, "jobs wait for each other");
        }
        again = waits;
    }
    chain_done(&chain);
    return MALI_DONE;
}
