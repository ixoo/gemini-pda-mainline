/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mali-T880: a fragment job taken apart, for the tile renderer and for mali-metal.m. */
#ifndef HW_ARM_MT6797_MALI_FRAME_H
#define HW_ARM_MT6797_MALI_FRAME_H

#include "mali.h"

#define TILE        64
#define MAX_TARGETS 4

/* What a chain decoded: freed when it ends, however it ends. */
typedef struct Chain {
    GHashTable *shaders;            /* address -> MaliShader */
    GPtrArray *memory;
    MaliExec *exec;
} Chain;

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

/* Whether the job wants the 64x64 pixels at this place. */
bool mali_tile_enabled(const Frame *f, MaliMem *m, int tx, int ty);
extern bool mali_use_metal;         /* the machine's metal option */
/* mali-metal.m: draws the frame with the host's GPU, or returns false without a trace. */
bool mali_metal_render(const Frame *f);

#endif
