#ifndef TARGET_TACHYUM_CPU_BITS_H
#define TARGET_TACHYUM_CPU_BITS_H
/* Tachyum ISA constants */

#include "target/tachyum/cpu_registers.h"

#define get_field(reg, mask) (((reg) & \
                 (target_ulong)(mask)) / ((mask) & ~((mask) << 1)))
#define set_field(reg, mask, val) (((reg) & ~(target_ulong)(mask)) | \
                 (((target_ulong)(val) * ((mask) & ~((mask) << 1))) & \
                 (target_ulong)(mask)))

/* Virtual address */
FIELD(VA, ADDR, 0, 63)      /* Address bits */
FIELD(VA, MMU, 63, 1)       /* Kernel/User MMU bit */

#define R_xISR_READ_MASK    R_xISR_R_MASK
#define R_xISR_WRITE_MASK   R_xISR_W_MASK
#define R_xISR_EXEC_MASK    R_xISR_X_MASK
#define R_xISR_RWX_MASK     (R_xISR_R_MASK | R_xISR_W_MASK | R_xISR_X_MASK)
#define R_xISR_FPE_MASK     (R_xISR_FPV_MASK | R_xISR_FPZ_MASK | R_xISR_FPD_MASK | \
                             R_xISR_FPO_MASK | R_xISR_FPU_MASK | R_xISR_FPI_MASK)

#define ASSEMBLE_xISR_VECTOR_ORDER(vector, order)                        \
            (   (((vector) << R_xISR_VECTOR_SHIFT) & R_xISR_VECTOR_MASK) \
              | (((order) << R_xISR_ORDER_SHIFT) & R_xISR_ORDER_MASK))

#define ASSEMBLE_xISR_RWX(vector, order, rwx_mask)                       \
            (   ASSEMBLE_xISR_VECTOR_ORDER(vector, order)                \
              | ((rwx_mask) & R_xISR_RWX_MASK))

#define ASSEMBLE_xISR_FPE(vector, order, fpe_mask)                       \
            (   ASSEMBLE_xISR_VECTOR_ORDER(vector, order)                \
              | ((fpe_mask) & R_xISR_FPE_MASK))

typedef enum TachyumPrivLvl TachyumCPL;

static inline bool
tachyum_has_higher_cpl(TachyumCPL cpl_hi, TachyumCPL cpl_lo)
{
    return cpl_hi < cpl_lo;
}

/* Default addresses */
#define DEFAULT_RSTVEC     0xFFFFFFFFFC00UL

#define V_TILE_UART0 V_EPIN0
#define V_TILE_UART1 V_EPIN1

#define TACHYUM_NOT_IMPLEMENTED 0

/* Used to express different behaviour of mfs/mts instructions */
FIELD(SPRFLAG, NON_REDIRECTABLE, 0, 1)
FIELD(SPRFLAG, BARRIER, 1, 1)

#define ISR_MTS_RWX (R_xISR_WRITE_MASK | R_xISR_EXEC_MASK)
#define ISR_MFS_RWX (R_xISR_READ_MASK | R_xISR_EXEC_MASK)

#endif /* TARGET_TACHYUM_CPU_BITS_H */
