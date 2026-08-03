/*
 * QEMU TACHYUM PRODIGY CPU
 *
 * Copyright (c) 2018-2026 Tachyum
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2 or later, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef TACHYUM_CPU_H
#define TACHYUM_CPU_H

#define ELF_MACHINE EM_TACHYUM

#define ELF_PLATFORM "Tachyum"

#include "hw/core/cpu.h"
#include "exec/cpu-defs.h"
#include "exec/memop.h"
#include "fpu/softfloat.h"
#include "qemu/timer.h"
#include "tachyum-opc.h"
#include "cpu_bits.h"

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define TACHYUM_CPU_MAX_NR    (64)

enum TACHYUM_MMUIDX {
    MMUIDX_NATIVE_NOMMU         = 0,
    MMUIDX_NATIVE_PRIV          = 1,
    MMUIDX_NATIVE_PRIV_NONPRIV  = 2,
    MMUIDX_NATIVE_NONPRIV       = 3,
    MMUIDX_GUEST_NOMMU          = 4,
    MMUIDX_GUEST_PRIV           = 5,
    MMUIDX_GUEST_PRIV_NONPRIV   = 6,
    MMUIDX_GUEST_NONPRIV        = 7,
    MMUIDX_LAST = MMUIDX_GUEST_NONPRIV,
};

/* User process ID hash function */
//#define PID_TO_TBLID(pid)   ((pid) & (MMUIDX_USER_RANGE - 1))

/* Return Qemu 'mmuidx' based on user process ID */
//#define PID_TO_MMUIDX(pid)  (PID_TO_TBLID(pid) + MMUIDX_USER_START)

/* NOTE: using TGT_INT_x so interrupts are delivered during SS */

/* Interrupt from MCR error generator */
#define CPU_INTERRUPT_MCR           CPU_INTERRUPT_TGT_INT_2
/* Internal IPI interrupt */
#define CPU_INTERRUPT_IPI           CPU_INTERRUPT_TGT_INT_1
/* Internal Timer interrupt */
#define CPU_INTERRUPT_TIMER         CPU_INTERRUPT_TGT_INT_0
/* External Peripheral interrupt */
#define CPU_INTERRUPT_EXTINT        CPU_INTERRUPT_HARD
/* Tile UART */
#define CPU_TILEUART_INT            CPU_INTERRUPT_TGT_EXT_0
/* Internal Performance monitor unit interrupt */
#define CPU_INTERRUPT_PMU           CPU_INTERRUPT_TGT_EXT_1
/* Internal Performance monitor unit interrupt */
#define CPU_INTERRUPT_WDT_NMI       CPU_INTERRUPT_TGT_EXT_4

/* All supported interrupt sources */
#define CPU_INTERRUPTS_MASKABLE     (  CPU_INTERRUPT_IPI | CPU_INTERRUPT_TIMER  \
                                     | CPU_INTERRUPT_PMU | CPU_INTERRUPT_EXTINT \
                                     | CPU_TILEUART_INT  | CPU_INTERRUPT_MCR \
                                    )

#define CPU_INTERRUPTS_NONMASKABLE  (CPU_INTERRUPT_WDT_NMI)

#define SIZEOF_ARRAY(a) (sizeof(a)/sizeof(a[0]))
#define MAX_CALL_DEPTH (96*1024)

/// General Purpose registers are 64-bits long.
typedef uint64_t tachyum_gp_reg_t; // XXX - unused typedef

/// All instructions have 32-bits fixed length.
typedef uint32_t tachyum_insn_word_t;

typedef uint32_t tachyum_insn_opcode_t; // XXX - unused typedef

typedef uint8_t tachyum_irql_t;

typedef uint8_t TachyumIRQL;
typedef uint16_t TachyumGID;

typedef uint64_t tachyum_irqattr;

FIELD(IRQATTR, IRQL, 0, 8)
FIELD(IRQATTR, CPL, 8, 8)

static inline tachyum_irqattr create_irqattr(enum TachyumPrivLvl cpl, tachyum_irql_t irql) {
    return FIELD_DP64(0, IRQATTR, CPL, cpl) | FIELD_DP64(0, IRQATTR, IRQL, irql);
}

enum {
    tachyum_insn_size = sizeof (tachyum_insn_word_t),
    tachyum_insn_size_bits = tachyum_insn_size * 8
};

#define TYPE_TACHYUM_CPU "tachy-cpu"

#define TACHYUM_CPU_TYPE_SUFFIX "-" TYPE_TACHYUM_CPU
#define TACHYUM_CPU_TYPE_NAME(name) (name TACHYUM_CPU_TYPE_SUFFIX)
#define CPU_RESOLVING_TYPE TYPE_TACHYUM_CPU

#define TYPE_TACHYUM_CPU_ANY              TACHYUM_CPU_TYPE_NAME("any")
#define TYPE_TACHYUM_CPU_FOR_VIRTIO_HART  TACHYUM_CPU_TYPE_NAME("virtio_hart")

/* S extension denotes that Supervisor mode exists, however it is possible
   to have a core that support S mode but does not have an MMU and there
   is currently no bit in misa to indicate whether an MMU exists or not
   so a cpu features bitfield is required */
enum {
    TACHYUM_FEATURE_MMU
};

// XXX what are those? remove???
#define USER_VERSION_2_02_0 0x00020200
#define PRIV_VERSION_1_09_1 0x00010901
#define PRIV_VERSION_1_10_0 0x00011000

typedef enum MMUFaultType {
    TRANSLATE_SUCCESS,
    TRANSLATE_GENERAL_FAULT,
    TRANSLATE_RIGHTS_FAULT,
    TRANSLATE_PAGE_FAULT,
    TRANSLATE_PAGE_TABLE_FAULT,
    TRANSLATE_S2_PTE_FAULT,
    TRANSLATE_S2_PAGE_FAULT,
    TRANSLATE_S2_RIGHTS_FAULT,
} MMUFaultType;

#define MMU_USER_IDX 3

#define MAX_TACHYUM_PMPS (16)

// Max Vector size in bits
#define SLEN_BITS 1024
// Current Vector Length
#define VLEN_BITS 1024

#define SLEN     (SLEN_BITS / 8)
#define SLEN_8   (SLEN_BITS / 8)
#define SLEN_16  (SLEN_BITS / 16)
#define SLEN_32  (SLEN_BITS / 32)
#define SLEN_64  (SLEN_BITS / 64)
#define SLEN_128 (SLEN_BITS / 128)

#define VLEN (VLEN_BITS / 8)

#define PLEN_BITS VLEN

// Define type for Predicate registers based on Vector length
#if PLEN_BITS == 64
    typedef uint64_t    PRED_T;
#elif PLEN_BITS == 128
    typedef __uint128_t PRED_T;
#elif PLEN_BITS == 256
    // TODO This will be more complicated, as usage of array will break
    // some parts like initialization, function arguments, etc
    typedef __uint128_t PRED_T[2];
#else
    #error "Define PRED_T for selected VLEN"
#endif

/* alignment requirement for vector load/store-aligned opcodes */
#define VEC_ALIGN (256 / 8)

enum {
    VRF_SZ128 = VLEN_BITS / 128,
    VRF_SZ64  = VLEN_BITS / 64,
    VRF_SZ32  = VLEN_BITS / 32,
    VRF_SZ16  = VLEN_BITS / 16,
    VRF_SZ8   = VLEN_BITS / 8,

    VRF_SZu64  = VLEN_BITS / 64,
    VRF_SZu32  = VLEN_BITS / 32,
    VRF_SZu16  = VLEN_BITS / 16,
    VRF_SZu8   = VLEN_BITS /  8,
    VRF_SZu64p = VLEN_BITS / 64 / 2,
    VRF_SZu32p = VLEN_BITS / 32 / 2,
    VRF_SZu16p = VLEN_BITS / 16 / 2,
    VRF_SZu8p  = VLEN_BITS /  8 / 2,

    TACHYUM_VEC_REG_ELEMENT_SIZEu64 = 64,
    TACHYUM_VEC_REG_ELEMENT_SIZEu32 = 32,
    TACHYUM_VEC_REG_ELEMENT_SIZEu16 = 16,
    TACHYUM_VEC_REG_ELEMENT_SIZEu8  =  8,
    TACHYUM_VEC_REG_ELEMENT_SIZEu64p = 64 * 2,
    TACHYUM_VEC_REG_ELEMENT_SIZEu32p = 32 * 2,
    TACHYUM_VEC_REG_ELEMENT_SIZEu16p = 16 * 2,
    TACHYUM_VEC_REG_ELEMENT_SIZEu8p  =  8 * 2,
};

typedef struct { uint8_t  p0;  uint8_t p1; } U8P;
typedef struct { uint16_t p0; uint16_t p1; } U16P;
typedef struct { uint32_t p0; uint32_t p1; } U32P;
typedef struct { uint64_t p0; uint64_t p1; } U64P;
typedef U8P   u8p_t;
typedef U16P u16p_t;
typedef U32P u32p_t;
typedef U64P u64p_t;

typedef U8          u8;
typedef U16         u16;
typedef U32         u32;
typedef U64         u64;
typedef __uint128_t u128;

typedef int8_t     i8;
typedef int16_t    i16;
typedef I32        i32;
typedef I64        i64;
typedef __int128_t i128;

/// Vector and FP register.
///
/// Floating Point register is 64-bits long, but can be accessed as 32-bit long.
/// VFP: up to 1024-bit if used as Vector reg, 32|64 if used as FP reg.
/// actual size of load/stores/operations will depend on width of
/// pre-compile selection or control-register bit

typedef union {
    __uint128_t u128[SLEN_128];
    __int128_t  i128[SLEN_128];

    target_ulong   d[SLEN_64];
    double       f64[SLEN_64];
    uint64_t     u64[SLEN_64];
    int64_t      i64[SLEN_64];
    u64p_t      u64p[SLEN_64/2];

    float        f32[SLEN_32];
    uint32_t     u32[SLEN_32];
    int32_t      i32[SLEN_32];
    u32p_t      u32p[SLEN_32/2];

    uint16_t     f16[SLEN_16];
    uint16_t     u16[SLEN_16];
    int16_t      i16[SLEN_16];
    u16p_t      u16p[SLEN_16/2];

    uint8_t       u8[SLEN_8];
    int8_t        i8[SLEN_8];
    u8p_t        u8p[SLEN_8/2];
} TachyumVectorReg;

struct TACHYUMAtomic {
    uint64_t addr;
    uint64_t val;
    uint64_t val128;
};
typedef struct TACHYUMAtomic TACHYUMAtomic;

#define TACHYUM_HW_BREAKPOINT_NUMBER 4
#define TACHYUM_HW_WATCHPOINT_NUMBER 4

typedef struct CPUArchState CPUTACHYUMState;

typedef struct TachyumExcBSet {
    uint16_t bcsr;      /* backup CSR */
    uint16_t dcsr;      /* default CSR */
    uint16_t ivt;       /* interrupt vector table */
    uint16_t ip;        /* instruction pointer */
    uint16_t isr;       /* interrupt status */
    uint16_t ifa;       /* interrupt fault address */
    uint16_t esr;       /* exception status (FP causes) */
} TachyumExcBSet;

typedef struct TachyumExcRSet {
    uint16_t bcsr;      /* backup CSR */
    uint16_t ip;        /* instruction pointer */
} TachyumExcRSet;

typedef struct TachyumCtrSet {
    TachyumCPL cpl;
    uint16_t gcr;       /* global configuration */
    uint16_t timec;     /* time control register */
    uint16_t timer;     /* timer control register */
    uint16_t irq;       /* interrupt request */
    uint16_t irql;      /* hardware IRQ level  */
    uint16_t irqlm;     /* modifiable IRQ level */
    uint16_t irqp0;
    uint16_t irqp1;
    uint16_t irqp2;
    uint16_t irqp3;
} TachyumCtrSet;

typedef enum TachyumCtrId {
    CTRSET_SYSM = 0,
    CTRSET_HYPV = 1,
    CTRSET_KERN = 2,
    LAST_CTRSET = CTRSET_KERN,
} TachyumCtrId;

typedef enum TachyumExcBId {
    EXCBSET_KERN = 0,
    EXCBSET_KERNX = 1,
    EXCBSET_HYPV = 2,
    EXCBSET_HYPVX = 3,
    EXCBSET_HYPVT = 4,
    EXCBSET_HYPVTX = 5,
    EXCBSET_SYSM = 6,
    EXCBSET_SYSMX = 7,
    LAST_EXCBSET = EXCBSET_SYSMX,
} TachyumExcBId;


typedef enum TachyumExcRId {
    EXCRSET_KERN = 0,
    EXCRSET_KERNX = 1,
    EXCRSET_HYPV = 2,
    EXCRSET_HYPVX = 3,
    EXCRSET_SYSM = 4,
    EXCRSET_SYSMX = 5,
    LAST_EXCRSET = EXCRSET_SYSMX,
} TachyumExcRId;

typedef struct TachyumRegSet {
    /* Register set that is used when exception happens */
    TachyumExcBSet excb;
    TachyumExcBId excbid;
    /* Register set that is used on exception return */
    TachyumExcRSet excr;
    TachyumExcRId excrid;
    /* Control register set */
    TachyumCtrSet ctr;
    TachyumCtrId ctrid;
} TachyumRegSet;

struct CPUArchState {
    TachyumVectorReg vfpr[TACHYUM_NUM_REGISTERS];
    /* some of the operations will benefit from temp "registers" */
    TachyumVectorReg temp1_vfpr;
    TachyumVectorReg temp2_vfpr;
    TachyumVectorReg temp3_vfpr;

    /*
     * Scratch for a predicate expanded into a per-element lane mask by
     * generated code (gen_pred_lane_mask(), issue #419).  gvec operands are
     * addressed relative to tcg_env, so the mask needs a home in the state
     * even though it is built and consumed inside a single instruction.
     * Transient like temp*_vfpr, so not migrated.
     */
    TachyumVectorReg pred_mask_vfpr;

    /*
     * Pre-instruction copy of an FP helper's destination, taken on entry and
     * put back if the instruction turns out to fault (issue #432): an FP
     * exception is a fault, so the destination must be left as it was.  Only
     * written when FP trap enables are armed -- with none armed no fault can
     * occur and the helpers write their destination directly, as before.
     * Transient within one helper, like temp*_vfpr, so not migrated.
     */
    TachyumVectorReg fp_fault_vd;

    target_ulong   gpr[TACHYUM_NUM_REGISTERS];
    target_ulong   spr[TACHYUM_NUM_SREGS];
    PRED_T         predr[PREG_SZ];

    /* XXX should those be hidden in CONFIG_USER_ONLY? */
    /* debug registers are part of spr */
    struct CPUBreakpoint *cpu_breakpoint[TACHYUM_HW_BREAKPOINT_NUMBER];
    struct CPUWatchpoint *cpu_watchpoint[TACHYUM_HW_WATCHPOINT_NUMBER];

    target_ulong prev_prio;
    target_ulong irq_is_claimed;

    target_ulong except_ifa;
    target_ulong except_isr;
    target_ulong except_esr;
    target_ulong except_lvl;
    target_ulong except_irqa;

    target_ulong isr_info;

    /* bitmap */
    target_ulong sysflags;
    target_ulong loader_start;
    target_ulong fdt_start;

    target_ulong pc;
    target_ulong prev_pc1;
    target_ulong prev_pc2;

    /* Current vector length in bytes given by uvcr */
    uint32_t vec_size;

    /* devices */
    void *dev_tic;
    void *dev_ipi;
    void *dev_mcrgen;
    void *dev_timer;
    void *dev_pmu;
    void *dev_wdt;
    void *dev_mcc;

    uint32_t elf_flags;
    uint32_t features;

    /* enables converted to QEMU fp exception flags format.
     * Set during FCSR writes. */
    uint32_t fpe_enables_qemu;

#if !defined(CONFIG_USER_ONLY)
    target_ulong resetvec;
    uint64_t mmuidx_tbl[MMUIDX_LAST + 1];
    target_ulong purge_active;
    uint64_t supported_cpls;
#endif

    float_status fp_status;

    /* Fields from here on are preserved across CPU reset. */

    TACHYUMAtomic atomic;
    bool tb_contains_rwin_push;
    bool tb_contains_rwin_pop;
    target_ulong tb_old_rsp;
    target_ulong tb_rwin[TACHYUM_NUM_REGISTERS];
    bool need_update_ra;
    uint64_t unpriv_cpl;
    target_ulong sig_ra_value;

} QEMU_ALIGNED(16);  // to allow alignment enough for host aligned instructions to work

/**
 * TACHYUMCPUClass:
 * @parent_realize: The parent class' realize handler.
 * @parent_reset: The parent class' reset handler.
 *
 * A Tachyum CPU model.
 */
struct TACHYUMCPUClass {
    /*< private >*/
    CPUClass parent_class;
    /*< public >*/
    DeviceRealize parent_realize;
    ResettablePhases parent_phases;
    DeviceReset parent_reset;
};

OBJECT_DECLARE_CPU_TYPE(TACHYUMCPU, TACHYUMCPUClass, TACHYUM_CPU)

/**
 * TACHYUMCPU:
 * @env: #CPUTACHYUMState
 *
 * A Tachyum CPU.
 */
struct ArchCPU {
    /*< private >*/
    CPUState parent_obj;
    /*< public >*/
    CPUTACHYUMState env;

    uint8_t num_breakpoints;
    uint8_t num_watchpoints;
};

static inline void tachyum_clear_atomic(CPUTACHYUMState *env)
{
    env->atomic.addr = ~(0UL);
}

static inline bool tachyum_feature(CPUTACHYUMState *env, int feature)
{
    return env->features & (1ULL << feature);
}

#ifndef CONFIG_USER_ONLY
extern const VMStateDescription vmstate_tachyum_cpu;
#endif

#include "cpu_bits.h"

//NOTE: Using USER_LVL as 'NONE' exception is ugly hack to make SYSM mode work
#define EXCLVL_DEFAULT (USER_LVL)

extern const char * const tachyum_int_regnames[];
extern const char * const tachyum_fpr_regnames[];
extern const char * const tachyum_excp_names[];
extern const char * const tachyum_intr_names[];
extern const char * const tachyum_priv_level[];

void G_NORETURN do_raise_exception_err(CPUTACHYUMState *env, uint32_t exception, uintptr_t pc);
void G_NORETURN tachyum_raise_full_exception(CPUTACHYUMState *env, target_ulong isr, target_ulong pc, target_ulong addr);
void G_NORETURN tachyum_raise_isr_exception(CPUTACHYUMState *env, target_ulong isr, target_ulong pc);
void G_NORETURN tachyum_raise_full_exception_to_lvl(CPUTACHYUMState *env, target_ulong isr, target_ulong pc, target_ulong addr, target_ulong lvl);
void G_NORETURN tachyum_raise_priv_insn_exception(CPUTACHYUMState *env, target_ulong isr, target_ulong host_pc);

static inline uint64_t tachyum_get_except_ifa(CPUTACHYUMState *env)
{
    return env->except_ifa;
}

static inline void tachyum_set_except_lvl(CPUTACHYUMState *env, uint64_t lvl)
{
#ifndef CONFIG_USER_ONLY
    /* Verify exception level against 'supported_cpls' */
    assert((1 << lvl) & (env->supported_cpls));
    /* Some exception to different level was already set */
    assert(env->except_lvl == EXCLVL_DEFAULT);
    env->except_lvl = lvl;
#endif
}

static inline void tachyum_set_except_ifa(CPUTACHYUMState *env, target_ulong addr)
{
    env->except_ifa = addr;
}

static inline uint64_t tachyum_get_except_isr(CPUTACHYUMState *env)
{
    return env->except_isr;
}

static inline void tachyum_set_except_isr(CPUTACHYUMState *env, target_ulong isr)
{
    env->except_isr = isr;
}

/*
 * xESR carries the FP flags the faulting instruction produced, in its
 * C[11:6] field.  Only the FP fault path fills this in, and only the FP fault
 * path stores it to the destination register set -- any other exception would
 * otherwise overwrite the record with a stale one.
 */
static inline uint64_t tachyum_get_except_esr(CPUTACHYUMState *env)
{
    return env->except_esr;
}

static inline void tachyum_set_except_esr(CPUTACHYUMState *env, target_ulong esr)
{
    env->except_esr = esr;
}

/*
 * UVCR.VL encodes the vector width as 0=128b, 1=256b, 2=512b, 3=1024b,
 * 4=2048b, 5=4096b.  Current HW implements 256b..1024b only -- 128b and
 * 2048b and above are reserved for future expansion.  The upper bound is
 * further capped by this build's register storage: a VLEN-512 debug build
 * implements 256b..512b, and a VL=3 write faults there exactly like the
 * reserved encodings fault everywhere (#468) -- accepting it would set a
 * vec_size wider than PRED_T can hold.  Writing a refused encoding faults,
 * see uvcr_write() in op_helper.c.
 */
#define UVCR_VL_MIN 1
#define UVCR_VL_MAX (VLEN_BITS == 512 ? 2 : 3)

/* The widest selectable width fills the VRF and fits the predicate storage. */
QEMU_BUILD_BUG_ON((16u << UVCR_VL_MAX) != VLEN);
QEMU_BUILD_BUG_ON(VLEN / 8 > sizeof(PRED_T));

/* UVCR.VL <-> vector width in bytes: 0=16, 1=32, 2=64, 3=128, 4=256, 5=512. */
static inline uint32_t tachyum_vl_to_vec_size(unsigned vl)
{
    return 16u << vl;
}

static inline unsigned tachyum_vec_size_to_vl(uint32_t vec_size)
{
    return ctz32(vec_size) - 4;
}

static inline void tachyum_set_vec_size(CPUTACHYUMState *env, target_ulong uvcr)
{
    if (uvcr >= UVCR_VL_MIN && uvcr <= UVCR_VL_MAX)
        env->vec_size = tachyum_vl_to_vec_size(uvcr);
}

#if !defined(CONFIG_USER_ONLY)

bool tachyum_cpu_has_pending_irq(CPUState *cs);

static inline bool tachyum_guest_access(CPUTACHYUMState *env)
{
    return (env->spr[CSR_HGID] != 0);
}

/* Privilege level of current context */
static inline TachyumCPL tachyum_cpl(CPUTACHYUMState *env)
{
    return FIELD_EX64(env->spr[CSR_CSR], xCSR, CPL);
}

static inline bool tachyum_is_in_native_sysm(CPUTACHYUMState *env, TachyumCPL cpl)
{
    return cpl == SYSM_LVL;
}

static inline bool tachyum_is_in_native_hypervisor(CPUTACHYUMState *env, TachyumCPL cpl)
{
    return ( env->spr[CSR_HGID] == 0 &&
             (env->spr[CSR_HSVR] & R_xSVR_HPR_MASK) &&
             (cpl > HYPV_LVL)
           ) || (cpl == HYPV_LVL);
}

static inline bool tachyum_is_in_native_kernel(CPUTACHYUMState *env, TachyumCPL cpl)
{
    return (env->spr[CSR_HGID] == 0) && !(env->spr[CSR_HSVR] & R_xSVR_HPR_MASK) &&
           (cpl > HYPV_LVL);
}

static inline bool tachyum_is_in_guest(CPUTACHYUMState *env, TachyumCPL cpl)
{
    return (env->spr[CSR_HSVR] & R_xSVR_HPR_MASK) && (env->spr[CSR_HGID] != 0) &&
           (cpl > HYPV_LVL);
}

static inline TachyumCPL tachyum_higest_cpl(CPUTACHYUMState *env)
{
    return (ffsl(env->supported_cpls) - 1);
}

static inline bool tachyum_cpl_is_supported(CPUTACHYUMState *env, TachyumCPL cpl)
{
    return !!(env->supported_cpls & (1 << cpl));
}

static inline bool tachyum_can_wfie(CPUTACHYUMState *env)
{
    return tachyum_is_in_guest(env, tachyum_cpl(env)) && (env->spr[CSR_HSVR] & R_xSVR_WFIE_MASK);
}

/* Compare if 'irqattr_hi' has higher priority than 'irqattr_lo' */
static inline bool tachyum_has_higher_irqattr(tachyum_irqattr irqattr_hi, tachyum_irqattr irqattr_lo)
{
    return irqattr_hi < irqattr_lo;
}

/* Return 'irqattr' argument with higher priority */
static inline tachyum_irqattr tachyum_select_higher_irqattr(tachyum_irqattr req_irqattr, tachyum_irqattr ref_irqattr)
{
    return tachyum_has_higher_irqattr(req_irqattr, ref_irqattr) ? req_irqattr : ref_irqattr;
}

/* Context is stored to X backup register on exception */
static inline bool tachyum_is_xi(CPUTACHYUMState *env, TachyumCPL dst_cpl)
{
    return (tachyum_cpl(env) == dst_cpl) && (env->spr[CSR_CSR] & R_xCSR_XI_MASK);
}

/* Context is restored from X backup register on rfi */
static inline bool tachyum_is_xo(CPUTACHYUMState *env, TachyumCPL dst_cpl)
{
    return (tachyum_cpl(env) == dst_cpl) && (env->spr[CSR_CSR] & R_xCSR_XO_MASK);
}

/* Are maskable asynchronous exceptions enabled for current context */
static inline bool tachyum_ie(CPUTACHYUMState *env)
{
    return FIELD_EX64(env->spr[CSR_CSR], xCSR, IE);
}

static inline bool tachyum_interruptable_at_cpl(CPUTACHYUMState *env, TachyumCPL req_cpl)
{
    TachyumCPL cpl = tachyum_cpl(env);
    return req_cpl == cpl ? tachyum_ie(env) : tachyum_has_higher_cpl(req_cpl, cpl);
}

static inline bool tachyum_cpu_has_tic(CPUTACHYUMState *env)
{
    return env->dev_tic != NULL;
}

static inline bool tachyum_cpu_has_ipi(CPUTACHYUMState *env)
{
    return env->dev_ipi != NULL;
}

static inline bool tachyum_cpu_has_timer(CPUTACHYUMState *env)
{
    return env->dev_timer != NULL;
}

static inline bool tachyum_cpu_has_pmu(CPUTACHYUMState *env)
{
    return env->dev_pmu != NULL;
}

static inline bool tachyum_cpu_has_mcrgen(CPUTACHYUMState *env)
{
    return env->dev_mcrgen != NULL;
}

void tachyum_lic_raise_cpuirql(CPUTACHYUMState *env, tachyum_irql_t prio, const TachyumCtrSet *ctrset);
void tachyum_lic_restore_cpuirql(CPUTACHYUMState *env, const TachyumCtrSet *ctrset);

#endif

void tachyum_cpu_sync_ie_update(CPUTACHYUMState *env);
void tachyum_cpu_sync_de_update(CPUTACHYUMState *env);
void tachyum_cpu_update_ktimec_en(CPUTACHYUMState *env);
void tachyum_cpu_exception_entry(CPUTACHYUMState *env, target_ulong f_addr, target_ulong f_pc, target_ulong f_isr);
target_ulong tachyum_cpu_exception_exit(CPUTACHYUMState *env);

void tachyum_cpu_do_interrupt(CPUState *cpu);
int tachyum_cpu_gdb_read_register(CPUState *cpu, GByteArray *buf, int reg);
int tachyum_cpu_gdb_write_register(CPUState *cpu, uint8_t *buf, int reg);
bool tachyum_cpu_exec_interrupt(CPUState *cs, int interrupt_request);
int tachyum_env_mmu_index(CPUTACHYUMState *env, bool ifetch);
hwaddr tachyum_cpu_get_phys_page_debug(CPUState *cpu, vaddr addr);
#ifndef CONFIG_USER_ONLY
int tachyum_cpu_write_elf64_note(WriteCoreDumpFunction f, CPUState *cs,
                                 int cpuid, DumpState *s);
#endif
void G_NORETURN tachyum_cpu_do_unaligned_access(CPUState *cs, vaddr addr,
                                    MMUAccessType access_type, int mmu_idx,
                                    uintptr_t retaddr);
void G_NORETURN tachyum_raise_unaligned(CPUTACHYUMState *env, uint64_t addr,
                                        MMUAccessType access_type,
                                        uintptr_t ra);
void tachyum_cpu_do_transaction_failed(CPUState *cs, hwaddr physaddr,
                                     vaddr addr, unsigned size,
                                     MMUAccessType access_type,
                                     int mmu_idx, MemTxAttrs attrs,
                                     MemTxResult response, uintptr_t retaddr);
#ifndef CONFIG_USER_ONLY
bool tachyum_cpu_tlb_fill_align(CPUState *cs, CPUTLBEntryFull *out,
                                vaddr address, MMUAccessType access_type,
                                int mmu_idx, MemOp memop, int size,
                                bool probe, uintptr_t retaddr);
#endif

void tachyum_cpu_list(void);

#define cpu_init(cpu_model) cpu_generic_init(TYPE_TACHYUM_CPU, cpu_model)
#define cpu_signal_handler tachyum_cpu_signal_handler
#define cpu_list tachyum_cpu_list

void tachyum_translate_init(void);
void tachyum_translate_code(CPUState *cs, TranslationBlock *tb,
                          int *max_insns, vaddr pc, void *host_pc);
int tachyum_cpu_signal_handler(int host_signum, void *pinfo, void *puc);

target_ulong tachyum_cpu_get_fflags(float_status *env); // XXX - Should this be public?
target_ulong tachyum_cpu_get_fcsr(CPUTACHYUMState *env);
void tachyum_cpu_set_fcsr(CPUTACHYUMState *env, target_ulong);
/*
 * retaddr must be the calling helper's own GETPC().  Evaluating GETPC()
 * inside this function instead would yield a return address in the helper
 * body rather than in the translated block, which cpu_restore_state()
 * cannot map back to the faulting guest instruction (issue #350).
 */
void maybe_raise_fpe(CPUTACHYUMState *env, uint16_t orig_flags_qemu,
                     uintptr_t retaddr);

typedef enum {
    TACHYUM_WP_DISABLED = 0,
    TACHYUM_WP_READ,
    TACHYUM_WP_WRITE,
    TACHYUM_WP_READ_WRITE,
} tachyum_wp_t;

void tachyum_debug_excp_handler(CPUState *cs);
void tachyum_breakpoint_insert(CPUTACHYUMState *env, int index, target_ulong address);
void tachyum_breakpoint_remove(CPUTACHYUMState *env, int index);
void tachyum_watchpoint_insert(CPUTACHYUMState *env, int index, target_ulong address,
        target_ulong len, tachyum_wp_t wp_type);
void tachyum_watchpoint_remove(CPUTACHYUMState *env, int index);

bool tachyum_debug_check_breakpoint(CPUState *cs);

/*
 * mmu_idx in tb_flags, bits 0..3.  The mask only has to be wide enough for
 * our own MMUIDX_* range; it is deliberately not tied to NB_MMU_MODES, which
 * is a global ceiling across all targets (raised to 22 in 10.2 for arm's GCS
 * modes) rather than a statement about this target.
 */
#define TB_FLAGS_MMU_MASK (15)

QEMU_BUILD_BUG_ON(MMUIDX_LAST > TB_FLAGS_MMU_MASK);
QEMU_BUILD_BUG_ON(MMUIDX_LAST >= NB_MMU_MODES);

/*
 * Vector width (UVCR.VL) in tb_flags, bits 20..22.  The translator sizes every
 * gvec operation from the width in effect, so code translated at one width must
 * never be re-executed at another: the width has to be part of the TB key, the
 * same way arm keys on SVE VQ and riscv on vtype/VL.
 *
 * No tb_flush is needed on a width change.  MTS always ends the TB (see
 * gen_system_move()), so the block after a UVCR write re-enters the lookup and
 * hashes on the new width.
 *
 * Three bits hold the whole architectural 0..5 encoding, so widening beyond the
 * currently implemented UVCR_VL_MIN..UVCR_VL_MAX needs no re-encoding here.
 */
#define TB_FLAGS_VW_SHIFT 20
#define TB_FLAGS_VW_MASK  (0x7u << TB_FLAGS_VW_SHIFT)

uint32_t tachyum_tb_cpu_flags(CPUTACHYUMState *env);

tachyum_wp_t get_wp_type(target_ulong ctrl, unsigned mask_read, unsigned mask_write);
int get_watched_length(uint64_t ctrl, int idx);

void csr_write_helper(CPUTACHYUMState *env, target_ulong val_to_write, target_ulong csrno, target_ulong whence, target_ulong flags);
target_ulong csr_read_helper(CPUTACHYUMState *env, target_ulong csrno, target_ulong flags);

#if !defined(CONFIG_USER_ONLY)
void tachyum_set_local_interrupt(TACHYUMCPU *cpu, target_ulong mask, int value);
void tachyum_switch_level(CPUTACHYUMState *env, enum TachyumPrivLvl src_lvl, enum TachyumPrivLvl dst_lvl);
#endif

void tachyum_cpu_register_gdb_regs(CPUState *cs);

MMUFaultType get_physical_address_in_stage(CPUTACHYUMState *env, hwaddr *pa,
uint32_t *prot, uint32_t *page_size, target_ulong va, uint32_t access_type, uint64_t stage,
bool is_debug);

enum {
    PWALK_STAGE_HYP,
    PWALK_STAGE_GUEST,
    PWALK_STAGE_NORMAL,
};

void tachyum_change_state_complete(CPUTACHYUMState *env, TachyumCPL src_lvl, TachyumCPL dst_lvl, bool in_exc);

/* not real reg */
FIELD(SYSFLAGS, IN_GUEST, 0, 1)         /* Running as guest under or */
FIELD(SYSFLAGS, ISR_INFO, 1, 1)         /* Additional XISR_INFO */
FIELD(SYSFLAGS, FPGA_MODE, 2, 1)        /* Switch CPU to FPGA-expected behavior */
FIELD(SYSFLAGS, PRECISE_PURGE, 3, 1)           /* Use a new Page Walk format */

static inline bool tachyum_has_fpga_mode(CPUTACHYUMState *env)
{
    return (env->sysflags & R_SYSFLAGS_FPGA_MODE_MASK);
}

static inline bool tachyum_has_precise_purge(CPUTACHYUMState *env)
{
    return (env->sysflags & R_SYSFLAGS_PRECISE_PURGE_MASK);
}

#include "exec/cpu-common.h"
#include "exec/cpu-interrupt.h"

static inline uint64_t env_to_cpuid(CPUTACHYUMState *env)
{
    CPUState *cs = env_cpu(env);
    return cs->cpu_index;
}

#endif /* TACHYUM_CPU_H */
