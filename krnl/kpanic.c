#include "kpanic.h"

#include "printf.h"
#include "task/sched.h"
#include "mem/vmm.h"
#include "ksyms.h"

static void print_call_trace(struct interrupt_frame *frame) {
    tty_printf("-- Call Trace --\n");

    uint64_t off;
    const char *name = ksym_resolve(frame->ip, &off);
    tty_printf("  [<0x%016llx>] %s+0x%llx  <- faulting RIP\n", frame->ip, name, off);

    uint64_t rbp;
    asm volatile("mov %%rbp, %0" : "=r"(rbp));

    for (int i = 0; i < 20 && rbp; i++) {
        if ((rbp & 7) || rbp < 0xffff800000000000ULL)
            break;

        uint64_t *fp  = (uint64_t *)rbp;
        uint64_t  ret = fp[1];
        uint64_t  prev = fp[0];

        if (ret == 0)
            break;

        name = ksym_resolve(ret, &off);
        tty_printf("  [<0x%016llx>] %s+0x%llx\n", ret, name, off);

        rbp = prev;
    }

    tty_printf("  --- end trace ---\n");
}

int kpanic(struct interrupt_frame *frame, const char *format, ...) {
    tty_t *tty;
    tty_get(-1, &tty);
    tty->clear(tty);

    tty_printf(":( *** Kernel Panic *** \n");
    va_list args;
    va_start(args, format);
    tty->vprintf(tty, format, args);
    tty_printf("\n");
    va_end(args);

    uint64_t cr2, cr3;
    asm volatile("mov %%cr2, %0" : "=r"(cr2));
    asm volatile("mov %%cr3, %0" : "=r"(cr3));
    tty_printf("-- CPU State --\n");
    tty_printf("RIP          = 0x%016llx   CS           = 0x%016llx\n", frame->ip, frame->cs);
    tty_printf("RFLAGS       = 0x%016llx   RSP          = 0x%016llx\n", frame->flags, frame->sp);
    tty_printf("SS           = 0x%016llx   CR2          = 0x%016llx\n", frame->ss, cr2);
    tty_printf("CR3          = 0x%016llx\n", cr3);
    tty_printf("-- General Purpose Registers --\n");
    tty_printf("Nothing yet... :( \n");
    tty_printf("-- Current task --\n");
    thread_t* current_thread = sched_get_current_thread();
    if(current_thread) {
        tty_printf("thread ID: %d\n", current_thread->id);
        tty_printf("thread name: %s\n", current_thread->name);
        tty_printf("---\n");
        tty_printf("thread state: %d\n", current_thread->state);
        tty_printf("thread start time: %llu\n", current_thread->start_time);
        tty_printf("thread parent ID: %d\n", current_thread->parent_id);
        tty_printf("thered heap size: %llu\n", current_thread->heap_end - current_thread->heap_start);
        tty_printf("thread stack size: %llu (stack end: 0x%016llx)\n", 
            current_thread->stack_size, 
            current_thread->stack_bottom + current_thread->stack_size
        );
    } else {
        tty_printf("No current thread\n");
    }
    print_call_trace(frame);
    tty_printf("-- Bug report information --\n");
    tty_printf("Please report this issue at https://github.com/by17s/munt3os\n");
    
    return 0;
}
