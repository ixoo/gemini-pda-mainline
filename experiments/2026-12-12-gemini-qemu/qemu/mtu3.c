/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The MTU3 USB device controller, with a cable and a host when QEMU has a network for it
 * (-nic user,...). The register behaviour is what the mainline mtu3 driver relies on; the
 * host is ours. It enumerates whatever gadget the guest has, picks the configuration with a
 * CDC Ethernet function and carries its frames. Everything is high speed and instant.
 */
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/log.h"
#include "qemu/timer.h"
#include "net/net.h"
#include "system/address-spaces.h"
#include "system/dma.h"
#include "gemini.h"
#include "mtblk.h"

#define EPS     9           /* endpoint 0 and the 8 of CAP_EPINFO */
#define PACKET  512

enum {
    LV1ISR = 0x000, LV1IER = 0x004, EPISR = 0x080, EPIER = 0x084, EP0CSR = 0x100,
    RXCOUNT0 = 0x108, TXCSR = 0x100, RXCSR = 0x200, FIFO0 = 0x300, QCR3 = 0x40c,
    TQ = 0x500, RQ = 0x600, QISAR0 = 0x700, QIER0 = 0x704, QISAR1 = 0x710, QIER1 = 0x714,
    TQERRIR0 = 0x780, TQERRIER0 = 0x784, RQERRIER0 = 0x7c4, RQERRIER1 = 0x7d4,
    DEVICE_CONF = 0x800, LINK_IER = 0x850, LINK_ISR = 0x854, POWER = 0x2404,
    USB_IER = 0x2418, USB_ISR = 0x241c,
};
enum { QCSR = 0, QSAR = 4, QCPR = 8 };      /* in TQ and RQ, 16 bytes for each endpoint */

#define EP0_SENDSTALL   (1 << 25)
#define EP0_SENTSTALL   (1 << 22)
#define EP0_DPHTX       (1 << 20)
#define EP0_DATAEND     (1 << 19)
#define EP0_TXPKTRDY    (1 << 18)
#define EP0_SETUPRDY    (1 << 17)
#define EP0_RXPKTRDY    (1 << 16)
#define EP0_W1C         (EP0_SENTSTALL | EP0_SETUPRDY | EP0_RXPKTRDY)
#define TX_SENTSTALL    (1 << 22)
#define TX_FIFOEMPTY    (1 << 24)
#define TX_TXPKTRDY     (1 << 16)
#define Q_ACTIVE        (1 << 15)
#define GPD_HWO         (1 << 0)
#define GPD_BPS         (1 << 2)
#define GPD_IOC         (1 << 7)
#define GPD_ZLP         (1 << 29)

typedef struct Gpd {
    uint32_t info, next, buffer, more;
} Gpd;

/* What the host does next. */
typedef enum { GONE, RESET, IDENTIFY, CONFIG, SELECT, ALTERNATE, FILTER, READY, GIVEN_UP } Host;

typedef struct Mtu3 {
    MtBlk b;
    MemoryRegion fifo;
    NICState *nic;
    NICConf conf;
    QEMUTimer *timer;
    Host host;

    /* the control transfer in flight */
    bool busy;
    uint8_t setup[8];
    uint8_t data[4096];
    unsigned have;
    uint8_t in[64], out[64];            /* endpoint 0's FIFO, each way */
    unsigned in_len, out_at;

    /* what the descriptors said */
    unsigned configs, config_index, config, control_if, data_if, data_alt, bulk_in, bulk_out;

    uint8_t frame[65536];
    unsigned frame_len;
} Mtu3;

static bool cable;

bool mt6797_usb_cable(void)
{
    return cable;
}

static uint32_t *q_reg(Mtu3 *s, uint32_t base, int ep, uint32_t reg)
{
    return &s->b.regs[(base + ep * 0x10 + reg) / 4];
}

static uint32_t level1(Mtu3 *s)
{
    uint32_t *r = s->b.regs;

    return (r[LINK_ISR / 4] & r[LINK_IER / 4] ? 1 << 5 : 0) |
           (r[USB_ISR / 4] & r[USB_IER / 4] ? 1 << 4 : 0) |
           ((r[QISAR0 / 4] & r[QIER0 / 4]) || (r[QISAR1 / 4] & r[QIER1 / 4]) ? 1 << 1 : 0) |
           (r[EPISR / 4] & r[EPIER / 4] ? 1 << 0 : 0);
}

static void update(Mtu3 *s)
{
    qemu_set_irq(s->b.irq, !!(level1(s) & s->b.regs[LV1IER / 4]));
}

static void host_soon(Mtu3 *s, int64_t us)
{
    timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + us * 1000);
}

/* Control transfers. */

static void control(Mtu3 *s, uint8_t type, uint8_t request, uint16_t value, uint16_t index,
                    uint16_t length)
{
    s->setup[0] = type;
    s->setup[1] = request;
    stw_le_p(s->setup + 2, value);
    stw_le_p(s->setup + 4, index);
    stw_le_p(s->setup + 6, length);
    s->busy = true;
    s->have = 0;
    s->in_len = 0;
    memcpy(s->out, s->setup, 8);
    s->out_at = 0;
    s->b.regs[RXCOUNT0 / 4] = 8;
    s->b.regs[EP0CSR / 4] |= EP0_SETUPRDY;
    s->b.regs[EPISR / 4] |= 1;
    update(s);
}

static void ep0_write(Mtu3 *s, uint32_t val, uint32_t old)
{
    uint32_t *csr = &s->b.regs[EP0CSR / 4];

    *csr = (val & ~EP0_W1C) | (old & EP0_W1C & ~val);
    if (val & EP0_SENDSTALL && s->busy) {
        /* the host sees the stall, and this request fails */
        s->busy = false;
        s->have = 0;
        *csr |= EP0_SENTSTALL;
        s->b.regs[EPISR / 4] |= 1;
        host_soon(s, 125);
        return;
    }
    if (val & EP0_TXPKTRDY) {
        unsigned n = MIN(s->in_len, sizeof(s->data) - s->have);

        memcpy(s->data + s->have, s->in, n);
        s->have += n;
        s->in_len = 0;
        *csr &= ~EP0_TXPKTRDY;
        s->b.regs[EPISR / 4] |= 1;
    }
    if (val & EP0_DATAEND) {
        *csr &= ~(EP0_DATAEND | EP0_DPHTX);
        if (s->busy) {
            s->busy = false;
            host_soon(s, 125);
        }
    }
}

static uint64_t fifo_read(void *opaque, hwaddr addr, unsigned size)
{
    Mtu3 *s = opaque;
    uint64_t val = 0;

    for (int i = 0; i < size; i++, s->out_at++) {
        val |= (uint64_t)(s->out_at < sizeof(s->out) ? s->out[s->out_at] : 0) << (i * 8);
    }
    return val;
}

static void fifo_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    Mtu3 *s = opaque;

    for (int i = 0; i < size && s->in_len < sizeof(s->in); i++) {
        s->in[s->in_len++] = val >> (i * 8);
    }
}

/* The size of an access is the number of bytes it moves. */
static const MemoryRegionOps fifo_ops = {
    .read = fifo_read,
    .write = fifo_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = { .min_access_size = 1, .max_access_size = 4 },
};

/* Queues of transfer descriptors. */

static bool gpd_get(Mtu3 *s, uint32_t base, int ep, Gpd *g)
{
    for (;;) {
        uint32_t at = *q_reg(s, base, ep, QCPR);

        if (dma_memory_read(&address_space_memory, at, g, sizeof(*g),
                            MEMTXATTRS_UNSPECIFIED) != MEMTX_OK || !(g->info & GPD_HWO)) {
            *q_reg(s, base, ep, QCSR) &= ~Q_ACTIVE;
            return false;
        }
        if (!(g->info & GPD_BPS)) {
            return true;
        }
        g->info &= ~GPD_HWO;                /* told to pass over this one */
        dma_memory_write(&address_space_memory, at, g, sizeof(*g), MEMTXATTRS_UNSPECIFIED);
        *q_reg(s, base, ep, QCPR) = g->next;
        s->b.regs[QISAR0 / 4] |= 1u << (ep + (base == RQ ? 16 : 0));
    }
}

static void gpd_done(Mtu3 *s, uint32_t base, int ep, Gpd *g)
{
    g->info &= ~GPD_HWO;
    dma_memory_write(&address_space_memory, *q_reg(s, base, ep, QCPR), g, sizeof(*g),
                     MEMTXATTRS_UNSPECIFIED);
    *q_reg(s, base, ep, QCPR) = g->next;
    if (g->info & GPD_IOC) {
        s->b.regs[QISAR0 / 4] |= 1u << (ep + (base == RQ ? 16 : 0));
    }
}

static void frame_end(Mtu3 *s, int ep)
{
    if (ep == s->bulk_in && s->host == READY && s->frame_len) {
        qemu_send_packet(qemu_get_queue(s->nic), s->frame, s->frame_len);
    }
    s->frame_len = 0;
}

static void tx_run(Mtu3 *s, int ep)
{
    Gpd g;

    while (*q_reg(s, TQ, ep, QCSR) & Q_ACTIVE && gpd_get(s, TQ, ep, &g)) {
        unsigned len = g.more & 0xffff;

        if (!len) {
            /* This queue cannot send nothing: it stops, and the driver does it by hand. */
            s->b.regs[TQERRIR0 / 4] |= 1u << (16 + ep);
            s->b.regs[QISAR1 / 4] |= 1 << 2;
            *q_reg(s, TQ, ep, QCSR) &= ~Q_ACTIVE;
            break;
        }
        if (ep == s->bulk_in && s->frame_len + len <= sizeof(s->frame)) {
            dma_memory_read(&address_space_memory, g.buffer, s->frame + s->frame_len, len,
                            MEMTXATTRS_UNSPECIFIED);
            s->frame_len += len;
        }
        if (ep == s->bulk_in && (len % PACKET || g.more & GPD_ZLP)) {
            frame_end(s, ep);
        }
        gpd_done(s, TQ, ep, &g);
    }
}

static bool nic_can_receive(NetClientState *nc)
{
    Mtu3 *s = qemu_get_nic_opaque(nc);
    Gpd g;

    return s->host == READY && *q_reg(s, RQ, s->bulk_out, QCSR) & Q_ACTIVE &&
           gpd_get(s, RQ, s->bulk_out, &g);
}

static ssize_t nic_receive(NetClientState *nc, const uint8_t *buf, size_t size)
{
    Mtu3 *s = qemu_get_nic_opaque(nc);
    uint8_t padded[60] = { 0 };
    Gpd g;

    if (!nic_can_receive(nc)) {
        return 0;
    }
    gpd_get(s, RQ, s->bulk_out, &g);
    if (size < sizeof(padded)) {            /* as a host's network stack sends it */
        memcpy(padded, buf, size);
        buf = padded;
        size = sizeof(padded);
    }
    if (size <= g.info >> 16) {
        dma_memory_write(&address_space_memory, g.buffer, buf, size, MEMTXATTRS_UNSPECIFIED);
        g.more = deposit32(g.more, 0, 16, size);
        gpd_done(s, RQ, s->bulk_out, &g);
    } else {
        qemu_log_mask(LOG_GUEST_ERROR, "mt6797: mtu3: a %zu-byte frame does not fit\n", size);
    }
    update(s);
    return size;
}

static void queue_write(Mtu3 *s, uint32_t base, int ep, uint32_t val, uint32_t old)
{
    uint32_t *csr = q_reg(s, base, ep, QCSR);

    *csr = old & Q_ACTIVE;
    if (val & (1 << 2)) {
        *csr = 0;
    } else if (val & 3) {
        if (val & 1) {
            *q_reg(s, base, ep, QCPR) = *q_reg(s, base, ep, QSAR);
        }
        *csr = Q_ACTIVE;
        if (base == TQ) {
            tx_run(s, ep);
        } else if (s->nic && s->host == READY && ep == s->bulk_out) {
            qemu_flush_queued_packets(qemu_get_queue(s->nic));
        }
    }
}

/* The host. */

static void link_speed(Mtu3 *s, int speed)
{
    s->b.regs[DEVICE_CONF / 4] = speed;         /* the address goes too */
    s->b.regs[LINK_ISR / 4] |= 1;
}

/* Looks for a CDC Ethernet control interface, and the data interface that goes with it. */
static bool find_ethernet(Mtu3 *s)
{
    unsigned total = MIN(s->have, lduw_le_p(s->data + 2));
    unsigned class = 0, number = 0, alt = 0;
    bool found = false;

    s->bulk_in = s->bulk_out = 0;
    for (unsigned i = 0; i + 2 <= total && s->data[i] >= 2; i += s->data[i]) {
        const uint8_t *d = s->data + i;

        if (i + d[0] > total) {
            break;
        }
        if (d[1] == 4 && d[0] >= 9) {           /* interface */
            number = d[2];
            alt = d[3];
            class = d[5];
            if (class == 2 && d[6] == 6) {
                found = true;
                s->control_if = number;
            }
        } else if (d[1] == 5 && d[0] >= 7 && found && class == 10 && (d[3] & 3) == 2) {
            *(d[2] & 0x80 ? &s->bulk_in : &s->bulk_out) = d[2] & 0xf;
            s->data_if = number;
            s->data_alt = alt;
        }
    }
    s->config = s->data[5];
    return found && s->bulk_in && s->bulk_in < EPS && s->bulk_out && s->bulk_out < EPS;
}

/* One step: the last request has ended, with what it returned in data. */
static void host_run(void *opaque)
{
    Mtu3 *s = opaque;

    switch (s->host) {
    case GONE:
        s->b.regs[USB_ISR / 4] |= 1 << 2;       /* bus reset, then high speed */
        s->host = RESET;
        host_soon(s, 10000);
        break;
    case RESET:
        link_speed(s, 3);
        s->host = IDENTIFY;
        s->have = 0;
        s->configs = 0;
        host_soon(s, 20000);
        break;
    case IDENTIFY:
        if (!s->configs) {
            if (s->have < 18) {
                control(s, 0x80, 6, 0x0100, 0, 18);
                break;
            }
            s->configs = s->data[17];
            s->config_index = 0;
            s->host = CONFIG;
            control(s, 0x00, 5, 1, 0, 0);       /* SET_ADDRESS */
        }
        break;
    case CONFIG:
        if (s->have >= 9 && find_ethernet(s)) {
            s->host = SELECT;
            control(s, 0x00, 9, s->config, 0, 0);
        } else if (s->config_index < s->configs) {
            control(s, 0x80, 6, 0x0200 | s->config_index++, 0, sizeof(s->data) - 1);
        } else {
            info_report("mt6797: the USB gadget has no CDC Ethernet function");
            s->host = GIVEN_UP;
        }
        break;
    case SELECT:
        s->host = ALTERNATE;
        control(s, 0x01, 11, s->data_alt, s->data_if, 0);
        break;
    case ALTERNATE:
        s->host = FILTER;
        control(s, 0x21, 0x43, 0xf, s->control_if, 0);
        break;
    case FILTER:
        s->host = READY;
        s->frame_len = 0;
        qemu_flush_queued_packets(qemu_get_queue(s->nic));
        break;
    case READY:
    case GIVEN_UP:
        break;
    }
    update(s);
}

static void unplug(Mtu3 *s)
{
    timer_del(s->timer);
    s->host = GONE;
    s->busy = false;
    s->b.regs[DEVICE_CONF / 4] = 0;
}

/* Registers. */

static uint32_t mtu3_read(MtBlk *b, uint32_t off)
{
    Mtu3 *s = (Mtu3 *)b;

    if (off == LV1ISR) {
        return level1(s);
    }
    if (off > TXCSR && off < TXCSR + EPS * 0x10 && !(off & 0xf)) {
        return b->regs[off / 4] | TX_FIFOEMPTY;
    }
    return b->regs[off / 4];
}

static void mtu3_write(MtBlk *b, uint32_t off, uint32_t val, uint32_t old)
{
    Mtu3 *s = (Mtu3 *)b;

    switch (off) {
    case LV1IER + 4: case EPIER + 4: case QIER0 + 4: case QIER1 + 4: case TQERRIER0 + 4:
    case RQERRIER0 + 4: case RQERRIER1 + 4:
        mt_set(b, off - 4, val);
        b->regs[off / 4] = 0;
        break;
    case LV1IER + 8: case EPIER + 8: case QIER0 + 8: case QIER1 + 8: case TQERRIER0 + 8:
    case RQERRIER0 + 8: case RQERRIER1 + 8:
        mt_clr(b, off - 8, val);
        b->regs[off / 4] = 0;
        break;
    case EPISR: case QISAR0: case LINK_ISR: case USB_ISR:
        b->regs[off / 4] = old & ~val;
        break;
    case QISAR1:
        b->regs[off / 4] = old;
        break;
    case TQERRIR0:
        b->regs[off / 4] = old & ~val;
        if (!b->regs[off / 4]) {
            mt_clr(b, QISAR1, 1 << 2);
        }
        break;
    case EP0CSR:
        ep0_write(s, val, old);
        break;
    case DEVICE_CONF:
        b->regs[off / 4] = deposit32(val, 0, 3, old);       /* the speed is read-only */
        break;
    case POWER:
        if ((val ^ old) & (1 << 6)) {                       /* the pull-up */
            unplug(s);
            if (val & (1 << 6) && cable) {
                host_soon(s, 100000);
            }
        }
        break;
    default:
        if (off > TXCSR && off < TXCSR + EPS * 0x10 && !(off & 0xf)) {
            b->regs[off / 4] = val & ~(TX_TXPKTRDY | TX_SENTSTALL);
            if (val & TX_TXPKTRDY) {
                frame_end(s, (off - TXCSR) / 0x10);         /* an empty packet, by hand */
            }
        } else if (off > TQ && off < TQ + EPS * 0x10 && (off & 0xf) == QCSR) {
            queue_write(s, TQ, (off - TQ) / 0x10, val, old);
        } else if (off > RQ && off < RQ + EPS * 0x10 && (off & 0xf) == QCSR) {
            queue_write(s, RQ, (off - RQ) / 0x10, val, old);
        }
    }
    update(s);
}

static NetClientInfo nic_info = {
    .type = NET_CLIENT_DRIVER_NIC,
    .size = sizeof(NICState),
    .can_receive = nic_can_receive,
    .receive = nic_receive,
};

static void mtu3_init(MtBlk *b)
{
    Mtu3 *s = (Mtu3 *)b;
    NICInfo *nd = qemu_find_nic_info("mtu3", true, "usb");

    memory_region_init_io(&s->fifo, OBJECT(b), &fifo_ops, s, "mtu3-fifo0", 0x10);
    memory_region_add_subregion(&b->mmio, FIFO0, &s->fifo);
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, host_run, s);
    if (nd) {
        cable = true;
        nd->instantiated = true;
        s->conf.peers.ncs[0] = nd->netdev;
        s->conf.peers.queues = 1;
        s->conf.macaddr = nd->macaddr;
        s->nic = qemu_new_nic(&nic_info, &s->conf, "mtu3", "usb",
                              &DEVICE(b)->mem_reentrancy_guard, s);
    }
}

static void mtu3_reset(MtBlk *b)
{
    unplug((Mtu3 *)b);
}

static const MtReg mtu3_regs[] = {
    { 0xc04, 64 }, { 0xc08, 0x3000 }, { 0xc0c, 0x3000 }, { 0xc10, 0x808 } /* observed */,
    { 0xc84 }, { DEVICE_CONF }, { 0x804 }, { LINK_IER }, { LINK_ISR }, { 0x428 },
    { POWER }, { 0x240c }, { 0x2414 }, { USB_IER }, { USB_ISR }, { 0x2424 }, { 0x2444 },
    { 0x1410 }, { 0x141c }, { 0x153c }, { 0x1540 }, { 0x1570 }, { 0x1610 }, { MT_END }
};

static const MtRange mtu3_ranges[] = {
    { 0x000, 0x00c }, { 0x080, 0x08c }, { EP0CSR, RXCOUNT0 }, { 0x110, 0x188 },
    { 0x210, 0x288 }, { 0x400, QCR3 }, { 0x484, 0x4a0 }, { 0x4c4, 0x4e0 }, { 0x510, 0x58c },
    { 0x610, 0x68c }, { 0x700, 0x71c }, { 0x780, 0x78c }, { 0x7c0, 0x7dc }, { MT_END }
};

static const MtBlkOps mtu3_ops = {
    .size = 0x3000, .regs = mtu3_regs, .ranges = mtu3_ranges, .read = mtu3_read,
    .write = mtu3_write, .init = mtu3_init, .reset = mtu3_reset,
};

/* The glue: clocks are stable at once, and the IP sleeps when both roles are powered down. */

#define IPPC    0x700

static uint32_t ippc_read(MtBlk *b, uint32_t off)
{
    bool down = b->regs[(IPPC + 4) / 4] & 1 && b->regs[(IPPC + 8) / 4] & 1;

    switch (off) {
    case IPPC + 0x10:
        return down ? 1 << 30 : 1 << 16 | 1 << 11 | 1 << 10 | 1 << 8 | 1 << 0;
    case IPPC + 0x14:
        return !down;
    }
    return b->regs[off / 4];
}

static const MtReg ippc_regs[] = {
    { IPPC }, { IPPC + 4, 1 }, { IPPC + 8, 1 }, { IPPC + 0xc }, { IPPC + 0x10 },
    { IPPC + 0x14 }, { IPPC + 0x18 }, { IPPC + 0x24, 0x101 }, { IPPC + 0x28, 0x101 },
    { IPPC + 0x2c }, { IPPC + 0x30 }, { IPPC + 0x50 }, { IPPC + 0x98 }, { IPPC + 0xa0 },
    { IPPC + 0xa4 } /* observed: the version is 0 */, { MT_END }
};

static const MtBlkOps ippc_ops = { .size = 0x1000, .regs = ippc_regs, .read = ippc_read };

static void mtu3_register_types(void)
{
    mt_blk_register(TYPE_MT6797_MTU3, sizeof(Mtu3), &mtu3_ops);
    mt_blk_register(TYPE_MT6797_IPPC, sizeof(MtBlk), &ippc_ops);
}

type_init(mtu3_register_types)
