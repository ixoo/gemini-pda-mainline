/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mali-T880: what the registers (mali.c) and the job decoder (mali-job.c) share. */
#ifndef HW_ARM_MT6797_MALI_H
#define HW_ARM_MT6797_MALI_H

#include <setjmp.h>

typedef struct Mali Mali;

/* Job status codes, from the Panfrost driver's list. */
enum {
    MALI_DONE               = 0x01,
    MALI_STOPPED            = 0x03,
    MALI_TERMINATED         = 0x04,
    MALI_ACTIVE             = 0x08,
    MALI_CONFIG_FAULT       = 0x40,
    MALI_READ_FAULT         = 0x42,
    MALI_WRITE_FAULT        = 0x43,
    MALI_INVALID_PC         = 0x50,
    MALI_INVALID_ENC        = 0x51,
    MALI_DATA_INVALID       = 0x58,
    MALI_UNKNOWN            = 0x7f,
};

enum { MALI_EXEC = 1, MALI_READ = 2, MALI_WRITE = 3 };   /* as in AS_FAULTSTATUS */

#define MALI_TLB    256

/* One thread's view of the address space a job runs in. */
typedef struct MaliMem {
    Mali *g;
    int slot, as;
    int thread;                     /* unique among the threads of all slots */
    uint32_t seen;                  /* the MMU commands the TLB has followed */
    struct {
        uint64_t tag;               /* page address | access */
        uint8_t *host;
    } tlb[MALI_TLB];
    uint32_t status;                /* why fail was taken */
    sigjmp_buf fail;                /* where mali_fault() goes */
} MaliMem;

/* Ends the job with a fault. The text goes to the log with the job. */
G_NORETURN void mali_fault(MaliMem *m, uint32_t status, const char *fmt, ...)
    G_GNUC_PRINTF(3, 4);

/* Host address of a GPU address, good to the end of its 4 KiB page. */
uint8_t *mali_page(MaliMem *m, uint64_t va, int access);

static inline uint8_t *mali_ptr(MaliMem *m, uint64_t va, int access)
{
    uint64_t tag = (va & ~0xfffULL) | access;
    unsigned i = (va >> 12 ^ access << 6) % MALI_TLB;

    if (likely(m->tlb[i].tag == tag)) {
        return m->tlb[i].host + (va & 0xfff);
    }
    return mali_page(m, va, access);
}

void mali_read(MaliMem *m, uint64_t va, void *buf, size_t len);
void mali_write(MaliMem *m, uint64_t va, const void *buf, size_t len);

/* The guest's memory. */
uint8_t *mali_ram(MaliMem *m, uint64_t *size);

/* Whether the driver asked the slot to stop: a status to end with, or 0. */
uint32_t mali_stopping(MaliMem *m);

/*
 * Shaders run on 64 threads at once: an 8x8 block of pixels, or 64 vertices. A register
 * component is therefore 64 values.
 */
#define MALI_LANES  64

typedef union MaliVec {
    uint32_t u[MALI_LANES];
    int32_t i[MALI_LANES];
    float f[MALI_LANES];
} QEMU_ALIGNED(64) MaliVec;

/* A pixel format: see mali-format.c. */
typedef struct MaliFormat {
    uint8_t index, bytes;
    bool srgb;
    uint8_t order[4];               /* where each of RGBA comes from; 4 is 0, 5 is 1 */
} MaliFormat;

/* An attribute or varying, with its buffer. */
typedef struct MaliAttr {
    MaliFormat format;
    int32_t offset;
    uint8_t type, r, e, p;          /* of the buffer; type 0 is absent, 33 and up special */
    uint64_t base;
    uint32_t stride, size, numerator;
} MaliAttr;

typedef struct MaliSurface {
    uint64_t ptr;
    int32_t row, slice;
} MaliSurface;

typedef struct MaliTexture {
    uint32_t w, h, d, layers, levels, samples;
    uint8_t dim, layout;            /* 0 cube, 1-3 dimensions; 1 tiled, 2 linear, 12 AFBC */
    MaliFormat format;              /* with the texture's own swizzle in its order */
    MaliSurface *surface;           /* by layer, level, face, sample */
} MaliTexture;

typedef struct MaliSampler {
    bool mag_nearest, min_nearest, normalized;
    uint8_t mipmap, wrap[3], compare;
    float bias, min_lod, max_lod, border[4];
} MaliSampler;

typedef struct MaliShader MaliShader;
typedef struct MaliExec MaliExec;

/* What a draw gives its shader threads. */
typedef struct MaliDraw {
    MaliShader *shader;
    uint32_t uniform_count, ubo_count, attr_count, varying_count, texture_count, sampler_count;
    uint64_t push, ubos, tls;
    uint32_t tls_size;
    uint32_t offset_start;
    MaliAttr *attr, *varying;
    MaliTexture *texture;
    MaliSampler *sampler;
} MaliDraw;

struct MaliExec {
    MaliMem *m;
    const MaliDraw *d;
    MaliVec r[34][4];               /* 32 and 33: r28 and r29 as the texture unit reads them */
    MaliVec lanes;                  /* ~0 for each lane that executes now */
    uint64_t mask, all;             /* the same as bits; those the batch started with */
    uint64_t killed, cover;         /* discarded; really covered, not only helping */
    const MaliDraw *uniforms;       /* whose uniforms are in the registers */
    bool fragment;

    /* Vertex and compute threads. */
    uint32_t linear;                /* the first lane's number */
    MaliVec id[3][4];               /* local, group and global id */

    /* Fragment threads. */
    MaliVec b1, b2;                 /* perspective barycentrics of the second and third vertex */
    MaliVec x, y, z, w;
    uint32_t vertex[3], flat;       /* varying indices; the provoking one */
    bool front;
    float at_vertex[32][3][4];      /* varyings of this triangle, if the bit is set */
    uint32_t varyings_loaded;
    /* r0 and r1 hold the output; rt is the target, 0xff for depth and stencil alone. */
    void (*writeout)(MaliExec *e, uint64_t lanes, unsigned rt);
    void (*load_tile)(MaliExec *e, unsigned rt, bool raw, MaliVec out[4]);
    void *tile;
};

/* mali-shader.c */
MaliShader *mali_shader_load(MaliMem *m, uint64_t pc);
void mali_shader_free(MaliShader *s);
void mali_shader_run(MaliExec *e, const MaliShader *s, uint64_t lanes);

/* mali-format.c */
MaliFormat mali_format(MaliMem *m, uint32_t pixel_format);
/* Unpacks to RGBA: floats, or integers as they are. */
void mali_unpack(const MaliFormat *f, const uint8_t *p, float out[4]);
bool mali_format_is_int(const MaliFormat *f);
void mali_pack(const MaliFormat *f, uint8_t *p, const uint32_t in[4], bool from_float);
float mali_to_srgb(float linear);
/* The host address of a pixel of a surface. */
uint8_t *mali_texel(MaliMem *m, int layout, const MaliSurface *s, unsigned bytes, unsigned x,
                    unsigned y, int access);
/* op 1 samples with derivatives, 2 at a given LOD, 4 fetches. coord is s, t, r or ref, layer. */
void mali_sample(MaliExec *e, const MaliTexture *t, const MaliSampler *s, int op, int mode,
                 const MaliVec coord[4], const MaliVec *lod, float bias, const MaliVec offset[3],
                 MaliVec out[4]);

/* Runs a job chain; returns its status. *tail is the job it got to. */
uint32_t mali_run_chain(MaliMem *m, uint64_t head, uint64_t *tail);

#endif
