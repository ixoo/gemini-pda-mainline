/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Mali-T880 MP4: registers, power, MMU and job slots, as the unmodified Panfrost driver
 * uses them. The jobs themselves are in mali-job.c.
 *
 * Each job slot has a host thread. It never takes the big QEMU lock: it reports through a
 * bottom half, and the registers it needs are copied when a job starts or read under
 * Mali.lock.
 */
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/main-loop.h"
#include "qemu/thread.h"
#include "qemu/timer.h"
#include "system/cpu-timers.h"
#include "system/runstate.h"
#include "hw/core/boards.h"
#include "gemini.h"
#include "mali.h"

#define SLOTS       3
#define SPACES      8
#define PATIENCE    (150 * SCALE_MS)    /* how long a job runs before the guest waits for it */

#define JS(j, r)    ((0x1800 + (j) * 0x80 + (r)) / 4)
#define AS(n, r)    ((0x2400 + (n) * 0x40 + (r)) / 4)

enum { GPU_INT = 0x20, JOB_INT = 0x1000, MMU_INT = 0x2000 };   /* raw, clear, mask, status */
enum { JS_HEAD = 0, JS_TAIL = 8, JS_AFFINITY = 0x10, JS_CONFIG = 0x18, JS_COMMAND = 0x20,
       JS_STATUS = 0x24, JS_NEXT = 0x40 };
enum { AS_TRANSTAB = 0, AS_COMMAND = 0x18, AS_FAULTSTATUS = 0x1c, AS_FAULTADDRESS = 0x20,
       AS_TRANSCFG = 0x30 };

#define INT_RESET_DONE      (1 << 8)
#define INT_POWER_CHANGED   (3 << 9)
#define INT_SAMPLE_DONE     (1 << 16)
#define INT_CLEAN_DONE      (1 << 17)

typedef struct Slot {
    Mali *g;
    QemuThread thread;
    MaliMem mem;
    /* Under Mali.lock. */
    uint64_t head, tail;
    uint32_t stop;              /* the status to stop with, or 0 */
    uint32_t status;            /* of the finished chain, until the bottom half takes it */
    bool running;
} Slot;

struct Mali {
    MtBlk b;
    qemu_irq mmu_irq, gpu_irq;
    QEMUBH *bh;
    QEMUTimer *slow;
    bool waiting;               /* the guest's clock stands still */
    uint8_t *ram;
    uint64_t ram_size;

    QemuMutex lock;
    QemuCond work, idle, mmu;
    Slot slot[SLOTS];
    /* What the MMU does now, set by AS_COMMAND; under lock. */
    struct {
        uint64_t transtab;
        uint32_t commands;      /* how many it has had */
        bool faulted;
        uint32_t fault_status;
        uint64_t fault_address;
    } as[SPACES];
};

/* The job side. */

void mali_fault(MaliMem *m, uint32_t status, const char *fmt, ...)
{
    g_autofree char *text = NULL;
    va_list ap;

    va_start(ap, fmt);
    text = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    if (status > MALI_ACTIVE) {
        qemu_log_mask(LOG_GUEST_ERROR | LOG_UNIMP, "mali: slot %d as %d: fault 0x%02x: %s\n",
                      m->slot, m->as, status, text);
    }
    m->status = status;
    siglongjmp(m->fail, 1);
}

uint32_t mali_stopping(MaliMem *m)
{
    return qatomic_read(&m->g->slot[m->slot].stop);
}

/* Walks the tables. Returns the host page, or NULL with the fault's level and kind. */
static uint8_t *walk(Mali *g, uint64_t transtab, uint64_t va, int access, uint32_t *fault)
{
    uint64_t table = transtab & ~0xfffULL, entry;

    if ((transtab & 3) != 3 || va >> 48) {
        *fault = 0xc0;
        return NULL;
    }
    for (int level = 0; level < 4; level++) {
        int shift = 39 - 9 * level;
        uint64_t at = table - GEMINI_RAM_BASE + (va >> shift & 0x1ff) * 8, pa;

        if (at >= g->ram_size) {
            *fault = 0xd0 + level;              /* bus fault on the table */
            return NULL;
        }
        entry = qatomic_read((uint64_t *)(g->ram + at));
        switch (entry & 3) {
        case 3:
            table = entry & MAKE_64BIT_MASK(12, 36);
            continue;
        case 1:
            /* Bits 6 and 7 allow reads and writes. */
            if (!(entry >> (access == MALI_WRITE ? 7 : 6) & 1)) {
                *fault = 0xc8 + level;
                return NULL;
            }
            pa = (entry & MAKE_64BIT_MASK(shift, 48 - shift)) |
                 (va & ((1ULL << shift) - 1) & ~0xfffULL);
            if (pa - GEMINI_RAM_BASE >= g->ram_size) {
                *fault = 0x80;
                return NULL;
            }
            return g->ram + (pa - GEMINI_RAM_BASE);
        }
        *fault = 0xc0 + level;
        return NULL;
    }
    *fault = 0xc3;
    return NULL;
}

/*
 * A miss. A page fault waits for the driver: it maps the page and gives the MMU a command,
 * or it disables the address space, which ends the job.
 */
uint8_t *mali_page(MaliMem *m, uint64_t va, int access)
{
    Mali *g = m->g;
    Slot *s = &g->slot[m->slot];
    unsigned i = (va >> 12 ^ access << 6) % MALI_TLB;
    uint32_t fault = 0;
    uint8_t *host;

    qemu_mutex_lock(&g->lock);
    for (;;) {
        if (m->seen != g->as[m->as].commands) {
            m->seen = g->as[m->as].commands;
            memset(m->tlb, 0, sizeof(m->tlb));
        }
        host = walk(g, g->as[m->as].transtab, va, access, &fault);
        if (host) {
            break;
        }
        if (s->stop || (g->as[m->as].transtab & 3) != 3) {
            uint32_t status = s->stop ?: fault;

            qemu_mutex_unlock(&g->lock);
            mali_fault(m, status, "no mapping for 0x%" PRIx64, va);
        }
        if (!g->as[m->as].faulted) {
            g->as[m->as].faulted = true;
            g->as[m->as].fault_status = fault | access << 8;
            g->as[m->as].fault_address = va;
            qemu_bh_schedule(g->bh);
        }
        qemu_cond_wait(&g->mmu, &g->lock);
    }
    qemu_mutex_unlock(&g->lock);
    m->tlb[i].tag = (va & ~0xfffULL) | access;
    m->tlb[i].host = host;
    return host + (va & 0xfff);
}

void mali_read(MaliMem *m, uint64_t va, void *buf, size_t len)
{
    while (len) {
        size_t n = MIN(len, 0x1000 - (va & 0xfff));

        memcpy(buf, mali_ptr(m, va, MALI_READ), n);
        va += n;
        buf += n;
        len -= n;
    }
}

void mali_write(MaliMem *m, uint64_t va, const void *buf, size_t len)
{
    while (len) {
        size_t n = MIN(len, 0x1000 - (va & 0xfff));

        memcpy(mali_ptr(m, va, MALI_WRITE), buf, n);
        va += n;
        buf += n;
        len -= n;
    }
}

uint8_t *mali_ram(MaliMem *m, uint64_t *size)
{
    *size = m->g->ram_size;
    return m->g->ram;
}

static void *slot_thread(void *opaque)
{
    Slot *s = opaque;
    Mali *g = s->g;
    uint64_t head, tail;
    uint32_t status;

    qemu_mutex_lock(&g->lock);
    for (;;) {
        while (!s->running || s->status) {
            qemu_cond_wait(&g->work, &g->lock);
        }
        head = tail = s->head;
        s->mem.seen = g->as[s->mem.as].commands;
        memset(s->mem.tlb, 0, sizeof(s->mem.tlb));
        qemu_mutex_unlock(&g->lock);

        status = mali_run_chain(&s->mem, head, &tail);

        qemu_mutex_lock(&g->lock);
        s->tail = tail;
        s->status = status;
        qemu_bh_schedule(g->bh);
        qemu_cond_broadcast(&g->idle);
    }
    return NULL;
}

/* The register side, under the big QEMU lock. */

static void update_irqs(Mali *g)
{
    uint32_t *r = g->b.regs;

    qemu_set_irq(g->b.irq, (r[JOB_INT / 4] & r[JOB_INT / 4 + 2]) != 0);
    qemu_set_irq(g->mmu_irq, (r[MMU_INT / 4] & r[MMU_INT / 4 + 2]) != 0);
    qemu_set_irq(g->gpu_irq, (r[GPU_INT / 4] & r[GPU_INT / 4 + 2]) != 0);
}

/*
 * This GPU is far slower than the real one, and Panfrost gives a job half a second. So when
 * a job takes long, the guest's clock stops until it is done. Its CPUs keep running.
 */
static void mali_slow(void *opaque)
{
    Mali *g = opaque;

    if (runstate_is_running()) {
        g->waiting = true;
        cpu_disable_ticks();
    }
}

static void mali_hurry(Mali *g)
{
    bool running = false;

    if (g->waiting) {
        g->waiting = false;
        if (runstate_is_running()) {
            cpu_enable_ticks();
            qemu_clock_notify(QEMU_CLOCK_VIRTUAL);
        }
    }
    for (int j = 0; j < SLOTS; j++) {
        running |= g->slot[j].running;
    }
    if (running) {
        timer_mod(g->slow, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + PATIENCE);
    } else {
        timer_del(g->slow);
    }
}

/* Moves the waiting job into the slot, if there is one and the slot is free. */
static void start_next(Mali *g, int j)
{
    uint32_t *r = g->b.regs;
    Slot *s = &g->slot[j];

    if (r[JS(j, JS_NEXT + JS_COMMAND)] != 1 || s->running ||
        (r[JOB_INT / 4] & 1 << (j + 16))) {
        return;
    }
    for (int i = JS_HEAD; i <= JS_CONFIG; i += 4) {
        r[JS(j, i)] = r[JS(j, JS_NEXT + i)];
    }
    r[JS(j, JS_TAIL)] = r[JS(j, JS_HEAD)];
    r[JS(j, JS_TAIL + 4)] = r[JS(j, JS_HEAD + 4)];
    r[JS(j, JS_NEXT + JS_COMMAND)] = 0;
    r[JS(j, JS_STATUS)] = MALI_ACTIVE;

    qemu_mutex_lock(&g->lock);
    s->head = r[JS(j, JS_HEAD)] | (uint64_t)r[JS(j, JS_HEAD + 4)] << 32;
    s->mem.as = r[JS(j, JS_CONFIG)] & 7;
    s->stop = s->status = 0;
    s->running = true;
    qemu_cond_broadcast(&g->work);
    qemu_mutex_unlock(&g->lock);
    if (!timer_pending(g->slow) && !g->waiting) {
        timer_mod(g->slow, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + PATIENCE);
    }
}

/* Takes what the job threads left: finished chains and page faults. */
static void mali_bh(void *opaque)
{
    Mali *g = opaque;
    uint32_t *r = g->b.regs;

    qemu_mutex_lock(&g->lock);
    for (int j = 0; j < SLOTS; j++) {
        Slot *s = &g->slot[j];

        if (s->running && s->status) {
            r[JS(j, JS_STATUS)] = s->status;
            r[JS(j, JS_TAIL)] = s->tail;
            r[JS(j, JS_TAIL + 4)] = s->tail >> 32;
            r[JOB_INT / 4] |= 1u << (s->status == MALI_DONE ? j : j + 16);
            s->running = false;
            s->status = 0;
        }
    }
    for (int n = 0; n < SPACES; n++) {
        if (g->as[n].faulted && !(r[MMU_INT / 4] & 1 << n)) {
            r[AS(n, AS_FAULTSTATUS)] = g->as[n].fault_status;
            r[AS(n, AS_FAULTADDRESS)] = g->as[n].fault_address;
            r[AS(n, AS_FAULTADDRESS + 4)] = g->as[n].fault_address >> 32;
            r[MMU_INT / 4] |= 1 << n;
        }
    }
    qemu_mutex_unlock(&g->lock);
    for (int j = 0; j < SLOTS; j++) {
        start_next(g, j);
    }
    mali_hurry(g);
    update_irqs(g);
}

/* Stops everything and waits for the threads, which do not need the big lock to stop. */
static void quiesce(Mali *g)
{
    qemu_mutex_lock(&g->lock);
    for (int j = 0; j < SLOTS; j++) {
        Slot *s = &g->slot[j];

        qatomic_set(&s->stop, MALI_TERMINATED);
        qemu_cond_broadcast(&g->mmu);
        while (s->running && !s->status) {
            qemu_cond_wait(&g->idle, &g->lock);
        }
        s->running = false;
        s->status = 0;
    }
    memset(g->as, 0, sizeof(g->as));
    qemu_mutex_unlock(&g->lock);
}

static void mmu_command(Mali *g, int n)
{
    uint32_t *r = g->b.regs;

    qemu_mutex_lock(&g->lock);
    g->as[n].transtab = r[AS(n, AS_TRANSTAB)] | (uint64_t)r[AS(n, AS_TRANSTAB + 4)] << 32;
    g->as[n].commands++;
    g->as[n].faulted = false;
    qemu_cond_broadcast(&g->mmu);
    qemu_mutex_unlock(&g->lock);
}

static void slot_command(Mali *g, int j, uint32_t cmd)
{
    Slot *s = &g->slot[j];
    bool flag = g->b.regs[JS(j, JS_CONFIG)] >> 11 & 1;

    if (cmd >= 4) {             /* the _0 and _1 forms are for one chain flag only */
        if ((cmd >= 6) != flag) {
            return;
        }
        cmd = 2 + (cmd & 1);
    }
    if (cmd == 2 || cmd == 3) {
        qemu_mutex_lock(&g->lock);
        qatomic_set(&s->stop, cmd == 2 ? MALI_STOPPED : MALI_TERMINATED);
        qemu_cond_broadcast(&g->mmu);
        qemu_mutex_unlock(&g->lock);
    }
}

static void gpu_command(Mali *g, uint32_t cmd)
{
    uint32_t *r = g->b.regs;

    switch (cmd) {
    case 1: case 2:
        device_cold_reset(DEVICE(g));
        r[GPU_INT / 4] |= INT_RESET_DONE;
        break;
    case 4:
        r[GPU_INT / 4] |= INT_SAMPLE_DONE;      /* the counters themselves stay as they are */
        break;
    case 7: case 8:
        r[GPU_INT / 4] |= INT_CLEAN_DONE;
        break;
    }
}

static uint32_t mali_mmio_read(MtBlk *b, uint32_t off)
{
    uint32_t *r = b->regs;
    uint64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    switch (off) {
    case GPU_INT + 0xc: case JOB_INT + 0xc: case MMU_INT + 0xc:
        return r[off / 4 - 3] & r[off / 4 - 1];
    case 0x90: return now * 442 / 1000;                 /* cycles */
    case 0x94: return (now * 442 / 1000) >> 32;
    case 0x98: return now * 13 / 1000;                  /* the system counter */
    case 0x9c: return (now * 13 / 1000) >> 32;
    }
    return r[off / 4];
}

static void mali_mmio_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    Mali *g = (Mali *)b;
    uint32_t *r = b->regs;

    if (off >= 0x1800 && off < 0x1800 + SLOTS * 0x80) {
        int j = (off - 0x1800) / 0x80;

        switch (off % 0x80) {
        case JS_COMMAND:
            r[off / 4] = 0;
            slot_command(g, j, val);
            break;
        case JS_NEXT + JS_COMMAND:
            start_next(g, j);
            break;
        }
        return;
    }
    if (off >= 0x2400 && off < 0x2400 + SPACES * 0x40) {
        if (off % 0x40 == AS_COMMAND) {
            r[off / 4] = 0;
            /* A lock only announces the change that the next command completes. */
            if (val && val != 2) {
                mmu_command(g, (off - 0x2400) / 0x40);
            }
        }
        return;
    }
    switch (off) {
    case GPU_INT + 4: case JOB_INT + 4: case MMU_INT + 4:
        r[off / 4] = 0;
        r[off / 4 - 1] &= ~val;
        if (off == JOB_INT + 4) {
            /* The slot states are sampled when an interrupt is cleared. */
            for (int j = 0; j < SLOTS; j++) {
                uint32_t mask = 0x10001 << j, state = 0;

                if (val & mask) {
                    start_next(g, j);
                    state = (r[JS(j, JS_STATUS)] == MALI_ACTIVE) << j |
                            (r[JS(j, JS_NEXT + JS_COMMAND)] == 1) << (j + 16);
                    r[0x1010 / 4] = (r[0x1010 / 4] & ~mask) | state;
                }
            }
        }
        qemu_bh_schedule(g->bh);                /* a held-back MMU fault */
        break;
    case GPU_INT + 8: case JOB_INT + 8: case MMU_INT + 8:
        break;
    case 0x30:
        r[off / 4] = 0;
        gpu_command(g, val);
        break;
    case 0x180: case 0x190: case 0x1a0:
        r[(off - 0x40) / 4] |= val & r[(off - 0x80) / 4];       /* ready |= on & present */
        r[off / 4] = 0;
        r[GPU_INT / 4] |= INT_POWER_CHANGED;
        break;
    case 0x1c0: case 0x1d0: case 0x1e0:
        r[(off - 0x80) / 4] &= ~val;
        r[off / 4] = 0;
        r[GPU_INT / 4] |= INT_POWER_CHANGED;
        break;
    }
    update_irqs(g);
}

static void mali_init(MtBlk *b)
{
    Mali *g = (Mali *)b;
    static const char *const names[] = { "mali fragment", "mali vertex", "mali compute" };

    sysbus_init_irq(SYS_BUS_DEVICE(b), &g->mmu_irq);
    sysbus_init_irq(SYS_BUS_DEVICE(b), &g->gpu_irq);

    g->ram = memory_region_get_ram_ptr(current_machine->ram);
    g->ram_size = current_machine->ram_size;

    g->bh = qemu_bh_new_guarded(mali_bh, g, &DEVICE(b)->mem_reentrancy_guard);
    g->slow = timer_new_ns(QEMU_CLOCK_VIRTUAL, mali_slow, g);
    qemu_mutex_init(&g->lock);
    qemu_cond_init(&g->work);
    qemu_cond_init(&g->idle);
    qemu_cond_init(&g->mmu);
    for (int j = 0; j < SLOTS; j++) {
        g->slot[j].g = g->slot[j].mem.g = g;
        g->slot[j].mem.slot = j;
        qemu_thread_create(&g->slot[j].thread, names[j], slot_thread, &g->slot[j],
                           QEMU_THREAD_DETACHED);
    }
}

static void mali_reset(MtBlk *b)
{
    quiesce((Mali *)b);
    mali_hurry((Mali *)b);
    update_irqs((Mali *)b);
}

/*
 * The identity is the real GPU's, as the driver logged it. The thread, texture and job
 * slot features were not logged: those are other T880s' values, and the texture features
 * say that compressed formats are absent, because mali-job.c does not decode them.
 */
static const MtReg mali_regs[] = {
    { 0x000, 0x08801008 }, { 0x004, 0x07130206 }, { 0x008, 0 }, { 0x00c, 0x00000809 },
    { 0x010, 1 }, { 0x014, 0x2830 }, { 0x018, 0xff }, { 0x01c, 7 },
    { 0x100, 0xf }, { 0x110, 1 }, { 0x120, 1 },
    { 0x0a0, 0x100 }, { 0x0a4, 0x100 }, { 0x0a8, 0x100 }, { 0x0ac, 0x0a040400 },
    { 0x0c0, 0x20e }, { 0x0c4, 0x1fe }, { 0x0c8, 0x7e },
    { MT_END }
};

static const MtRange mali_ranges[] = {
    { 0x020, 0x03c }, { 0x040, 0x04c }, { 0x050, 0x074 }, { 0x07c, 0x07c }, { 0x090, 0x09c },
    { 0x0b0, 0x0bc }, { 0x104, 0x104 }, { 0x114, 0x114 }, { 0x124, 0x124 },
    { 0x140, 0x144 }, { 0x150, 0x154 }, { 0x160, 0x164 }, { 0x180, 0x184 }, { 0x190, 0x194 },
    { 0x1a0, 0x1a4 }, { 0x1c0, 0x1c4 }, { 0x1d0, 0x1d4 }, { 0x1e0, 0x1e4 },
    { 0x200, 0x204 }, { 0x210, 0x214 }, { 0x220, 0x224 }, { 0x300, 0x304 }, { 0x310, 0x310 },
    { 0xe00, 0xe04 }, { 0xf00, 0xf0c }, { 0x1000, 0x1014 }, { 0x1800, 0x197c },
    { 0x2000, 0x200c }, { 0x2400, 0x25fc }, { MT_END }
};

static const MtBlkOps mali_ops = {
    .size = 0x4000, .regs = mali_regs, .ranges = mali_ranges, .read = mali_mmio_read,
    .write = mali_mmio_write, .init = mali_init, .reset = mali_reset,
};

/* mfgcfg, 0x13000000: the GPU's clock gate and its bus glue. */

static void mfgcfg_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    switch (off) {
    case 0x0: case 0x184: b->regs[off / 4] = old; break;
    case 0x4: mt_set(b, 0, val); break;
    case 0x8: mt_clr(b, 0, val); break;
    }
}

static const MtReg mfgcfg_regs[] = {
    { 0x0, 1 }, { 0x4 }, { 0x8 }, { 0x1c }, { 0x180 },
    { 0x184, 1 << 2 /* idle: a job never outlives its interrupt */ }, { MT_END }
};

static const MtBlkOps mfgcfg_ops = {
    .size = 0x1000, .regs = mfgcfg_regs, .write = mfgcfg_write,
};

static void mali_register_types(void)
{
    mt_blk_register(TYPE_MT6797_MALI, sizeof(Mali), &mali_ops);
    mt_blk_register(TYPE_MT6797_MFGCFG, sizeof(MtBlk), &mfgcfg_ops);
}

type_init(mali_register_types)
