/*
 * arch/tachy/include/asm/processor.h:
 * TASK_UNMAPPED_BASE         PAGE_ALIGN(TASK_SIZE >> 1)
 */
#define TASK_UNMAPPED_BASE \
    TARGET_PAGE_ALIGN(1ull << (TARGET_VIRT_ADDR_SPACE_BITS - 1))

/* arch/tachy/include/asm/elf.h */
#define ELF_ET_DYN_BASE       (((1ull << TARGET_VIRT_ADDR_SPACE_BITS) / 3) * 2)

#include "../generic/target_mman.h"
