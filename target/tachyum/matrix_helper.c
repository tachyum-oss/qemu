/*
 * Tachyum Matrix Emulation Helpers for QEMU.
 *
 * Copyright (c) 2021, Matus Kysel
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
#include "qemu/log.h"
#include "cpu.h"
#include "qemu/host-utils.h"
#include "qemu/main-loop.h"
#include "exec/helper-proto.h"
#include "math_helper.h"

#if VLEN_BITS == 1024

    #define MM_F32F32F32_ROWS 4
    #define MM_F32F32F32_COLS 4
    #define MM_F32F32F32_INNER 8

    #define MM_F64F64F64_ROWS 4
    #define MM_F64F64F64_COLS 4
    #define MM_F64F64F64_INNER 4

    #define MM_F64F32F64_ROWS 4
    #define MM_F64F32F64_COLS 4
    #define MM_F64F32F64_INNER 4

#elif VLEN_BITS == 512

    #define MM_F32F32F32_ROWS 4
    #define MM_F32F32F32_COLS 4
    #define MM_F32F32F32_INNER 4

    #define MM_F64F64F64_ROWS 2
    #define MM_F64F64F64_COLS 4
    #define MM_F64F64F64_INNER 2

    #define MM_F64F32F64_ROWS 2
    #define MM_F64F32F64_COLS 4
    #define MM_F64F32F64_INNER 2

#elif VLEN_BITS == 256

    #define MM_F32F32F32_ROWS 2
    #define MM_F32F32F32_COLS 2
    #define MM_F32F32F32_INNER 4

    #define MM_F64F64F64_ROWS 2
    #define MM_F64F64F64_COLS 2
    #define MM_F64F64F64_INNER 2

    #define MM_F64F32F64_ROWS 2
    #define MM_F64F32F64_COLS 2
    #define MM_F64F32F64_INNER 2

#endif

#define MADD_DDD(x, y, z, fp_status) (float64_muladd(x, y, z, 0, fp_status))
#define MADD_FFF(x, y, z, fp_status) (float32_muladd(x, y, z, 0, fp_status))
#define MADD_DDF(x, y, z, fp_status) (float64_muladd(x, y, float32_to_float64(z, fp_status), 0, fp_status))

#define GEN_MATRIX_HELPER_DEFINES
#include "matrix_helper.h"
