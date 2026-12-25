/* Two 8259A interrupt controllers, fully nested mode, edge triggered; the second one is cascaded on IRQ 2. */
#include "bios.h"

typedef struct {
    uint8_t irr, isr, imr, base;
    uint8_t init;                               /* next initialisation word expected (2..4), 0 = operating */
    bool need_icw4, read_isr, auto_eoi;
} Pic;
static Pic g_pic[2];

static int lowest_bit(uint8_t v) {              /* highest priority request, 8 = none */
    int i = 0;
    while (i < 8 && !(v >> i & 1)) i++;
    return i;
}
/* Request that this controller would signal now, or -1. */
static int request(const Pic *p, uint8_t irr) {
    int irq = lowest_bit(irr & (uint8_t)~p->imr);
    return irq < lowest_bit(p->isr) ? irq : -1;
}
static int pending_irq(void) {                  /* 0..15 or -1 */
    int slave = request(&g_pic[1], g_pic[1].irr);
    int irq = request(&g_pic[0], (uint8_t)((g_pic[0].irr & ~4) | (slave >= 0 ? 4 : 0)));
    return irq == 2 ? 8 + slave : irq;
}
static void changed(void) { if (pending_irq() >= 0) cpu_irq_hint(); }

void pic_raise(int irq) {
    g_pic[irq >> 3].irr |= (uint8_t)(1 << (irq & 7));
    changed();
}
int pic_pending(void) {
    int irq = pending_irq();
    return irq < 0 ? -1 : g_pic[irq >> 3].base + (irq & 7);
}
static void acknowledge(Pic *p, int line) {
    p->irr &= (uint8_t)~(1 << line);
    if (!p->auto_eoi) p->isr |= (uint8_t)(1 << line);
}
void pic_acknowledge(int vector) {
    int irq = pending_irq();
    if (irq < 0 || g_pic[irq >> 3].base + (irq & 7) != vector) { log_msg("pic: acknowledge of vector %02x that is not pending", vector); return; }
    if (irq >= 8) { acknowledge(&g_pic[1], irq & 7); acknowledge(&g_pic[0], 2); }
    else acknowledge(&g_pic[0], irq);
}

bool pic_in_service(int irq) { return g_pic[irq >> 3].isr >> (irq & 7) & 1; }

static uint8_t pic_in(uint16_t port) {
    const Pic *p = &g_pic[port >> 7 & 1];
    if (port & 1) return p->imr;
    return p->read_isr ? p->isr : p->irr;
}
static void pic_out(uint16_t port, uint8_t v) {
    Pic *p = &g_pic[port >> 7 & 1];
    if (port & 1) {
        switch (p->init) {
        case 2: p->base = v & 0xF8; p->init = 3; return;
        case 3: p->init = p->need_icw4 ? 4 : 0; return;
        case 4: p->auto_eoi = v >> 1 & 1; p->init = 0; return;
        }
        p->imr = v;
    } else if (v & 0x10) {                      /* ICW1 */
        p->irr = p->isr = p->imr = 0;
        p->read_isr = p->auto_eoi = false;
        p->need_icw4 = v & 1;
        p->init = 2;
        return;
    } else if (v & 0x08) {                      /* OCW3 */
        if (v & 2) p->read_isr = v & 1;
        return;
    } else if ((v & 0x60) == 0x20) p->isr &= (uint8_t)(p->isr - 1);     /* OCW2: EOI of the highest priority level */
    else if ((v & 0x60) == 0x60) p->isr &= (uint8_t)~(1 << (v & 7));    /* specific EOI */
    changed();
}

void pic_init(void) {                           /* state after the BIOS power-on test */
    memset(g_pic, 0, sizeof g_pic);
    g_pic[0].base = 0x08; g_pic[0].imr = 0xB8;  /* timer, keyboard, cascade, diskette enabled */
    g_pic[1].base = 0x70; g_pic[1].imr = 0xBD;
    io_register(0x20, 0x21, pic_in, pic_out);
    io_register(0xA0, 0xA1, pic_in, pic_out);
}
