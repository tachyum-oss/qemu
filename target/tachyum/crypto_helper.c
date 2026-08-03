/*
 * Tachyum Cryptography Emulation Helpers for QEMU.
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
#include "cpu.h"
#include "qemu/host-utils.h"
#include "exec/helper-proto.h"
#include "predicate.h"
#include "tachyum-crypto.h"

/*
 * To overcome an instruction signature that uses one of the source registers
 * as the destination register, we need to use a temporary vector register.
 * Here we basically do a simple memcpy of the temp value to the dest register.
 * Example: vaesenc v0, v1, v0
 *
 * Both shapes below are bounded by the runtime vector width rather than the
 * compile-time register size (issue #459).  The single-block forms operate on
 * the low 128 bits and then clear the rest of the *vector*, which is
 * env->vec_size and not the 128 bytes of storage behind it; the wide (vn*)
 * forms iterate 128-bit blocks and so stop at VEC_LANES().  vec_size is at
 * least 32 bytes (UVCR.VL 1), so the "- 16" tail never goes negative.
 */

void helper_vsha256m1(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  vsha256_message1(env->temp1_vfpr.u32, env->vfpr[src1].u32, env->vfpr[src2].u32);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnsha256m1(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  for (int i = 0; i < VEC_LANES(env, 32); i += 4)
    vsha256_message1(env->temp1_vfpr.u32+i, env->vfpr[src1].u32+i, env->vfpr[src2].u32+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vsha256m2(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  vsha256_message2(env->temp1_vfpr.u32, env->vfpr[src1].u32, env->vfpr[src2].u32);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnsha256m2(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  for (int i = 0; i < VEC_LANES(env, 32); i += 4)
    vsha256_message2(env->temp1_vfpr.u32+i, env->vfpr[src1].u32+i, env->vfpr[src2].u32+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vsha256r2(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2, uint32_t src3)
{
  vsha256_rounds(env->temp1_vfpr.u32, env->vfpr[src1].u32, env->vfpr[src2].u32, env->vfpr[src3].u32);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnsha256r2(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2, uint32_t src3)
{
  for (int i = 0; i < VEC_LANES(env, 32); i += 4)
    vsha256_rounds(env->temp1_vfpr.u32+i, env->vfpr[src1].u32+i, env->vfpr[src2].u32+i, env->vfpr[src3].u32+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vsha256r2h(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2, uint32_t src3)
{
  vsha256_rounds(env->temp1_vfpr.u32, env->vfpr[src1].u32, env->vfpr[src2].u32, env->vfpr[src3].u32+2);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnsha256r2h(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2, uint32_t src3)
{
  for (int i = 0; i < VEC_LANES(env, 32); i += 4)
    vsha256_rounds(env->temp1_vfpr.u32+i, env->vfpr[src1].u32+i, env->vfpr[src2].u32+i, env->vfpr[src3].u32+i+2);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vaesenc(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  vaes_enc(env->temp1_vfpr.u8, env->vfpr[src1].u8, env->vfpr[src2].u8);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnaesenc(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  for (int i = 0; i < VEC_LANES(env, 8); i += 16)
    vaes_enc(env->temp1_vfpr.u8+i, env->vfpr[src1].u8+i, env->vfpr[src2].u8+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vaesencf(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  vaes_encf(env->temp1_vfpr.u8, env->vfpr[src1].u8, env->vfpr[src2].u8);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnaesencf(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  for (int i = 0; i < VEC_LANES(env, 8); i += 16)
    vaes_encf(env->temp1_vfpr.u8+i, env->vfpr[src1].u8+i, env->vfpr[src2].u8+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vaesdec(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  vaes_dec(env->temp1_vfpr.u8, env->vfpr[src1].u8, env->vfpr[src2].u8);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnaesdec(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  for (int i = 0; i < VEC_LANES(env, 8); i += 16)
    vaes_dec(env->temp1_vfpr.u8+i, env->vfpr[src1].u8+i, env->vfpr[src2].u8+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vaesdecf(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  vaes_decf(env->temp1_vfpr.u8, env->vfpr[src1].u8, env->vfpr[src2].u8);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnaesdecf(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t src2)
{
  for (int i = 0; i < VEC_LANES(env, 8); i += 16)
    vaes_decf(env->temp1_vfpr.u8+i, env->vfpr[src1].u8+i, env->vfpr[src2].u8+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vaeskeyg(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t imm)
{
  vaes_keyg(env->temp1_vfpr.u8, env->vfpr[src1].u8, imm);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnaeskeyg(CPUTACHYUMState *env, uint32_t dst, uint32_t src1, uint32_t imm)
{
  for (int i = 0; i < VEC_LANES(env, 8); i += 16)
    vaes_keyg(env->temp1_vfpr.u8+i, env->vfpr[src1].u8+i, imm);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}

void helper_vaesimc(CPUTACHYUMState *env, uint32_t dst, uint32_t src)
{
  vaes_imc(env->temp1_vfpr.u8, env->vfpr[src].u8);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, 16);
  memset(&env->vfpr[dst].u8[16], 0, env->vec_size - 16);
}

void helper_vnaesimc(CPUTACHYUMState *env, uint32_t dst, uint32_t src)
{
  for (int i = 0; i < VEC_LANES(env, 8); i += 16)
    vaes_imc(env->temp1_vfpr.u8+i, env->vfpr[src].u8+i);
  memcpy(&env->vfpr[dst], &env->temp1_vfpr, env->vec_size);
}
