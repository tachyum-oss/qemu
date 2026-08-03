/*
 * Tachyum GDB Server Stub
 *
 * Copyright (c) 2018 Tachyum Ltd.
 *
 * Author: Igor Lesik, ilesik@tachyum.com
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

#include "qemu/osdep.h"
#include "exec/gdbstub.h"
#include "gdbstub/helpers.h"
#include "cpu.h"

#include "sim-tachyum.h"

int tachyum_cpu_gdb_read_register(CPUState *cs, GByteArray *mem_buf, int n)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    if (n < TACHYUM_NUM_REGISTERS) {
        return gdb_get_regl(mem_buf, env->gpr[n]);
    }
    return 0;
}

int tachyum_cpu_gdb_write_register(CPUState *cs, uint8_t *mem_buf, int n)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;

    if (n < TACHYUM_NUM_REGISTERS) {
        env->gpr[n] = ldtul_p(mem_buf);
        return sizeof(target_ulong);
    }
    return 0;
}

/*
 * gdb-xml/tachyum-fpu.xml is a static target description: it advertises
 * v0..v31 as SLEN_BITS wide and p0..p7 as 128 bits, for every build.  The
 * getters/setters below must transfer exactly that, whatever VLEN_BITS is set
 * to, or gdb's register cache (sized from the XML) goes out of step with the
 * wire and every register after the fpu block is skewed.
 *
 * Vectors are free: vfpr[] is a TachyumVectorReg, sized by SLEN_BITS rather
 * than VLEN_BITS, so the full width is always there to transfer.  Predicates
 * are not: PRED_T tracks PLEN_BITS, so predicate state really is narrower on a
 * VLEN < 1024 build, and gets zero-padded out to 16 bytes here.
 */
QEMU_BUILD_BUG_ON(SLEN_BITS != 1024);
QEMU_BUILD_BUG_ON(PLEN_BITS > 128);

static int tachyum_gdb_get_fpu(CPUState *cs, GByteArray *mem_buf, int n)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    if (n < TACHYUM_NUM_REGISTERS) {
        int res = 0;
        for (int i = 0; i < SLEN_64; i += 2) {
            res += gdb_get_reg128(mem_buf, env->vfpr[n].d[i + 1],
                                  env->vfpr[n].d[i]);
        }
        return res;
    }
    else if (n < TACHYUM_NUM_REGISTERS + PREG_SZ) {
        /*
         * Widen before shifting: >> 64 on a PRED_T that is only 64 bits wide
         * would be undefined, and the top half is simply zero there.
         */
        __uint128_t pred = env->predr[n - TACHYUM_NUM_REGISTERS];
        return gdb_get_reg128(mem_buf, (uint64_t)(pred >> 64), (uint64_t)pred);
    }
    return 0;
}

static int tachyum_gdb_set_fpu(CPUState *cs, uint8_t *mem_buf, int n)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    if (n < TACHYUM_NUM_REGISTERS) {
        for (int i = 0; i < SLEN_64; i++) {
            env->vfpr[n].d[i] = ldq_p(mem_buf + i * 8);
        }
        return SLEN_8;
    } else if (n < TACHYUM_NUM_REGISTERS + PREG_SZ) {
        /*
         * Consume all 16 bytes gdb sent; the cast drops what PRED_T
         * cannot hold.
         */
        __uint128_t pred = (((__uint128_t)ldq_p(mem_buf + 8)) << 64)
                           | (uint64_t)ldq_p(mem_buf);
        env->predr[n - TACHYUM_NUM_REGISTERS] = (PRED_T)pred;
        return 16;
    }
    return 0;
}

static int tachyum_gdb_get_spr(CPUState *cs, GByteArray *mem_buf, int n)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    if (n == 0) {
        return gdb_get_regl(mem_buf, env->pc);
    } else if (n < TACHYUM_NUM_SREGS + 1) {
        // TODO this is tricky and should be fixed - for GDB we put PC into special regs
        // with index 0. But also RSP is index 0 in  env->spr[]
        n--;
        /* env->spr[CSR_FCSR] is only a cache refreshed on architectural
         * reads; the live rounding mode and sticky flags derive from
         * env->fp_status (issue #445). */
        if (n == CSR_FCSR) {
            return gdb_get_regl(mem_buf, tachyum_cpu_get_fcsr(env));
        }
        return gdb_get_regl(mem_buf, env->spr[n]);
    }
    return 0;
}

static int tachyum_gdb_set_spr(CPUState *cs, uint8_t *mem_buf, int n)
{
    TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    CPUTACHYUMState *env = &cpu->env;
    if (n == 0) {
        env->pc = ldtul_p(mem_buf);
        return sizeof(target_ulong);
    } else if (n < TACHYUM_NUM_SREGS + 1) {
        // TODO this is tricky and should be fixed - for GDB we put PC into special regs
        // with index 0. But also RSP is index 0 in  env->spr[]
        n--;
        env->spr[n] = ldtul_p(mem_buf);
        /* A write to FCSR must reach env->fp_status, or it has no effect on
         * subsequent FP execution -- mirror the architectural write path
         * (issue #445). */
        if (n == CSR_FCSR) {
            tachyum_cpu_set_fcsr(env, env->spr[n]);
        }
        return sizeof(target_ulong);
    }
    return 0;
}

void tachyum_cpu_register_gdb_regs(CPUState *cs)
{
    //TACHYUMCPU *cpu = TACHYUM_CPU(cs);
    //CPUTACHYUMState *env = &cpu->env;

    gdb_register_coprocessor(cs, tachyum_gdb_get_fpu, tachyum_gdb_set_fpu,
        gdb_find_static_feature("tachyum-fpu.xml"), 0);


    gdb_register_coprocessor(cs, tachyum_gdb_get_spr, tachyum_gdb_set_spr,
        gdb_find_static_feature("tachyum-spr.xml"), 0);


}
