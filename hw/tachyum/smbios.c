/*
 * QEMU Tachyum SMBIOS table generator
 *
 * Copyright (C) 2020 Tachyum, Inc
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
#include "hw/nvram/fw_cfg.h"
#include "hw/firmware/smbios.h"
#include "hw/tachy/virt.h"
#include "hw/tachy/tachy_smbios.h"
#include "qapi/error.h"

void tachyum_smbios_build(ProdigyMachineState *s)
{
    MachineClass *mc = MACHINE_GET_CLASS(s);
    uint8_t *smbios_tables, *smbios_anchor;
    size_t smbios_tables_len, smbios_anchor_len;
    const char *product = "QEMU: Tachyum Virtual Machine";
    const struct smbios_phys_mem_area smbios_mems[] = {
        // base memmory
        [0] = {s->memmap[VIRT_DRAM].base, MACHINE(s)->ram_size}
    };

    smbios_set_defaults("QEMU", product, mc->name);

    smbios_get_tables(MACHINE(s), SMBIOS_ENTRY_POINT_TYPE_64,
                      smbios_mems, sizeof(smbios_mems)/16,
                      &smbios_tables, &smbios_tables_len,
                      &smbios_anchor, &smbios_anchor_len,
		      &error_fatal);

    if (smbios_anchor) {
        fw_cfg_add_file(s->fw_cfg, "etc/smbios/smbios-tables",
                        smbios_tables, smbios_tables_len);
        fw_cfg_add_file(s->fw_cfg, "etc/smbios/smbios-anchor",
                        smbios_anchor, smbios_anchor_len);
    }
}
