#include "kpanic.h"

#include "ksyms.h"
#include "mem/vmm.h"
#include "printf.h"
#include "task/sched.h"

#include "log.h"
#define _LOG(lvl_str, fmt, ...)                                      \
	do {                                                         \
		log_print("[%s] " fmt "\n", lvl_str, ##__VA_ARGS__); \
	} while (0)

#define LOG_KPANIC(fmt, ...) _LOG("KPANIC", fmt, ##__VA_ARGS__)
#define kpanic_print(fmt, ...)          \
	LOG_KPANIC(fmt, ##__VA_ARGS__); \
	tty_printf(fmt "\n", ##__VA_ARGS__); 

static void
print_call_trace(struct interrupt_frame *frame)
{
	kpanic_print("-- Call Trace --");

	uint64_t off;
	const char *name = ksym_resolve(frame->ip, &off);
	kpanic_print("  [<0x%016llx>] %s+0x%llx  <- faulting RIP", frame->ip, name, off);

	uint64_t rbp;
	asm volatile("mov %%rbp, %0" : "=r"(rbp));

	for (int i = 0; i < 20 && rbp; i++) {
		if ((rbp & 7) || rbp < 0xffff800000000000ULL)
			break;

		uint64_t *fp = (uint64_t *)rbp;
		uint64_t ret = fp[1];
		uint64_t prev = fp[0];

		if (ret == 0)
			break;

		name = ksym_resolve(ret, &off);
		kpanic_print("  [<0x%016llx>] %s+0x%llx", ret, name, off);

		rbp = prev;
	}

	kpanic_print("  --- end trace ---");
}

int
kpanic(struct interrupt_frame *frame, const char *format, ...)
{
	tty_t *tty;
	tty_get(-1, &tty);
	if (tty && tty->clear)
		tty->clear(tty);

	kpanic_print(":( *** Kernel Panic *** ");
	va_list args;
	va_start(args, format);
	tty->vprintf(tty, format, args);
	tty_printf("");
	va_end(args);

	uint64_t cr2, cr3;
	asm volatile("mov %%cr2, %0" : "=r"(cr2));
	asm volatile("mov %%cr3, %0" : "=r"(cr3));
	kpanic_print("-- CPU State --");
	kpanic_print("RIP          = 0x%016llx   CS           = 0x%016llx", frame->ip, frame->cs);
	kpanic_print("RFLAGS       = 0x%016llx   RSP          = 0x%016llx", frame->flags, frame->sp);
	kpanic_print("SS           = 0x%016llx   CR2          = 0x%016llx", frame->ss, cr2);
	kpanic_print("CR3          = 0x%016llx", cr3);
	kpanic_print("-- General Purpose Registers --");
	kpanic_print("Nothing yet... :( ");
	kpanic_print("-- Current task --");
	thread_t *current_thread = sched_get_current_thread();
	if (current_thread) {
		kpanic_print("thread ID: %d", current_thread->id);
		kpanic_print("thread name: %s", current_thread->name);
		kpanic_print("---");
		kpanic_print("thread state: %d", current_thread->state);
		kpanic_print("thread start time: %llu", current_thread->start_time);
		kpanic_print("thread parent ID: %d", current_thread->parent_id);
		kpanic_print("thered heap size: %llu", current_thread->heap_end - current_thread->heap_start);
		kpanic_print("thread stack size: %llu (stack end: 0x%016llx)",
			     current_thread->stack_size,
			     current_thread->stack_bottom + current_thread->stack_size);
	} else {
		kpanic_print("No current thread");
	}
	print_call_trace(frame);
	kpanic_print("-- Bug report information --");
	kpanic_print("Please report this issue at https://github.com/by17s/munt3os");
	while (1) {
	}
	return 0;
}
