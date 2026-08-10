#include <shoeop/shoeop.h>

#include <libkernel/asm.h>
#include <libkernel/libc/stdint.h>
#include <libkernel/libc/stdio.h>

struct idt_gate {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t type_attr;
    uint16_t offset_high;
} __attribute__((packed));

struct isr_frame {
    uint32_t ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags, useresp, ss;
} __attribute__((packed));

extern uint32_t isr_stub_table[];

void isr_handler(struct isr_frame* frame) {
    if (frame->int_no < 32) {
        printf("\nexception: int %u (err 0x%X) at 0x%X\n", frame->int_no, frame->err_code, frame->eip);
        extern void panic(const char*);
        panic("unhandled CPU exception");
    } else if (frame->int_no >= 32 && frame->int_no <= 47) {
        if (frame->int_no >= 40)
            outb(0xA0, 0x20);
        outb(0x20, 0x20);
    }
}

static void idt_set_gate(struct idt_gate* idt, uint8_t num, uint32_t base, uint16_t sel, uint8_t flags) {
    idt[num].offset_low = (uint16_t) (base & 0xFFFF);
    idt[num].selector = sel;
    idt[num].zero = 0;
    idt[num].type_attr = flags;
    idt[num].offset_high = (uint16_t) ((base >> 16) & 0xFFFF);
}

void idt_init(struct idt_gate* idt) {
    outb(0x20, 0x11);
    outb(0xA0, 0x11);
    outb(0x21, 0x20);
    outb(0xA1, 0x28);
    outb(0x21, 0x04);
    outb(0xA1, 0x02);
    outb(0x21, 0x01);
    outb(0xA1, 0x01);
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);

    for (int i = 0; i < 48; i++) {
        idt_set_gate(idt, i, isr_stub_table[i], 0x08, 0x8E);
    }
    for (int i = 48; i < 256; i++) {
        idt_set_gate(idt, i, isr_stub_table[15], 0x08, 0x8E);
    }
}
