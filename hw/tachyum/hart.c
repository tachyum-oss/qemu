/*
 * QEMU Tachyum Hart Array
 *
 * Copyright (c) 2017 SiFive, Inc.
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

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "system/reset.h"
#include "hw/sysbus.h"
#include "target/tachyum/cpu.h"
#include "hw/qdev-properties.h"
#include "hw/tachy/tachy_hart.h"


static const Property tachyum_harts_props[] = {
    DEFINE_PROP_UINT32("num-harts", TACHYUMHartArrayState, num_harts, 1),
    DEFINE_PROP_STRING("cpu-type", TACHYUMHartArrayState, cpu_type),
};

static void tachyum_harts_cpu_reset(void *opaque)
{
    TACHYUMCPU *cpu = opaque;
    cpu_reset(CPU(cpu));
}

static bool tachyum_hart_realize(TACHYUMHartArrayState *s, int idx,
                               char *cpu_type, Error **errp)
{
    object_initialize_child(OBJECT(s), "harts[*]", &s->harts[idx], cpu_type);
    qemu_register_reset(tachyum_harts_cpu_reset, &s->harts[idx]);
    return qdev_realize(DEVICE(&s->harts[idx]), NULL, errp);
}

static void tachyum_harts_realize(DeviceState *dev, Error **errp)
{
    TACHYUMHartArrayState *s = TACHYUM_HART_ARRAY(dev);
    int n;

    s->harts = g_new0(TACHYUMCPU, s->num_harts);

    for (n = 0; n < s->num_harts; n++) {
        if (!tachyum_hart_realize(s, n, s->cpu_type, errp)){
            return;
        }
    }
}

static void tachyum_harts_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    device_class_set_props(dc, tachyum_harts_props);
    dc->realize = tachyum_harts_realize;
}

static const TypeInfo tachyum_harts_info = {
    .name          = TYPE_TACHYUM_HART_ARRAY,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TACHYUMHartArrayState),
    .class_init    = tachyum_harts_class_init,
};

static void tachyum_harts_register_types(void)
{
    type_register_static(&tachyum_harts_info);
}

type_init(tachyum_harts_register_types)
