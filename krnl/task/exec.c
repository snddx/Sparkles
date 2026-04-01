#include "exec.h"
#include "sched.h"
#include "elf.h"
#include "fs/vfs.h"
#include "mem/vmm.h"
#include "mem/pmm.h"
#include "mm.h"
#include "log.h"
#include "dev/dev.h"

#include "util/list.h"

#include "cstdlib.h"

LOG_MODULE("exec");

/*
 * Parameters (SysV ABI):
 *   rdi = entry point
 *   rsi = new stack pointer (stack_top with argv)
 *   rdx = argc
 *   rcx = argv pointer
 *   r8  = new CR3 (physical address of PML4)
 */
__attribute__((naked)) static void sched_execve_noreturn(
        uint64_t entry, uint64_t stack_top, uint64_t argc,
        uint64_t argv_ptr, uint64_t new_cr3) {
    asm volatile(
        "mov    %rdi, %r11\n"   /* save entry                          */
        "mov    %rsi, %rsp\n"   /* switch RSP to new stack FIRST       */
        "mov    %r8,  %cr3\n"   /* switch address space (TLB flushed)  */
        "mov    %rdx, %rdi\n"   /* rdi = argc                          */
        "mov    %rcx, %rsi\n"   /* rsi = argv                          */
        "xor    %rdx, %rdx\n"
        "xor    %rcx, %rcx\n"
        "xor    %rbx, %rbx\n"
        "xor    %r8,  %r8\n"
        "xor    %r9,  %r9\n"
        "xor    %r10, %r10\n"
        "xor    %r12, %r12\n"
        "xor    %r13, %r13\n"
        "xor    %r14, %r14\n"
        "xor    %r15, %r15\n"
        "xor    %rbp, %rbp\n"
        "xor    %rax, %rax\n"
        "jmp    *%r11\n"
    );
}

static inline void write_byte_new(vmm_context_t *ctx, uint64_t vaddr, uint8_t val) {
    uint64_t phys = vmm_virt_to_phys(ctx, vaddr & ~0xFFFULL);
    if (phys) *((uint8_t*)(phys + 0xFFFF800000000000ULL + (vaddr & 0xFFF))) = val;
}

static inline void write_u64_new(vmm_context_t *ctx, uint64_t vaddr, uint64_t val) {
    for (int b = 0; b < 8; b++)
        write_byte_new(ctx, vaddr + b, (uint8_t)(val >> (b * 8)));
}

int sys_execve(const char* path, const char** argv) {
    /* ---- 1. Copy argv into kernel buffers BEFORE any CR3 change -------- */
    //tty_printf("sys_execve: path=%s argv=%p\n", path, argv);
    int argc = 0;
    char *kargv[256];
    if (argv) {
        while (argv[argc] && argc < 255) {
            int slen = 0;
            while (slen < 4095 && argv[argc][slen]) slen++;
            kargv[argc] = (char*)kmalloc(slen + 1);
            if (!kargv[argc]) break;
            memcpy(kargv[argc], argv[argc], slen + 1);
            kargv[argc][slen] = '\0';
            argc++;
        }
    }
    kargv[argc] = NULL;

    /* ---- 2. Open ELF and load into a fresh address space --------------- */
    vfs_node_t* node = kopen(path);
    if (!node) { goto fail_argv; }

    vmm_context_t* new_ctx = vmm_create_context();
    if (!new_ctx) { kclose(node); goto fail_argv; }

    uint64_t entry = elf_load(node, new_ctx);
    kclose(node);
    if (entry == 0) { goto fail_ctx; }

    LOG_INFO("Loaded ELF entry=0x%llx path=%s", entry, path);

    /* ---- 3. Allocate + zero user stack in new context via HHDM --------- */
    uint64_t stack_size = PAGE_SIZE * 32;
    uint64_t stack_base = 0x700000000000ULL;
    for (uint64_t i = 0; i < stack_size / PAGE_SIZE; i++) {
        uint64_t paddr = (uint64_t)pmm_alloc(1);
        if (!paddr) goto fail_ctx;
        memset((void*)(paddr + 0xFFFF800000000000ULL), 0, PAGE_SIZE);
        vmm_map(new_ctx, stack_base + i * PAGE_SIZE,
                paddr, VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_USER);
    }
    uint64_t stack_top = stack_base + stack_size;

    /* ---- 4. Write argv strings + pointer array via HHDM ---------------- */
    uint64_t sp = stack_top;
    uint64_t str_vaddrs[256];

    for (int i = argc - 1; i >= 0; i--) {
        size_t len = strlen(kargv[i]) + 1;
        sp -= len;
        for (size_t b = 0; b < len; b++)
            write_byte_new(new_ctx, sp + b, (uint8_t)kargv[i][b]);
        str_vaddrs[i] = sp;
    }
    sp &= ~0xFULL;

    sp -= 8;
    write_u64_new(new_ctx, sp, 0);

    for (int i = argc - 1; i >= 0; i--) {
        sp -= 8;
        write_u64_new(new_ctx, sp, str_vaddrs[i]);
    }
    uint64_t argv_user = sp;
    sp &= ~0xFULL;

    /* ---- 5. Free kernel argv copies ------------------------------------ */
    for (int i = 0; i < argc; i++) kfree(kargv[i]);

    /* ---- 6. Update thread metadata ------------------------------------- */
    thread_t* thread = sched_get_current_thread();
    uint64_t old_cr3 = thread->cr3;

    thread->heap_start    = 0x40000000;
    thread->heap_end      = thread->heap_start;
    thread->mmap_next     = 0x8000000000ULL;
    thread->stack_bottom  = (void*)stack_base;
    thread->stack_size    = stack_size;
    strncpy(thread->name, path, 255);
    thread->name[255] = '\0';

    if (!thread->fds[0].node) thread->fds[0].node = kopen("/dev/tty");
    if (!thread->fds[1].node) thread->fds[1].node = kopen("/dev/tty");
    if (!thread->fds[2].node) thread->fds[2].node = kopen("/dev/tty");
    if (thread->fds[0].node) thread->fds[0].flags = 0;
    if (thread->fds[1].node) thread->fds[1].flags = 0;
    if (thread->fds[2].node) thread->fds[2].flags = 0;

    /* ---- 7. Prepare address space switch (deferred) ---------------------- */
    uint64_t new_cr3 = (uint64_t)new_ctx->pml4_phys;
    thread->cr3 = new_cr3;

    if (old_cr3 != (uint64_t)vmm_get_kernel_context()->pml4_phys)
        thread->old_cr3_pending = old_cr3;

    kfree(new_ctx);  /* free the vmm_context_t struct (lives in kernel heap) */

    /* ---- 8. Jump to entry — no return ---------------------------------- */
    //LOG_INFO("execve: jumping to 0x%llx sp=0x%llx argc=%d new_cr3=0x%llx", entry, sp, argc, new_cr3);
    sched_execve_noreturn(entry, sp, (uint64_t)argc, argv_user, new_cr3);
    return 0;

fail_ctx:
    LOG_ERROR("sys_execve failed to load ELF or set up stack for path: %s", path);
    kfree(new_ctx);
fail_argv:
    LOG_ERROR("sys_execve failed to copy argv for path: %s", path);
    for (int i = 0; i < argc; i++) kfree(kargv[i]);
    return -1;
}

list_t *execve_module_list = NULL;

int sys_module_reg(struct execve_module_entry* entry) {
    if(execve_module_list == NULL) {
        execve_module_list = list_create();
        if (!execve_module_list) return -1;
    }
    list_push_back(execve_module_list, entry);
    return 0;
}

int sys_execve_module(const char* path, const char** argv) {
    if (!path) return -1;

    thread_t* thread = sched_get_current_thread();
    if (!thread) return -1;

    list_foreach(execve_module_list, mentry) {
        struct execve_module_entry* mod_entry = (struct execve_module_entry*)mentry->value;
        if (strcmp(mod_entry->name, path) == 0) {
            LOG_INFO("Found execve module '%s' at %p, executing...", mod_entry->name, mod_entry->fn);
            void (*mod_fn)(void*) = (void (*)(void*))mod_entry->fn;
            strncpy(thread->name, path, 255);
            thread->name[255] = '\0';
            mod_fn((void*)argv);
            LOG_ERROR("execve_module: module '%s' returned unexpectedly!", mod_entry->name);
            return 0;
        }
    }
}
