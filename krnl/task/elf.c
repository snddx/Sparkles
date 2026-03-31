#include "elf.h"
#include "../fs/vfs.h"
#include "../mem/pmm.h"
#include "../mem/vmm.h"
#include "../mem/kheap.h"
#include "../log.h"
#include <string.h>

LOG_MODULE("elf");

uint64_t elf_load(vfs_node_t* node, vmm_context_t* ctx) {
    if (!node) return 0;

    elf64_ehdr_t ehdr;
    if (vfs_read(node, 0, sizeof(elf64_ehdr_t), (uint8_t*)&ehdr) != sizeof(elf64_ehdr_t)) {
        LOG_ERROR("Failed to read ELF header");
        return 0;
    }

    if (ehdr.magic != ELF_MAGIC || ehdr.elf_class != ELF_CLASS64 || 
        ehdr.data_encoding != ELF_DATA2LSB || ehdr.machine != ELF_MACH_X86_64) {
        LOG_ERROR("Invalid ELF signature or unsupported machine");
        return 0;
    }

    if (ehdr.ehsize < sizeof(elf64_ehdr_t)) {
        LOG_ERROR("Invalid ELF header size");
        return 0;
    }
    
    elf64_phdr_t* phdrs = khmalloc(ehdr.phnum * sizeof(elf64_phdr_t));
    if (!(uint8_t*)phdrs) return 0;
    
    if (vfs_read(node, ehdr.phoff, ehdr.phnum * sizeof(elf64_phdr_t), (uint8_t*)phdrs) != ehdr.phnum * sizeof(elf64_phdr_t)) {
        LOG_ERROR("Failed to read program headers");
        khfree((uint8_t*)phdrs);
        return 0;
    }

    for (int i = 0; i < ehdr.phnum; i++) {
        if (phdrs[i].type == ELF_PT_LOAD) {
            uint64_t memsz = phdrs[i].memsz;
            uint64_t filesz = phdrs[i].filesz;
            uint64_t vaddr = phdrs[i].vaddr;
            uint64_t offset = phdrs[i].offset;

            
            uint64_t aligned_vaddr = vaddr & ~0xFFF;
            uint64_t diff = vaddr - aligned_vaddr;
            uint64_t pages = (memsz + diff + 0xFFF) / 0x1000;

            //LOG_INFO("PT_LOAD[%d]: vaddr=0x%lx filesz=0x%lx memsz=0x%lx off=0x%lx aligned=0x%lx pages=%lu",
            //         i, vaddr, filesz, memsz, offset, aligned_vaddr, pages);
            
            for (uint64_t j = 0; j < pages; j++) {
                uint64_t target_vaddr = aligned_vaddr + j * 0x1000;
                
                if (vmm_virt_to_phys(ctx, target_vaddr) == 0) {
                    uint64_t paddr = (uint64_t)pmm_alloc(1);
                    if (!paddr) {
                        LOG_ERROR("pmm_alloc failed for page %lu of segment %d", j, i);
                        khfree((uint8_t*)phdrs);
                        return 0;
                    }
                    
                    memset((void*)(paddr + 0xFFFF800000000000ULL), 0, 0x1000);
                    vmm_map(ctx, target_vaddr, paddr, VMM_FLAG_PRESENT | VMM_FLAG_WRITE | VMM_FLAG_USER);
                    
                    /* verify mapping took effect */
                    uint64_t check = vmm_virt_to_phys(ctx, target_vaddr);
                    if (check == 0) {
                        LOG_ERROR("vmm_map FAILED: target_vaddr=0x%lx paddr=0x%lx", target_vaddr, paddr);
                    }
                } else {
                    LOG_INFO("  page 0x%lx already mapped", target_vaddr);
                }
            }
        
            if (filesz > 0) {
                uint8_t* temp_buf = khmalloc(filesz);
                if (!temp_buf) {
                    LOG_ERROR("khmalloc(%lu) failed for segment %d", filesz, i);
                    khfree((uint8_t*)phdrs);
                    return 0;
                }
                ssize_t rd = vfs_read(node, offset, filesz, temp_buf);
                if (rd != (ssize_t)filesz) {
                    LOG_ERROR("vfs_read returned %ld, expected %lu", rd, filesz);
                    khfree(temp_buf);
                    khfree((uint8_t*)phdrs);
                    return 0;
                }

                uint64_t write_fail = 0;
                for (uint64_t b = 0; b < filesz; b++) {
                    uint64_t dst = vaddr + b;
                    uint64_t page_virt = dst & ~0xFFFULL;
                    uint64_t page_off  = dst &  0xFFFULL;
                    uint64_t phys = vmm_virt_to_phys(ctx, page_virt);
                    if (phys)
                        *((uint8_t*)(phys + 0xFFFF800000000000ULL + page_off)) = temp_buf[b];
                    else
                        write_fail++;
                }
                if (write_fail)
                    LOG_ERROR("segment %d: %lu bytes could not be written (phys=0)", i, write_fail);

                /* verify first bytes actually written */
                {
                    uint64_t phys0 = vmm_virt_to_phys(ctx, vaddr & ~0xFFFULL);
                    uint64_t off0 = vaddr & 0xFFFULL;
                    if (phys0) {
                        uint8_t* check_ptr = (uint8_t*)(phys0 + 0xFFFF800000000000ULL + off0);
                        //LOG_INFO("  verify first 4 bytes at vaddr 0x%lx: %02x %02x %02x %02x (expected %02x %02x %02x %02x)",
                        //         vaddr, check_ptr[0], check_ptr[1], check_ptr[2], check_ptr[3],
                        //         temp_buf[0], temp_buf[1], temp_buf[2], temp_buf[3]);
                    } else {
                        LOG_ERROR("  verify FAILED: phys=0 for vaddr 0x%lx", vaddr);
                    }
                }

                khfree(temp_buf);
            }
            /* .bss (memsz > filesz) is already zero — pages were memset(0) above */
        }
    }

    khfree((uint8_t*)phdrs);
    return ehdr.entry;
}
