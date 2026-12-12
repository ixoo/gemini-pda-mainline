/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mali-T880: a decoded shader, for the interpreter and for mali-metal.m. */
#ifndef HW_ARM_MT6797_MALI_SHADER_H
#define HW_ARM_MT6797_MALI_SHADER_H

#include "mali.h"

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

enum { UNIT_BRANCH, UNIT_ALU, UNIT_LS, UNIT_TEX, UNIT_NONE };

struct Op {
    void (*run)(MaliExec *e, const Op *op);
    uint8_t unit;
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

/* How an operation takes its sources and gives its result. */
enum { FF = 1, FS = 2, SF = 4, UF = 8, SS = 16, UU = 32, MASK_OUT = 64, CSEL = 128 };

#define DOT(n)      (0x10 | (n))
#define ALL(n)      (0x20 | (n))
#define ANY(n)      (0x40 | (n))

#endif
