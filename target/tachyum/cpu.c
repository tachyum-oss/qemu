/*
 * QEMU TACHYUM CPU
 *
 * Copyright (c) 2018 Igor Lesik, ilesik@tachyum.com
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

#define DEFINE_SPR_RESET
#define DEFINE_SPR_INFO_BITS

#include "qemu/osdep.h"
#include "qemu/qemu-print.h"
#include "qemu/log.h"
#include "qemu/ctype.h"
#include "qemu/guest-random.h"
#include "cpu.h"
#include "qapi/error.h"
#include "migration/vmstate.h"
#include "tcg/tcg.h"
#include "exec/translation-block.h"
#include "accel/tcg/tb-cpu-state.h"

#ifndef CONFIG_USER_ONLY
#include "hw/tachy/virt.h"
#include "hw/tachy/tachy_numa.h"
#include "kvm_tachy.h"
#include "hw/loader.h"
#endif

/* Prodigy CPU definitions */

const char * const tachyum_int_regnames[] = {
  "sp ", "tp ", "r2 ", "r3 ", "r4 ", "r5 ", "r6 ", "r7 ",
  "r8 ", "r9 ", "r10", "r11", "r12", "r13", "r14", "ra ",
  "r16", "r17", "r18", "r19", "r20", "r21", "r22", "r23",
  "r24", "r25", "r26", "r27", "r28", "r29", "r30", "r31"
};

const char * const tachyum_excp_names[] = {
    [V_DIRTY]        = "v_dirty",
    [V_ACCESS]       = "v_access",
    [V_BREAK]        = "v_break",
    [V_EXTINT]       = "v_extint",
    [V_VEXTINT]      = "v_vextint",
    [V_PAGE]         = "v_page",
    [V_SSTEP]        = "v_sstep",
    [V_GENERAL]      = "v_general",
    [V_DEBUG]        = "v_debug",
    [V_UNALGN]       = "v_unalgn",
    [V_FP_FAULT]     = "v_fp_fault",
    [V_0x05800]      = "v_0x05800",
    [V_VIRT]         = "v_virt",
    [V_PERF]         = "v_perf",
    [V_RIGHTS]       = "v_rights",
    [V_TAKEN_BR]     = "v_taken_br",
    [V_UNSUP]        = "v_unsup",
    [V_LOW_PRIV]     = "v_low_priv",
    [V_THERM]        = "v_therm",
    [V_MCR]          = "v_mcr",
    [V_INIT]         = "v_init",
    [V_PMI]          = "v_pmi",
    [V_TIMER]        = "v_timer",
    [V_CMC]          = "v_cmc",
    [V_ERR]          = "v_err",
    [V_IPI0]         = "v_ipi0",
    [V_IPI1]         = "v_ipi1",
    [V_IPI2]         = "v_ipi2",
    [V_IPI3]         = "v_ipi3",
    [V_KHCALL]       = "v_khcall",
    [V_EPIN0]        = "v_epin0",
    [V_EPIN1]        = "v_epin1",
    [V_RUVR]         = "v_ruvr",
    [V_MCR_FAULT]    = "v_mcr_fault",
    [V_DIVIDE_ERROR] = "v_divide_error",
    [V_SMM]          = "v_smm",
    [V_IPU]          = "v_ipu",
    [V_SEC]          = "v_sec",
    "none",
};

const char * const tachyum_priv_level[] = {
    "SYSTEM",
    "HYPER",
    "KERNEL",
    "USER"
};

typedef struct TACHYUMCPUInfo {
    const int bit_widths;
    const char *name;
    void (*initfn)(Object *obj);
} TACHYUMCPUInfo;

#if !defined(CONFIG_USER_ONLY)
static void set_feature(CPUTACHYUMState *env, int feature)
{
    env->features |= (1ULL << feature);
}

static void set_resetvec(CPUTACHYUMState *env, target_ulong resetvec)
{
    env->resetvec = resetvec;
}
#endif

static void tachyum_any_cpu_init(Object *obj)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(obj);
    CPUTACHYUMState *env = &cpu->env;

    // p0 is const predicate register with all bits set to 1
    env->predr[0] = ~(PRED_T)0;
#if !defined(CONFIG_USER_ONLY)
    target_ulong rstvec = DEFAULT_RSTVEC;
    MachineState *ms = MACHINE(qdev_get_machine());
    if (object_class_dynamic_cast(ms->parent_obj.class, TYPE_PRODIGY_VIRT_MACHINE)) {
        ProdigyMachineState *pms = PRODIGY_VIRT_MACHINE(ms);
        env->sysflags = FIELD_DP64(env->sysflags, SYSFLAGS, ISR_INFO, pms->isr_info == ON_OFF_AUTO_ON);
        env->sysflags = FIELD_DP64(env->sysflags, SYSFLAGS, FPGA_MODE, pms->fpga_mode == ON_OFF_AUTO_ON);
        env->sysflags = FIELD_DP64(env->sysflags, SYSFLAGS, PRECISE_PURGE, pms->precise_purge == ON_OFF_AUTO_ON);
    }
    set_resetvec(env, rstvec);
    set_feature(env, TACHYUM_FEATURE_MMU);
#endif
}

static void tachyum_for_virtio_hart_cpu_init(Object *obj)
{
    tachyum_any_cpu_init(obj);
}

static ObjectClass *tachyum_cpu_class_by_name(const char *cpu_model)
{
    ObjectClass *oc;
    char *typename;
    char **cpuname;

    /*
     * Keep only the model name; any trailing "key=value" properties are
     * parsed separately by cc->parse_features().  max_tokens must be 2 --
     * with 1, g_strsplit() hands back the whole string, commas included.
     */
    cpuname = g_strsplit(cpu_model, ",", 2);
    typename = g_strdup_printf(TACHYUM_CPU_TYPE_NAME("%s"), cpuname[0]);
    oc = object_class_by_name(typename);
    g_strfreev(cpuname);
    g_free(typename);
    if (!oc || !object_class_dynamic_cast(oc, TYPE_TACHYUM_CPU) ||
        object_class_is_abstract(oc)) {
        return NULL;
    }
    return oc;
}

static void tachyum_cpu_dump_state(CPUState *cs, FILE *f, int flags)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "pc      ", env->pc);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "rsp     ", env->spr[CSR_RSP]);
    if (flags & (CPU_DUMP_FPU|CPU_DUMP_VPU))
        qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "fcsr    ", tachyum_cpu_get_fcsr(env));
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "utime   ", env->spr[CSR_UTIME]);
#if !defined(CONFIG_USER_ONLY)
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "vcore   ", env->spr[CSR_KCORE]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "csr     ", env->spr[CSR_CSR]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kcsr    ", env->spr[CSR_KCSR]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "ktp     ", env->spr[CSR_KTP]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kip     ", env->spr[CSR_KIP]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kifa    ", env->spr[CSR_KIFA]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kisr    ", env->spr[CSR_KISR]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kivt    ", env->spr[CSR_KIVT]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "ktimer  ", env->spr[CSR_KTIMER]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "ktime   ", env->spr[CSR_KTIME]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kbpt0   ", env->spr[CSR_KBPT0]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kbpt1   ", env->spr[CSR_KBPT1]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kbpt2   ", env->spr[CSR_KBPT2]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kbpt3   ", env->spr[CSR_KBPT3]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kbpctr  ", env->spr[CSR_KBPCTR]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kwpt0   ", env->spr[CSR_KWPT0]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kwpt1   ", env->spr[CSR_KWPT1]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kwpt2   ", env->spr[CSR_KWPT2]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kwpt3   ", env->spr[CSR_KWPT3]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "kwpctr  ", env->spr[CSR_KWPCTR]);
    qemu_fprintf(f, " %s " TARGET_FMT_lx "\n", "ktimeofs", env->spr[CSR_KTIMEOFS]);
#endif

    for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
        qemu_fprintf(f, " %s " TARGET_FMT_lx,
                     tachyum_int_regnames[i], env->gpr[i]);
        if ((i & 3) == 3)
            qemu_fprintf(f, "\n");
    }

    if (!(flags & (CPU_DUMP_FPU|CPU_DUMP_VPU)))
        return;

    if (!(flags & CPU_DUMP_VPU)) {
        for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
            qemu_fprintf(f, " d%-2d %016" PRIx64, i, env->vfpr[i].d[0]);
            if ((i & 3) == 3)
                qemu_fprintf(f, "\n");
        }
        return;
    }

    for (int i = 0; i < TACHYUM_NUM_REGISTERS; i++) {
        qemu_fprintf(f, " v%-2d", i);
        for (int j = 0; j < VRF_SZ64; j++) {
            qemu_fprintf(f, " %016" PRIx64, env->vfpr[i].d[j]);
            if ((j & 3) == 3) {
                qemu_fprintf(f, "\n");
                if (j < VRF_SZ64 - 1)
                    qemu_fprintf(f, "    ");
            }
        }
    }

    for (int i = 0; i < PREG_SZ; i++) {
#if VLEN_BITS == 512
        qemu_fprintf(f, " p%d  " TARGET_FMT_lx " ",
                     i, (target_ulong)(env->predr[i]));
#elif VLEN_BITS == 1024
        qemu_fprintf(f, " p%d  " TARGET_FMT_lx " " TARGET_FMT_lx,
                     i, (target_ulong)(env->predr[i] >> 64), (target_ulong)(env->predr[i]));
#else
        #error "Define correct debug print"
#endif
        if (i & 1)
            qemu_fprintf(f, "\n");
    }
}

static void tachyum_cpu_set_pc(CPUState *cs, vaddr value)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    env->pc = value;
}

static vaddr tachyum_cpu_get_pc(CPUState *cs)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    return env->pc;
}

static void tachyum_cpu_synchronize_from_tb(CPUState *cs, const TranslationBlock *tb)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    tcg_debug_assert(!(cs->tcg_cflags & CF_PCREL));
    env->pc = tb->pc;
}

#ifndef CONFIG_USER_ONLY
static bool tachyum_cpu_has_work(CPUState *cs)
{
    return tachyum_cpu_has_pending_irq(cs);
}
#endif /* !CONFIG_USER_ONLY */


static void tachyum_restore_state_to_opc(CPUState *cs,
                        const TranslationBlock *tb,
                        const uint64_t *data)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    env->pc = data[0];
}

static inline target_ulong ulong_random(void) // return all 64 bits garbage
{
#ifdef CONFIG_USER_ONLY
    /*
     * In user mode cpu_reset() runs before linux-user/main.c initializes
     * the guest RNG (-seed / qcrypto_init), so qemu_guest_getrandom would
     * read from an uninitialized fd 0 -- i.e. steal the guest's stdin.
     * The garbage-filled SPRs are not guest-visible here anyway; keep the
     * user-mode reset deterministic instead.
     */
    return 0;
#else
    /*
     * Garbage-fill the undefined SPR reset bits.  Use QEMU's guest-random
     * facility rather than srand(time(0))/random(): it is thread-safe (SPR
     * reset runs concurrently under MTTCG) and, when the machine is started
     * with -seed, deterministic across runs so record/replay, migration and
     * CI stay reproducible.  It never derives from host wall-clock time.
     */
    uint64_t val;
    qemu_guest_getrandom_nofail(&val, sizeof(val));
    return val;
#endif
}

static void tachyum_cpu_reset(Object *obj, ResetType type)
{
    CPUState *cs = CPU(obj);
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    TACHYUMCPUClass *mcc = TACHYUM_CPU_GET_CLASS(cpu);
    CPUTACHYUMState *env = &cpu->env;

    if (mcc->parent_phases.hold) {
        mcc->parent_phases.hold(obj, type);
    }

//     SPR initialization order currently : 2 phases
//
//     first, garbage -> every register
//
//     second, init values where specified
//
//     there’s now table with valid-mask, read-only mask and write-only mask
//
//     garbage go only into (valid & ~ro & ~wo) bits

    for (int i = 0; i < TACHYUM_NUM_SREGS ; i++) {
        env->spr[i] = ulong_random() & spr_info_bits[i].valid_mask & ~spr_info_bits[i].rd_only_mask & ~spr_info_bits[i].wr_only_mask;
    }

    for (int i = 0; i < (sizeof(spr_reset) / sizeof(spr_reset[0])) ; i++) {
        env->spr[spr_reset[i].index] &=  ~spr_reset[i].mask;
        env->spr[spr_reset[i].index] |=  spr_reset[i].value & spr_reset[i].mask;
    }

    /*
     * The vector width must be an implemented one from the very first
     * instruction: the translator sizes gvec operations from it, and an
     * oprsz of 0 asserts.  UVCR itself is not in spr_reset[], so it comes
     * out of the garbage-fill above holding any of 0..7 -- including the
     * reserved encodings, which tachyum_set_vec_size() refuses.  Seed
     * vec_size directly instead of deriving it from UVCR.
     */
    env->vec_size = VLEN;

#if defined(CONFIG_USER_ONLY)
    /* Default CSR is taken from UCSR */
    env->spr[CSR_CSR] = FIELD_DP64(0, xCSR, CPL, USER_LVL);
    /*
     * Nothing programs UVCR before the guest runs in user mode, so make it
     * read back the width actually in effect.  In system mode UVCR keeps its
     * garbage reset value: firmware/glibc startup programs it before the
     * first VRF op.
     */
    env->spr[CSR_UVCR] = FIELD_DP64(0, UVCR, VL, tachyum_vec_size_to_vl(VLEN));
#else
    /*
     * xCORE identifies a core as (socket, core-within-socket).  The machine
     * lays sockets out contiguously -- socket S owns the global CPU indices
     * [S * cpus_per_socket, (S + 1) * cpus_per_socket) (see hw/tachyum/ipi.c)
     * -- so split cpu_index the same way virt.c partitions it, using the same
     * socket-count helper so SCKT/VCORE stay consistent with the IPI/TIC/DRAM
     * layout.  With a single socket SCKT is 0 and VCORE == cpu_index.
     */
    MachineState *ms = MACHINE(qdev_get_machine());
    uint32_t socket_nr = tachyum_numa_socket_count(ms);
    uint32_t cpus_per_socket = ms->smp.cpus / socket_nr;

    /* Set current core */
    env->spr[CSR_HCORE] = FIELD_DP64(0, xCORE, VCORE,
                                     cs->cpu_index % cpus_per_socket);
    env->spr[CSR_HCORE] = FIELD_DP64(env->spr[CSR_HCORE], xCORE, SCKT,
                                     cs->cpu_index / cpus_per_socket);
    env->spr[CSR_KCORE] = env->spr[CSR_HCORE]; /* TODO: need discusssion */

    env->spr[CSR_HGID] = 0;

    env->pc = env->resetvec;
    // env->kern_kum_pid = 0;

    /* After reset set protection level according to machine argument */
    enum TachyumPrivLvl boot_cpl = HYPV_LVL;
    if (object_class_dynamic_cast(ms->parent_obj.class, TYPE_PRODIGY_VIRT_MACHINE)) {
        ProdigyMachineState *pms = PRODIGY_VIRT_MACHINE(ms);
        boot_cpl = pms->cpl;
    }

    assert(boot_cpl == HYPV_LVL || boot_cpl == KERN_LVL || boot_cpl == SYSM_LVL);

    env->spr[CSR_CSR] = FIELD_DP64(0, xCSR, CPL, boot_cpl);

    switch (boot_cpl) {
        case SYSM_LVL:
            env->supported_cpls = (1 << (USER_LVL)) | (1 << (KERN_LVL)) | (1 << (HYPV_LVL)) | (1 << (SYSM_LVL));
            break;
        case HYPV_LVL:
            env->supported_cpls = (1 << (USER_LVL)) | (1 << (KERN_LVL)) | (1 << (HYPV_LVL));
            break;
        case KERN_LVL:
            env->supported_cpls = (1 << (USER_LVL)) | (1 << (KERN_LVL));
            break;
        default:
            assert(0);
            break;
    }

    if (boot_cpl == KERN_LVL) {
        env->spr[CSR_HTIMEOFS] = 0;
        env->spr[CSR_HSVR] = 0;
        env->spr[CSR_HGID] = 0;
    }

    env->except_lvl = EXCLVL_DEFAULT;

#endif
    cs->exception_index = EXCP_NONE;

    // We use 0 as we set details with, e.g., set_float_2nan_prop_rule
    set_default_nan_mode(0, &env->fp_status);
    // set default value - it is updated by FCSR setting
    set_float_rounding_mode(float_round_nearest_even, &env->fp_status);

    /* Default NaN: sign bit set, most significant frac bit set */
    set_float_default_nan_pattern(0b11000000, &env->fp_status);

    set_float_detect_tininess(float_tininess_after_rounding, &env->fp_status);
    set_float_ftz_detection(float_ftz_after_rounding, &env->fp_status);
    set_float_2nan_prop_rule(float_2nan_prop_ab, &env->fp_status);
    set_float_3nan_prop_rule(float_3nan_prop_abc, &env->fp_status);
    set_float_infzeronan_rule(float_infzeronan_dnan_never | float_infzeronan_suppress_invalid, &env->fp_status);
    set_float_input_denormal_used_int_cvt(true, &env->fp_status);
    set_float_nan_int_cvt_like_inf(true, &env->fp_status);

    tachyum_clear_atomic(env);

#ifndef CONFIG_USER_ONLY
    if (kvm_enabled()) {
        kvm_tachyum_reset_vcpu(cs);
    }
#endif
}

uint32_t tachyum_tb_cpu_flags(CPUTACHYUMState *env)
{
    uint32_t flags;

#if defined(CONFIG_USER_ONLY)
    flags = 0;
#else
    // IMPORTANT NOTE
    // It is required to update flags if some CPU state is changed.
    // The good example is SSE flag (single stepping). If CPU starts to
    // singlestep, it has to change the flag, because it is changed CPU state.
    // The result is changed hash of TBs, so the old TB are not used
    // and the new one are translated and executed.
    // Without taking the SSE flag into the state, single stepping would not work correctly

    /* 16 bits are reserved by mmu_idx */
    flags = tachyum_env_mmu_index(env, 0) |
            (FIELD_EX64(env->spr[CSR_CSR], xCSR, SS) << 16) |
            (FIELD_EX64(env->spr[CSR_CSR], xCSR, WE) << 17) |
            (FIELD_EX64(env->spr[CSR_HSVR], xSVR, KHR) << 18) |
            ((env->spr[CSR_HGID] == 0) << 19);
#endif

    /*
     * Both modes: UVCR is a user-level SPR, so a linux-user guest can change
     * the vector width just as a system-mode one can.  Derived from vec_size
     * rather than from UVCR itself because vec_size is always an implemented
     * width (reset default plus range-checked writes), while UVCR may still
     * hold its garbage reset value in system mode.
     */
    flags |= tachyum_vec_size_to_vl(env->vec_size) << TB_FLAGS_VW_SHIFT;

    return flags;
}

#ifndef CONFIG_USER_ONLY
/*
 * Unaligned accesses are legal (the UMA counter exists to count them), so a
 * page-crossing access can land here; a 64-bit flat address space has no
 * wrap semantics to model -- pass the incremented address through.
 */
static vaddr tachyum_pointer_wrap(CPUState *cs, int mmu_idx,
                                  vaddr result, vaddr base)
{
    return result;
}
#endif

static TCGTBCPUState tachyum_get_tb_cpu_state(CPUState *cs)
{
    CPUTACHYUMState *env = cpu_env(cs);

    return (TCGTBCPUState){
        .pc = env->pc,
        .flags = tachyum_tb_cpu_flags(env),
    };
}

static int tachyum_cpu_mmu_index(CPUState *cs, bool ifetch)
{
    return tachyum_env_mmu_index(cpu_env(cs), ifetch);
}

static void tachyum_cpu_disas_set_info(CPUState *s, disassemble_info *info)
{
    info->endian = BFD_ENDIAN_LITTLE;
    info->print_insn = print_insn_tachyum;
}

static void tachyum_cpu_realize(DeviceState *dev, Error **errp)
{
    CPUState *cs = CPU(dev);
    TACHYUMCPUClass *mcc = TACHYUM_CPU_GET_CLASS(dev);
    Error *local_err = NULL;

    cpu_exec_realizefn(cs, &local_err);
    if (local_err != NULL) {
        error_propagate(errp, local_err);
        return;
    }

    tachyum_cpu_register_gdb_regs(cs);

    qemu_init_vcpu(cs);
    cpu_reset(cs);

    mcc->parent_realize(dev, errp);
}

static void tachyum_cpu_init(Object *obj)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(obj);

    cpu->num_breakpoints = TACHYUM_HW_BREAKPOINT_NUMBER;
    cpu->num_watchpoints = TACHYUM_HW_WATCHPOINT_NUMBER;
}

#ifndef CONFIG_USER_ONLY

#include "hw/core/sysemu-cpu-ops.h"

static const struct SysemuCPUOps tachyum_sysemu_ops = {
    .has_work = tachyum_cpu_has_work,
    .get_phys_page_debug = tachyum_cpu_get_phys_page_debug,
    .write_elf64_note = tachyum_cpu_write_elf64_note,
    .legacy_vmsd = &vmstate_tachyum_cpu,
};
#endif

#include "accel/tcg/cpu-ops.h"

static const TCGCPUOps tachyum_tcg_ops = {
    /*
     * configs/targets/tachyum-softmmu.mak carried TARGET_SUPPORTS_MTTCG=y from
     * the port's first commit through the whole 10.0 line, so
     * qemu-system-tachyum has always run its vCPUs in parallel host threads.
     * 10.1 (a3d40b5eff) replaced that define with this field; the conversion is
     * "=y" -> true, and the acquire/release barriers the translator emits for
     * the ld.aq/st.rl family are written on that assumption.
     */
    .mttcg_supported = true,
    /* Weakly ordered guest: the translator emits its own barriers. */
    .guest_default_memory_order = 0,

    .initialize = tachyum_translate_init,
    .translate_code = tachyum_translate_code,
    .get_tb_cpu_state = tachyum_get_tb_cpu_state,
    .synchronize_from_tb = tachyum_cpu_synchronize_from_tb,
    .restore_state_to_opc = tachyum_restore_state_to_opc,
    .mmu_index = tachyum_cpu_mmu_index,
    .debug_excp_handler = tachyum_debug_excp_handler,

#ifndef CONFIG_USER_ONLY
    .cpu_exec_interrupt = tachyum_cpu_exec_interrupt,
    .tlb_fill_align = tachyum_cpu_tlb_fill_align,
    .pointer_wrap = tachyum_pointer_wrap,
    .cpu_exec_halt = tachyum_cpu_has_work,
    .cpu_exec_reset = cpu_reset,
    .do_interrupt = tachyum_cpu_do_interrupt,
    .do_transaction_failed = tachyum_cpu_do_transaction_failed,
    .do_unaligned_access = tachyum_cpu_do_unaligned_access,
    //.adjust_watchpoint_address = tachyum_adjust_watchpoint_address,
    //.debug_check_watchpoint = tachyum_debug_check_watchpoint,
    .debug_check_breakpoint = tachyum_debug_check_breakpoint,
#endif /* !CONFIG_USER_ONLY */
};

static void tachyum_cpu_class_init(ObjectClass *c, const void *data)
{
    TACHYUMCPUClass *mcc = TACHYUM_CPU_CLASS(c);
    CPUClass *cc = CPU_CLASS(c);
    DeviceClass *dc = DEVICE_CLASS(c);
    ResettableClass *rc = RESETTABLE_CLASS(c);

    device_class_set_parent_realize(dc, tachyum_cpu_realize,
                                    &mcc->parent_realize);

    resettable_class_set_parent_phases(rc, NULL, tachyum_cpu_reset, NULL,
                                       &mcc->parent_phases);

    cc->class_by_name = tachyum_cpu_class_by_name;
    cc->dump_state = tachyum_cpu_dump_state;
    cc->set_pc = tachyum_cpu_set_pc;
    cc->get_pc = tachyum_cpu_get_pc;
    cc->gdb_read_register = tachyum_cpu_gdb_read_register;
    cc->gdb_write_register = tachyum_cpu_gdb_write_register;
    cc->gdb_num_core_regs = TACHYUM_NUM_REGISTERS; // 32 core + 1 for PC
    // TODO: We should split the regs.
    //    gdb_num_core_regs = TACHYUM_NUM_REGISTERS + 1; // +1 for PC
    //    tachyum-core.xml will contain only these regs. Other vector, predicate, special ... will be added as other groups
    // * take a look on aarch64 for inspiration
    // probably we will need to change the number of PC reg to 32 - immediately after core regs (there might be an issue
    // with the gdbsim because of vector regs)
    // For now, I disable core xml file at all (Lukas)
    // It is breaking gdb tests with rwin. It provides register description to GDB. GDB already has own description.
    // Despite the fact that these descriptions are same, something screws up and e.g. RSP reg is handled wrongly.
    // With SIM:
    //     p $rsp
    //     { value_fetch_lazy (frame=0,regnum=73(rsp),...) -> register=73 bytes=[100280ff00000000] }
    // Witw QEMU:
    //    p $rsp
    //    { value_fetch_lazy (frame=0,regnum=223(rsp),...) -> register=223 bytes=[0012000040000000] }
    // It is possible that the target description from QEMU is appended or something similar. Anyway,
    // in the end tests as `gdb.base/advance.exp` are broken.
    cc->gdb_core_xml_file = "tachyum-core.xml";
    // other regs are registered by tachyum_cpu_register_gdb_regs
    /*
     * Deliberately no gdb_get_dynamic_xml: the vector/predicate widths in
     * gdb-xml/tachyum-fpu.xml are static by design (#347).
     *
     * In the ports that do generate one -- arm_gen_dynamic_svereg_feature()
     * sizing from cpu->sve_max_vq, ricsv_gen_dynamic_vector_feature() from
     * cpu->cfg.vlenb -- "dynamic" means the width is a per-CPU-instance
     * property, not that it tracks the runtime active vector length.  Here
     * VLEN_BITS is compile-time, so a generator would emit a constant equal
     * to the static XML.
     *
     * Sizing the description from env->vec_size would be actively wrong: gdb
     * fetches it once at attach, but the guest can retune UVCR.VL at any
     * time, and the register cache gdb builds from that XML would then skew
     * against the wire (see the comment above the getters in gdbstub.c).
     * The runtime length is already observable as the live value of the uvcr
     * SPR -- which is how SVE exposes it too, via the value of its 'vg'
     * register rather than by resizing the description.
     *
     * Revisit only if the vector width ever becomes a per-CPU-model property,
     * and then size to that per-instance maximum, still not to vec_size.
     */
    // The following setting applies for arm-like watchpoints
    //cc->gdb_stop_before_watchpoint = true;
    cc->disas_set_info = tachyum_cpu_disas_set_info;
#ifndef CONFIG_USER_ONLY
    cc->sysemu_ops = &tachyum_sysemu_ops;
    /*
     * No cc->get_arch_id override: the generic default already returns
     * cs->cpu_index, which is exactly the arch_id hw/tachyum/numa.c assigns
     * to each possible CPU (and the 'reg' cell hw/tachyum/fdt.c emits).
     */
#endif
    cc->tcg_ops = &tachyum_tcg_ops;
}

typedef struct TACHYUMCPUListState {
    fprintf_function cpu_fprintf;
    FILE *file;
} TACHYUMCPUListState;

static gint tachyum_cpu_list_compare(gconstpointer a, gconstpointer b,
                                     gpointer user_data)
{
    ObjectClass *class_a = (ObjectClass *)a;
    ObjectClass *class_b = (ObjectClass *)b;
    const char *name_a, *name_b;

    name_a = object_class_get_name(class_a);
    name_b = object_class_get_name(class_b);
    return strcmp(name_a, name_b);
}

static void tachyum_cpu_list_entry(gpointer data, gpointer user_data)
{
    const char *typename = object_class_get_name(OBJECT_CLASS(data));
    int len = strlen(typename) - strlen(TACHYUM_CPU_TYPE_SUFFIX);
    qemu_printf("  %.*s\n", len, typename);
}

void tachyum_cpu_list(void)
{
    GSList *list;

    list = object_class_get_list(TYPE_TACHYUM_CPU, false);
    qemu_printf("Available CPUs:\n");
    list = g_slist_sort_with_data(list, tachyum_cpu_list_compare, NULL);
    g_slist_foreach(list, tachyum_cpu_list_entry, NULL);
    g_slist_free(list);
}

#define DEFINE_CPU(type_name, initfn)      \
    {                                      \
        .name = type_name,                 \
        .parent = TYPE_TACHYUM_CPU,        \
        .instance_init = initfn            \
    }

static const TypeInfo tachyum_cpu_type_infos[] = {
    {
        .name = TYPE_TACHYUM_CPU,
        .parent = TYPE_CPU,
        .instance_size = sizeof(TACHYUMCPU),
        .instance_align = __alignof(TACHYUMCPU),
        .instance_init = tachyum_cpu_init,
        .abstract = true,
        .class_size = sizeof(TACHYUMCPUClass),
        .class_init = tachyum_cpu_class_init,
    },
    DEFINE_CPU(TYPE_TACHYUM_CPU_ANY,              tachyum_any_cpu_init),
    DEFINE_CPU(TYPE_TACHYUM_CPU_FOR_VIRTIO_HART,  tachyum_for_virtio_hart_cpu_init),
    //DEFINE_CPU(TYPE_TACHYUM_CPU_RV64GCSU_V1_09_1, rv64gcsu_priv1_09_1_cpu_init),
    //DEFINE_CPU(TYPE_TACHYUM_CPU_RV64GCSU_V1_10_0, rv64gcsu_priv1_10_0_cpu_init),
    //DEFINE_CPU(TYPE_TACHYUM_CPU_RV64IMACU_NOMMU,  rv64imacu_nommu_cpu_init),
    //DEFINE_CPU(TYPE_TACHYUM_CPU_SIFIVE_E51,       rv64imacu_nommu_cpu_init),
    //DEFINE_CPU(TYPE_TACHYUM_CPU_SIFIVE_U54,       rv64gcsu_priv1_10_0_cpu_init)
};

DEFINE_TYPES(tachyum_cpu_type_infos)
