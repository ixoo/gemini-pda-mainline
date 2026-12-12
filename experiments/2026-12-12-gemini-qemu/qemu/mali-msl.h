/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The Metal side of mali-metal.m that does not depend on the shader: the same arithmetic as
 * mali-shader.c, mali-format.c and mali-job.c have. No preprocessor lines can be in here.
 */
#define MSL(...) #__VA_ARGS__
static const char msl_common[] = "#include <metal_stdlib>\n" MSL(
using namespace metal;

struct Args {
    uint push, vary, vary_count, width, height, min_max_z;
    float min_z, max_z;
    uint ubo[16], ubo_size[16], tex[16];
};
struct Tri { int x[3], y[3]; float z[3], w[3]; float area; int sign; uint flat, front; };

struct V { float4 pos [[position]]; uint tri [[flat]]; };

vertex V vs(uint id [[vertex_id]], constant Args &a [[buffer(0)]],
            device const Tri *tris [[buffer(4)]])
{
    V v;
    device const Tri &t = tris[id / 3];

    v.pos = float4(float(t.x[id % 3]) / float(a.width * 128) - 1,
                   1 - float(t.y[id % 3]) / float(a.height * 128), 0, 1);
    v.tri = id / 3;
    return v;
}

struct Env {
    device const uint *arena;
    device const uint *pages;
    device const uint *ram;
};

static float F(uint x) { return as_type<float>(x); }
static uint U(float x) { return as_type<uint>(x); }
static uint half_of(uint x, uint n) { return x >> (16 * n) & 0xffff; }
static float H(uint x, uint n) { return float(as_type<half>(ushort(half_of(x, n)))); }
static uint to_half(float x) { return uint(as_type<ushort>(half(x))); }
static uint B(bool x) { return x ? ~0u : 0u; }
static int to_s(float x) { return int(fmin(fmax(x, -2147483648.0f), 2147483520.0f)); }
static uint to_u(float x) { return uint(fmin(fmax(x, 0.0f), 4294967040.0f)); }

static uint fadd(uint a, uint b) { return U(F(a) + F(b)); }
static uint fmul(uint a, uint b) { return U(F(a) * F(b)); }
static uint fmin_(uint a, uint b) { return U(fmin(F(a), F(b))); }
static uint fmax_(uint a, uint b) { return U(fmax(F(a), F(b))); }
static uint fabsmin(uint a, uint b) { return U(fmin(fabs(F(a)), fabs(F(b)))); }
static uint fabsmax(uint a, uint b) { return U(fmax(fabs(F(a)), fabs(F(b)))); }
static uint mov(uint a, uint b) { return b; }
static uint froundeven(uint a, uint b) { return U(rint(F(a))); }
static uint froundaway(uint a, uint b) { return U(round(F(a))); }
static uint ftrunc(uint a, uint b) { return U(trunc(F(a))); }
static uint ffloor(uint a, uint b) { return U(floor(F(a))); }
static uint fceil(uint a, uint b) { return U(ceil(F(a))); }
static uint frcp(uint a, uint b) { return U(1.0f / F(a)); }
static uint frsqrt(uint a, uint b) { return U(1.0f / sqrt(F(a))); }
static uint fsqrt(uint a, uint b) { return U(sqrt(F(a))); }
static uint fexp2(uint a, uint b) { return U(exp2(F(a))); }
static uint flog2(uint a, uint b) { return U(log2(F(a))); }
static uint fsinpi(uint a, uint b) { return U(sinpi(F(a))); }
static uint fcospi(uint a, uint b) { return U(cospi(F(a))); }
static uint feq(uint a, uint b) { return B(F(a) == F(b)); }
static uint fne(uint a, uint b) { return B(F(a) != F(b)); }
static uint flt(uint a, uint b) { return B(F(a) < F(b)); }
static uint fle(uint a, uint b) { return B(F(a) <= F(b)); }
static uint f2i_rte(uint a, uint b) { return to_s(rint(F(a))); }
static uint f2i_rtz(uint a, uint b) { return to_s(F(a)); }
static uint f2i_rtn(uint a, uint b) { return to_s(floor(F(a))); }
static uint f2i_rtp(uint a, uint b) { return to_s(ceil(F(a))); }
static uint f2u_rte(uint a, uint b) { return to_u(rint(F(a))); }
static uint f2u_rtz(uint a, uint b) { return to_u(F(a)); }
static uint f2u_rtn(uint a, uint b) { return to_u(floor(F(a))); }
static uint f2u_rtp(uint a, uint b) { return to_u(ceil(F(a))); }
static uint iadd(uint a, uint b) { return a + b; }
static uint ishladd(uint a, uint b) { return (a << 1) + b; }
static uint isub(uint a, uint b) { return a - b; }
static uint ishlsub(uint a, uint b) { return (a << 1) - b; }
static uint iaddsat(uint a, uint b) { return addsat(int(a), int(b)); }
static uint uaddsat(uint a, uint b) { return addsat(a, b); }
static uint isubsat(uint a, uint b) { return subsat(int(a), int(b)); }
static uint usubsat(uint a, uint b) { return subsat(a, b); }
static uint imul(uint a, uint b) { return a * b; }
static uint imin(uint a, uint b) { return min(int(a), int(b)); }
static uint imax(uint a, uint b) { return max(int(a), int(b)); }
static uint umin(uint a, uint b) { return min(a, b); }
static uint umax(uint a, uint b) { return max(a, b); }
static uint iavg(uint a, uint b) { return hadd(int(a), int(b)); }
static uint uavg(uint a, uint b) { return hadd(a, b); }
static uint iravg(uint a, uint b) { return rhadd(int(a), int(b)); }
static uint uravg(uint a, uint b) { return rhadd(a, b); }
static uint iasr(uint a, uint b) { return int(a) >> (b & 31); }
static uint ilsr(uint a, uint b) { return a >> (b & 31); }
static uint ishl(uint a, uint b) { return a << (b & 31); }
static uint iand(uint a, uint b) { return a & b; }
static uint ior(uint a, uint b) { return a | b; }
static uint inand(uint a, uint b) { return ~(a & b); }
static uint inor(uint a, uint b) { return ~(a | b); }
static uint iandnot(uint a, uint b) { return a & ~b; }
static uint iornot(uint a, uint b) { return a | ~b; }
static uint ixor(uint a, uint b) { return a ^ b; }
static uint inxor(uint a, uint b) { return ~(a ^ b); }
static uint iclz(uint a, uint b) { return clz(a); }
static uint ipopcnt(uint a, uint b) { return popcount(a); }
static uint iabsdiff(uint a, uint b) { return absdiff(int(a), int(b)); }
static uint uabsdiff(uint a, uint b) { return absdiff(a, b); }
static uint ieq(uint a, uint b) { return B(a == b); }
static uint ine(uint a, uint b) { return B(a != b); }
static uint ult(uint a, uint b) { return B(a < b); }
static uint ule(uint a, uint b) { return B(a <= b); }
static uint ilt(uint a, uint b) { return B(int(a) < int(b)); }
static uint ile(uint a, uint b) { return B(int(a) <= int(b)); }
static uint i2f(uint a, uint b) { return U(float(int(a))); }
static uint u2f(uint a, uint b) { return U(float(a)); }

static float outmod(float x, int mod)
{
    return mod == 1 ? fmax(x, 0.0f) : mod == 2 ? fmin(fmax(x, -1.0f), 1.0f) :
           mod == 3 ? fmin(fmax(x, 0.0f), 1.0f) : x;
}

static uint ubo_word(Env e, constant Args &a, uint n, uint at)
{
    return at < a.ubo_size[n] ? e.arena[a.ubo[n] + at / 4] : 0;
}

/* Weights of the second and third vertex, perspective or not, at a pixel. */
struct At { float x, y, z, w, b1, b2; };

static float weight(device const Tri &t, int a, int b, int2 p)
{
    long ex = t.x[b] - t.x[a], ey = t.y[b] - t.y[a];

    return float((ex * (p.y * 256 + 128 - t.y[a]) - ey * (p.x * 256 + 128 - t.x[a])) * t.sign) /
           t.area;
}

static At place(device const Tri &t, constant Args &a, float2 pos)
{
    At p;
    float l1 = weight(t, 2, 0, int2(pos)), l2 = weight(t, 0, 1, int2(pos)), r;

    p.x = pos.x;
    p.y = pos.y;
    p.w = t.w[0] + l1 * (t.w[1] - t.w[0]) + l2 * (t.w[2] - t.w[0]);
    p.z = t.z[0] + l1 * (t.z[1] - t.z[0]) + l2 * (t.z[2] - t.z[0]);
    p.z = fmin(fmax(p.z, fmin(fmin(t.z[0], t.z[1]), t.z[2])), fmax(fmax(t.z[0], t.z[1]), t.z[2]));
    r = 1 / p.w;
    p.b1 = l1 * t.w[1] * r;
    p.b2 = l2 * t.w[2] * r;
    return p;
}

static float4 varying(Env e, constant Args &a, device const Tri &t, uint tri, uint n, At p,
                      bool flat)
{
    uint at = a.vary + (tri * a.vary_count + n) * 12;
    float4 v[3];

    for (int k = 0; k < 3; k++) {
        for (int c = 0; c < 4; c++) {
            v[k][c] = F(e.arena[at + k * 4 + c]);
        }
    }
    return flat ? v[t.flat] : v[0] + p.b1 * (v[1] - v[0]) + p.b2 * (v[2] - v[0]);
}

/* Textures. What is in T comes from the descriptors and is a constant in the shader. */
struct T {
    int levels, layout, channels, srgb;
    int4 order;
    int wrap_s, wrap_t, normalized, mag_nearest, min_nearest, mipmap;
    float bias, min_lod, max_lod;
    float4 border;
};

static uint word(Env e, uint surface, uint at)
{
    uint o = e.arena[surface + 1] + at;

    return e.ram[(e.pages[e.arena[surface] + (o >> 12)] << 10) + ((o & 0xfff) >> 2)];
}

static uint tile_order(uint x, uint y)
{
    uint v = x ^ y;

    v = (v & 1) | (v & 2) << 1 | (v & 4) << 2 | (v & 8) << 3;
    y = (y & 1) | (y & 2) << 1 | (y & 4) << 2 | (y & 8) << 3;
    return v | y << 1;
}

static float from_srgb(float x)
{
    return x <= 0.04045f ? x / 12.92f : pow((x + 0.055f) / 1.055f, 2.4f);
}

/* The bytes of a texel, as numbers. */
static float4 raw_texel(Env e, thread const T &t, uint s, uint x, uint y)
{
    uint row = e.arena[s + 2], at, w;

    if (t.layout == 1) {
        at = (y >> 4) * row + (((x >> 4) << 8) + tile_order(x & 15, y & 15)) * t.channels;
    } else if (t.layout == 2) {
        at = y * row + x * t.channels;
    } else {
        uint offset = word(e, s, (y >> 4) * row + (x >> 4) * 16);

        if (!offset) {
            return 0;
        }
        at = offset + ((y & 15) * 16 + (x & 15)) * t.channels;
    }
    w = word(e, s, at) >> (8 * ((e.arena[s + 1] + at) & 3));
    return float4(w & 255, t.channels > 1 ? w >> 8 & 255 : 0, t.channels > 2 ? w >> 16 & 255 : 0,
                  t.channels > 3 ? w >> 24 : 0);
}

static float4 reorder(thread const T &t, float4 v)
{
    float raw[6] = { v.x, v.y, v.z, v.w, 0, 1 };

    return float4(raw[t.order.x], raw[t.order.y], raw[t.order.z], raw[t.order.w]);
}

static int wrap(int mode, int x, int size)
{
    if (mode == 8) {
        x %= size;
        return x < 0 ? x + size : x;
    }
    if (mode == 11) {
        return x < 0 || x >= size ? -1 : x;
    }
    if (mode == 12) {
        x %= 2 * size;
        x = x < 0 ? x + 2 * size : x;
        return x < size ? x : 2 * size - 1 - x;
    }
    if (mode >= 13) {
        x = x < 0 ? -x - 1 : x;
        if (mode == 15 && x >= size) {
            return -1;
        }
    }
    return clamp(x, 0, size - 1);
}

static float4 sample_level(Env e, thread const T &t, uint tex, int level, float2 uv, bool nearest)
{
    int2 size = max(int2(e.arena[tex] >> level, e.arena[tex + 1] >> level), 1), at, frac = 0;
    uint s = tex + 2 + level * 3;
    float4 sum = 0, done = 0;

    if (t.normalized) {
        uv *= float2(size);
    }
    uv = select(float2(0), clamp(uv, -4194304.0f, 4194304.0f), isfinite(uv));
    if (nearest) {
        at = int2(floor(uv));
    } else {
        int2 f = int2(floor(uv * 256 - 128 + 0.5f));

        at = f >> 8;
        frac = f & 255;
    }
    for (int k = 0; k < (nearest ? 1 : 4); k++) {
        int weight = (k & 1 ? frac.x : 256 - frac.x) * (k >> 1 ? frac.y : 256 - frac.y);
        int x, y;

        if (!weight) {
            continue;
        }
        x = wrap(t.wrap_s, at.x + (k & 1), size.x);
        y = wrap(t.wrap_t, at.y + (k >> 1), size.y);
        if (x < 0 || y < 0) {
            done += t.border * (weight / 65536.0f);
        } else {
            float4 v = raw_texel(e, t, s, x, y);

            if (t.srgb) {
                v *= 1 / 255.0f;
                v = float4(from_srgb(v.x), from_srgb(v.y), from_srgb(v.z), v.w);
                done += reorder(t, v) * (weight / 65536.0f);
            } else {
                sum += v * float(weight);           /* whole numbers until the end */
            }
        }
    }
    return t.srgb ? done : done + reorder(t, sum * (1 / (255.0f * 65536)));
}

static float lod_of(float2 dx, float2 dy)
{
    float rho = fmax(dot(dx, dx), dot(dy, dy));

    return rho > 0 && isfinite(rho) ? 0.5f * log2(rho) : -126;
}

static float4 sample(Env e, thread const T &t, uint tex, float2 uv, float lod)
{
    float x = fmin(fmax(lod + t.bias, t.min_lod), t.max_lod);
    bool minify = lod + t.bias > 0;

    x = fmin(fmax(x, 0.0f), float(t.levels - 1));
    if (t.mipmap >= 2 && x != floor(x)) {
        float f = round((x - floor(x)) * 256) / 256;
        float4 v = sample_level(e, t, tex, int(x), uv, minify ? t.min_nearest : t.mag_nearest);

        if (f > 0) {
            v += (sample_level(e, t, tex, int(x) + 1, uv, t.min_nearest) - v) * f;
        }
        return v;
    }
    return sample_level(e, t, tex, int(rint(x)), uv, minify ? t.min_nearest : t.mag_nearest);
}

static float4 fetch(Env e, thread const T &t, uint tex, int2 at, int level)
{
    int2 size = max(int2(e.arena[tex] >> level, e.arena[tex + 1] >> level), 1);
    float4 v;

    if (level < 0 || level >= t.levels || any(at < 0) || any(at >= size)) {
        return 0;
    }
    v = raw_texel(e, t, tex + 2 + level * 3, at.x, at.y) * (1 / 255.0f);
    if (t.srgb) {
        v = float4(from_srgb(v.x), from_srgb(v.y), from_srgb(v.z), v.w);
    }
    return reorder(t, v);
}

/* Blending. */
static float blend_one(uint f, float constant_, float src, float dst, float src_a, float dst_a)
{
    uint ka = f & 3, kb = f >> 4 & 3, kc = f >> 8 & 7;
    float a = ka == 2 ? src : ka == 3 ? dst : 0;
    float b = kb == 0 ? src - dst : kb == 1 ? src + dst : kb == 2 ? src : dst;
    float c = kc == 2 ? src : kc == 3 ? dst : kc == 4 ? 2 * src : kc == 5 ? src_a :
              kc == 6 ? dst_a : kc == 7 ? constant_ : 0;

    a = f >> 3 & 1 ? -a : a;
    b = f >> 7 & 1 ? -b : b;
    c = f >> 11 & 1 ? 1 - c : c;
    return a + b * c;
}

static float4 blend(uint eq, float constant_, bool opaque, float4 top, bool srgb, float4 src,
                    float4 dst)
{
    float4 out = dst;

    src = fmin(fmax(src, 0.0f), 1.0f);
    for (int c = 0; c < 4; c++) {
        float v;

        if (!(eq >> (28 + c) & 1)) {
            continue;
        }
        v = opaque ? src[c] : blend_one(c < 3 ? eq & 0xfff : eq >> 12 & 0xfff, constant_, src[c],
                                        dst[c], src.w, dst.w);
        if (!srgb || c == 3) {
            v = rint(fmin(fmax(v, 0.0f), 1.0f) * top[c]) * (1 / top[c]);
        }
        out[c] = v;
    }
    return out;
}

struct Out { float4 color [[color(0)]]; uint touched [[color(1)]]; };

/* The end of a tile: the pixels go to the guest's memory, as write_tile() puts them. */
struct Store {
    uint width, height, x0, y0, x1, y1;
    uint layout, row, clean, srgb, swizzle;
    uint tiles, tiles_x;
    uint surface, body, offset;
};

static float to_srgb(float x)
{
    x = fmin(fmax(x, 0.0f), 1.0f);
    return x <= 0.0031308f ? x * 12.92f : 1.055f * pow(x, 1 / 2.4f) - 0.055f;
}

static void put(Env e, device uint *ram, uint surface, uint at, uint v)
{
    uint o = e.arena[surface + 1] + at;

    ram[(e.pages[e.arena[surface] + (o >> 12)] << 10) + ((o & 0xfff) >> 2)] = v;
}

kernel void store(uint2 part [[thread_position_in_grid]], constant Store &s [[buffer(0)]],
                  device const uint *arena [[buffer(1)]], device const uint *pages [[buffer(2)]],
                  device uint *ram [[buffer(3)]], texture2d<float> color [[texture(0)]],
                  texture2d<uint> touched [[texture(1)]])
{
    Env e = { arena, pages, ram };
    uint2 p = part * 16;
    uint w = min(16u, s.width - p.x), h = min(16u, s.height - p.y), n, any = s.clean;

    if (p.x > s.x1 || p.y > s.y1 || p.x + 15 < s.x0 || p.y + 15 < s.y0 ||
        !arena[s.tiles + p.y / 64 * s.tiles_x + p.x / 64]) {
        return;
    }
    for (uint i = 0; i < 256 && !any; i++) {
        any = i % 16 < w && i / 16 < h ? touched.read(p + uint2(i % 16, i / 16)).x : 0;
    }
    if (!any) {
        return;
    }
    n = part.y * (s.row / 16) + part.x;
    if (s.layout == 12) {
        uint at = part.y * s.row + part.x * 16;
        ulong sizes = 0x0041041041041041;

        put(e, ram, s.surface, at, s.offset + n * 1024);
        put(e, ram, s.surface, at + 4, uint(sizes));
        put(e, ram, s.surface, at + 8, uint(sizes >> 32) | 1u << 28 | 1u << 2);
        put(e, ram, s.surface, at + 12, 0x04104104 >> 2);
    }
    for (uint y = 0; y < h; y++) {
        for (uint x = 0; x < w; x++) {
            float4 c = color.read(p + uint2(x, y));
            uint v = 0;

            for (int k = 0; k < 4; k++) {
                uint from = s.swizzle >> (3 * k) & 7;
                float f = from < 4 ? c[from] : from == 5;

                f = s.srgb && from < 3 ? to_srgb(f) : f;
                v |= uint(rint(fmin(fmax(f, 0.0f), 1.0f) * 255)) << (8 * k);
            }
            if (s.layout == 12) {
                put(e, ram, s.body, n * 1024 + (y * 16 + x) * 4, v);
            } else if (s.layout == 1) {
                put(e, ram, s.surface, part.y * s.row + (part.x * 256 + tile_order(x, y)) * 4, v);
            } else {
                put(e, ram, s.surface, (p.y + y) * s.row + (p.x + x) * 4, v);
            }
        }
    }
}
);
