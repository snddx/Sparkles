#pragma once
#include <stdint.h>

typedef struct {
    uint64_t addr;
    const char *name;
} ksym_entry_t;

/* Defined in auto-generated ksyms_data.c */
extern const ksym_entry_t ksym_table[];
extern const uint64_t ksym_count;

/*
 * Look up the function name for a given address.
 * Returns the symbol name and writes the offset from the symbol start to *offset.
 * Returns "???" if no match found.
 */
static inline const char *ksym_resolve(uint64_t addr, uint64_t *offset) {
    /* Table is sorted by address (nm -n). Binary search for the largest
       entry whose addr <= target. */
    if (ksym_count == 0) {
        if (offset) *offset = 0;
        return "???";
    }

    uint64_t lo = 0, hi = ksym_count - 1;
    uint64_t best = 0;

    while (lo <= hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        if (ksym_table[mid].addr <= addr) {
            best = mid;
            lo = mid + 1;
        } else {
            if (mid == 0) break;
            hi = mid - 1;
        }
    }

    if (ksym_table[best].addr <= addr) {
        if (offset) *offset = addr - ksym_table[best].addr;
        return ksym_table[best].name;
    }

    if (offset) *offset = 0;
    return "???";
}
