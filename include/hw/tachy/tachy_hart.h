/*
 * QEMU Tachyum Hart Array interface
 *
 * Copyright (c) 2018 Tachyum, Ltd., ilesik@tachyum.com
 *
 * Holds the state of a heterogenous array of Tachyum harts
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

#ifndef HW_TACHYUM_HART_H
#define HW_TACHYUM_HART_H

#define TYPE_TACHYUM_HART_ARRAY "tachy.hart_array"

#define TACHYUM_HART_ARRAY(obj) \
    OBJECT_CHECK(TACHYUMHartArrayState, (obj), TYPE_TACHYUM_HART_ARRAY)

typedef struct TACHYUMHartArrayState {
    /*< private >*/
    SysBusDevice parent_obj;

    /*< public >*/
    uint32_t num_harts;
    char *cpu_type;
    TACHYUMCPU *harts;
} TACHYUMHartArrayState;

#endif
