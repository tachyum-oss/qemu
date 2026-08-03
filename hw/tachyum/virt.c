/*
 * QEMU Tachyum VirtIO Board
 *
 * Copyright (c) 2020 Tachyum, Inc
 *
 * Tachyum machine with 16550a UART and VirtIO MMIO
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
#include "qemu/help-texts.h"
#include "qemu/datadir.h"
#include "qemu/units.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "hw/hw.h"
#include "hw/boards.h"
#include "hw/loader.h"
#include "hw/char/serial.h"
#include "hw/char/serial-mm.h"
#include "hw/ssi/ssi.h"
#include "hw/sd/sd.h"
#include "hw/i2c/smbus_eeprom.h"
#include "hw/display/ramfb.h"
#include "target/tachyum/cpu.h"
#include "hw/tachy/tachy_htif.h"
#include "hw/tachy/tachy_timer.h"
#include "hw/tachy/tachy_tile_uart.h"
#include "hw/tachy/tachy_numa.h"
#include "hw/tachy/tachy_tic.h"
#include "hw/tachy/tachy_ipi.h"
#include "hw/tachy/tachy_mcrgen.h"
#include "hw/tachy/tachy_fdt.h"
#include "hw/tachy/tachy_acpi.h"
#include "hw/tachy/tachy_smbios.h"
#include "hw/tachy/tachy_pmu.h"
#include "hw/tachy/tachy_wdt.h"
#include "hw/tachy/tachy_mcc.h"
#include "hw/tachy/tachy_thermal.h"
#include "hw/tachy/virt.h"
#include "hw/char/cadence_uart.h"
#include "hw/qdev-properties.h"
#include "chardev/char.h"
#include "net/net.h"
#include "system/arch_init.h"
#include "system/device_tree.h"
#include "system/reset.h"
#include "hw/pci/pci.h"
#include "hw/pci-host/gpex.h"
#include "qapi/visitor.h"
#include "qapi/qapi-visit-common.h"
#include "elf.h"
#include "system/runstate.h"

#include <libfdt.h>

#include "tachyum-opc-ctor.h"

#define RW_BOOT_FLASH

#define TILE_UART_MAX_COUNT (2)
#define NUM_SPI_FLASHES     (1)

#define UART_PARTSZ     (0x100)
#define UART_SPACESZ    (UART_PARTSZ * UART_MAX_COUNT)
#define VIRTIO_PARTSZ   (0x00001000)
#define VIRTIO_SPACESZ  (VIRTIO_PARTSZ * VIRTIO_COUNT)
#define TIC_PARTSZ      (TACHYUM_TIC_MMIO_SIZE)
#define TIC_SPACESZ     (TIC_PARTSZ * TIC_MAX_COUNT)
#define SPI_SPACESZ     (0x00010000)
//TODO: fixme SPI_SPACESZ

// TODO: replace this define
#define GPEX_NUM_IRQS 4

static TachyumMemMapEntry virt_memmap[] = {

    /* [TYPE]         = {           base,     space_size,     part_size } */
    [VIRT_DRAM]       = {            0x0,            0x0 /* max 128T */ },
    // CDN NOTE: address space is not specified yet, last REG is located at 0x48
    [CDN_UART]        = { 0x3f0000000000,   UART_SPACESZ,   UART_PARTSZ },
    [VIRT_MCC]        = { 0xff0200000000,    MCC_SPACESZ,   MCC_SPACESZ },
    [VIRT_DEBUG]      = { 0x800000000000,          0x100,         0x100 },
    [VIRT_FW_CFG]     = { 0x800000000100,          0x100,         0x100 },
    [VIRT_UART]       = { 0x800000030000,   UART_SPACESZ,   UART_PARTSZ },
    [VIRT_RTC]        = { 0x800000031000,         0x1000,        0x1000 },
    [VIRT_VIRTIO]     = { 0x800000050000, VIRTIO_SPACESZ, VIRTIO_PARTSZ },
    [VIRT_SPI]        = { 0x800000060000,    SPI_SPACESZ,   SPI_SPACESZ },
    [VIRT_I2C]        = { 0x800000070000,    SPI_SPACESZ,   SPI_SPACESZ },
    [VIRT_WDT]        = { 0x800000080000,    SPI_SPACESZ,   SPI_SPACESZ },
    [VIRT_THERMAL]    = { 0x800000090000,    SPI_SPACESZ,   SPI_SPACESZ },
    /* First ~750MB PCIe MMIO window */
    [VIRT_PCIE_MMIO]  = { 0x800030000000,     0x2EFF0000,    0x2EFF0000 },
    /* 64k PCIe PIO window */
    [VIRT_PCIE_PIO]   = { 0x80005EFF0000,        0x10000,       0x10000 },
    /* 16M PCIe ECAM window */
    [VIRT_PCIE_ECAM]  = { 0x800060000000,     0x01000000,    0x01000000 },
    [VIRT_TIC]        = { 0x800070000000,    TIC_SPACESZ,    TIC_PARTSZ },
    /* 64MB Boot Flash */
    [VIRT_FLASH]      = { 0xFFFF00000000,      0x4000000,     0x4000000 },
    [VIRT_MROM]       = { 0xFFFFFFFFFC00,          0x400,         0x400 },
};

static TachyumIRQMap prodigy_irqmap[] = {
                                                /* 0 - is NONE_IRQ, 1 - is SPURIOUS_IRQ */
    [VIRT_VIRTIO]   = { 20 },                   /* 20 - 27 reserved for virtio */
    [VIRT_SPI]      = { 28 },                   /* 28 - SPI */
    [VIRT_PCIE]     = { 32 },
    [VIRT_RTC]      = { 9 },
    [VIRT_UART]     = { 10 },                   /* 10 - 13 UART0-UART3 */
    [CDN_UART]      = { 10 },                   /* 10 - 13 same as VIRT_UART */
    [VIRT_I2C]      = { 14 },                   /* 14 - I2C */
};

#define MEM_BASE_I(s, type, i)  (((s)->memmap[(type)].base) + ((s)->memmap[(type)].frag) * (i))
#define MEM_BASE(s, type)       ((s)->memmap[(type)].base)
#define MEM_FRAG(s, type)       (((s)->memmap[(type)].frag))
#define MEM_SIZE(s, type)       (((s)->memmap[(type)].size))
#define IRQ_TIC(s, type)        ((s)->irqmap[(type)].tic)
#define IRQ_NUM(s, type)        ((s)->irqmap[(type)].irqnum)

/* Properties */
static bool prodigy_virt_is_mcrgen_enabled(ProdigyMachineState *vms)
{
    return vms->mcrgen == ON_OFF_AUTO_ON ? true : false;
}

static void prodigy_virt_get_mcrgen(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto mcrgen = vms->mcrgen;

    visit_type_OnOffAuto(v, name, &mcrgen, errp);
}

static bool prodigy_virt_is_nodtb_disabled(ProdigyMachineState *vms)
{
    return vms->no_dtb == ON_OFF_AUTO_ON ? false : true;
}

static void prodigy_virt_set_mcrgen(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->mcrgen, errp);
}

static void prodigy_virt_get_nodtb(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto no_dtb = vms->no_dtb;

    visit_type_OnOffAuto(v, name, &no_dtb, errp);
}

static void prodigy_virt_set_nodtb(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->no_dtb, errp);
}

static void prodigy_virt_get_nofwcfg(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto no_fwcfg = vms->no_fwcfg;

    visit_type_OnOffAuto(v, name, &no_fwcfg, errp);
}

static void prodigy_virt_set_nofwcfg(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->no_fwcfg, errp);
}

static bool prodigy_virt_is_nofwcfg_enabled(ProdigyMachineState *vms)
{
    return vms->no_fwcfg == ON_OFF_AUTO_ON ? false : true;
}

static void prodigy_virt_get_isr_info(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto isr_info = vms->isr_info;

    visit_type_OnOffAuto(v, name, &isr_info, errp);
}

static void prodigy_virt_set_isr_info(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->isr_info, errp);
}

static void prodigy_virt_get_fpga_mode(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto isr_info = vms->fpga_mode;

    visit_type_OnOffAuto(v, name, &isr_info, errp);
}

static void prodigy_virt_set_fpga_mode(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->fpga_mode, errp);
}

static bool prodigy_virt_is_cdn_uart_enabled(ProdigyMachineState *vms)
{
    return vms->cdn_uart_periph_enabled == ON_OFF_AUTO_ON ? true : false;
}

static void prodigy_virt_get_cdn_uart(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->cdn_uart_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_cdn_uart(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->cdn_uart_periph_enabled, errp);
}

static bool prodigy_virt_is_tile_uart_enabled(ProdigyMachineState *vms)
{
    return vms->tile_uart_enabled == ON_OFF_AUTO_ON ? true : false;
}

static void prodigy_virt_get_tile_uart(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->tile_uart_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_tile_uart(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->tile_uart_enabled, errp);
}

static bool prodigy_virt_is_spi_enabled(ProdigyMachineState *vms)
{
    return vms->spi_periph_enabled == ON_OFF_AUTO_OFF ? false : true;
}

static void prodigy_virt_get_spi(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->spi_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_spi(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->spi_periph_enabled, errp);
}

static bool prodigy_virt_is_i2c_enabled(ProdigyMachineState *vms)
{
    return vms->i2c_periph_enabled == ON_OFF_AUTO_OFF ? false : true;
}

static void prodigy_virt_get_i2c(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->i2c_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_i2c(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->i2c_periph_enabled, errp);
}

static bool prodigy_virt_is_wdt_enabled(ProdigyMachineState *vms)
{
    return vms->wdt_periph_enabled == ON_OFF_AUTO_OFF ? false : true;
}

static void prodigy_virt_get_wdt(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->wdt_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_wdt(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->wdt_periph_enabled, errp);
}

static bool prodigy_virt_is_mcc_enabled(ProdigyMachineState *vms)
{
    return vms->mcc_periph_enabled == ON_OFF_AUTO_OFF ? false : true;
}

static void prodigy_virt_get_mcc(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->mcc_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_mcc(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->mcc_periph_enabled, errp);
}

static bool prodigy_virt_is_thermal_enabled(ProdigyMachineState *vms)
{
    return vms->thermal_periph_enabled == ON_OFF_AUTO_OFF ? false : true;
}

static void prodigy_virt_get_thermal(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->thermal_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_thermal(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->thermal_periph_enabled, errp);
}

static bool prodigy_virt_is_rtc_enabled(ProdigyMachineState *vms)
{
    return vms->rtc_periph_enabled == ON_OFF_AUTO_OFF ? false : true;
}

static void prodigy_virt_get_rtc(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto val = vms->rtc_periph_enabled;

    visit_type_OnOffAuto(v, name, &val, errp);
}

static void prodigy_virt_set_rtc(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->rtc_periph_enabled, errp);
}

static void prodigy_virt_get_precise_purge(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    OnOffAuto isr_info = vms->precise_purge;

    visit_type_OnOffAuto(v, name, &isr_info, errp);
}

static void prodigy_virt_set_precise_purge(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    visit_type_OnOffAuto(v, name, &vms->precise_purge, errp);
}

static char * virt_get_cpl(Object *obj, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    switch (vms->cpl) {
    case SYSM_LVL:
        return g_strdup("SYSM");
    case HYPV_LVL:
        return g_strdup("HYPV");
    case KERN_LVL:
        return g_strdup("KERN");
    default:
        g_assert_not_reached();
    }
}

static void virt_set_cpl(Object *obj, const char *value, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);

    if (!strcmp(value, "SYSM")) {
        vms->cpl = SYSM_LVL;
    } else if (!strcmp(value, "HYPV")) {
        vms->cpl = HYPV_LVL;
    } else if (!strcmp(value, "KERN")) {
        vms->cpl = KERN_LVL;
    } else {
        error_setg(errp, "Invalid cpl value");
        error_append_hint(errp, "Valid values are SYSM, HYP, or KERN.\n");
    }
}

static char * virt_get_loader_align(Object *obj, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    if (vms->loader_align & ((1 << 10) - 1))
        return g_strdup_printf("%ld", vms->loader_align);
    else if (vms->loader_align & ((1 << 20) - 1))
        return g_strdup_printf("%ldK", vms->loader_align >> 10);
    else if (vms->loader_align & ((1 << 30) - 1))
        return g_strdup_printf("%ldM", vms->loader_align >> 20);
    else
        return g_strdup_printf("%ldG", vms->loader_align >> 30);
}

static void virt_set_loader_align(Object *obj, const char *value, Error **errp)
{
    ProdigyMachineState *vms = PRODIGY_VIRT_MACHINE(obj);
    size_t len = strlen(value);
    uint64_t shift = 0;

    if (len) {
        switch (value[len - 1]) {
            case 'K': shift = 10; break;
            case 'M': shift = 20; break;
            case 'G': shift = 30; break;
        }
    }

    vms->loader_align = g_ascii_strtoll(value, NULL, 10);
    if (vms->loader_align & (vms->loader_align - 1)) {
        printf("Qemu: loader_align %s is not power of two \n", value);
        exit(1);
    }
    vms->loader_align = vms->loader_align << shift;
    if (vms->loader_align < 4096) {
        printf("Qemu: loader_align %s cannot be less than 4K \n", value);
        exit(1);
    }
}

static inline void create_fw_cfg(ProdigyMachineState *pms, AddressSpace *as)
{
    hwaddr base = MEM_BASE(pms, VIRT_FW_CFG);
    MachineState *ms = MACHINE(pms);

    // Initialize fw_cfg
    pms->fw_cfg = fw_cfg_init_mem_wide(base + 8, base, 8, base + 16, as);
    rom_set_fw(pms->fw_cfg);

    // Add hw info
    fw_cfg_add_i16(pms->fw_cfg, FW_CFG_NB_CPUS, ms->smp.cpus);
    fw_cfg_add_i64(pms->fw_cfg, FW_CFG_RAM_SIZE, ms->ram_size);
}

static void create_fdt(ProdigyMachineState *s)
{
    void *fdt;
    int32_t i;
    MachineState *ms = MACHINE(s);
    uint32_t tic_phandles[TIC_MAX_COUNT] = {0};

    /* Tachyum FDT */
    fdt = tachyum_fdt_create_document(&s->fdt_size, TACHYUM_TIMER_FREQ);

    /* Clock tree */
    tachyum_fdt_clocks_core_clock(fdt, TACHYUM_TIMER_FREQ);

    uint32_t socket_nr = tachyum_numa_socket_count(ms);
    assert(!(ms->smp.cpus % socket_nr));
    uint32_t cpus_per_socket = ms->smp.cpus / socket_nr;

    for (int socket = (socket_nr - 1); socket >= 0; socket--) {
        tachyum_numagr numagr = tachyum_to_numagroup(numa_enabled(ms), socket);

        tachyum_fdt_create_cpu_cluster(fdt, numagr);
        for (int32_t cpu_in_sock = cpus_per_socket - 1; cpu_in_sock >= 0; cpu_in_sock--) {
            uint32_t cpu_id = cpu_in_sock + socket * cpus_per_socket;
            tachyum_fdt_create_cpu(fdt, cpu_id, cpu_in_sock, TACHYUM_TIMER_FREQ, numagr);
            tachyum_fdt_cpu_icache(fdt, cpu_id, 128*1024, (128*1024)/128/2, 128);
            tachyum_fdt_cpu_dcache(fdt, cpu_id, 64*1024, (64*1024)/128/2, 128);
            // tachyum_fdt_cpu_itlb_cache(fdt, cpu_id, 4*1024, (4*1024)/64/4);
            tachyum_fdt_create_level2_cache(fdt, cpu_id, cpu_id, 2*1024*1024, (2*1024*1024)/128/2, 128);
            tachyum_fdt_cpu_next_cache(fdt, cpu_id, cpu_id);
        }

        /* One TIC per socket */
        uint32_t tic_id = socket;
        uint32_t tics_per_socket = cpus_per_socket;
        tic_phandles[tic_id] = tachyum_fdt_create_tic(fdt, tic_id,
            MEM_BASE_I(s, VIRT_TIC, socket), MEM_FRAG(s, VIRT_TIC),
            tic_id * tics_per_socket, tics_per_socket, numagr);

        /* One IPI per socket */
        uint32_t ipi_id = socket;
        uint32_t ipis_per_socket = cpus_per_socket;
        tachyum_fdt_create_ipi(fdt, ipi_id, ipi_id * ipis_per_socket, ipis_per_socket, numagr);

        /* Memory*/
        tachyum_fdt_create_memory(fdt, MEM_BASE_I(s, VIRT_DRAM, socket),  MEM_FRAG(s, VIRT_DRAM), numagr);
    }

    /* Temporary reserved DRAM range 0-2M for SMM firmware */
    tachyum_fdt_create_reserved_memory(fdt, MEM_BASE_I(s, VIRT_DRAM, 0), 0x200000, 0);

    /* NUMA map */
    if (numa_enabled(ms))
        tachyum_fdt_distance_matrix(fdt, socket_nr, ms->numa_state);

    /* Firmware FLASH */
    tachyum_fdt_create_flash(fdt, MEM_BASE(s, VIRT_FLASH), MEM_SIZE(s, VIRT_FLASH));

    /* Virtio */
    for (i = 0; i < VIRTIO_COUNT; i++) {
        tachyum_fdt_create_virtio(fdt, MEM_BASE_I(s, VIRT_VIRTIO, i), MEM_FRAG(s, VIRT_VIRTIO),
            tic_phandles[IRQ_TIC(s, VIRT_VIRTIO)], IRQ_NUM(s, VIRT_VIRTIO) + i);
    }

    /* Timer */
    tachyum_fdt_create_timer(fdt);

    if (prodigy_virt_is_rtc_enabled(s)) {
        tachyum_fdt_create_rtc(fdt,
                MEM_BASE(s, VIRT_RTC), MEM_SIZE(s, VIRT_RTC),
                tic_phandles[IRQ_TIC(s, VIRT_RTC)], IRQ_NUM(s, VIRT_RTC));
    }

    if (prodigy_virt_is_spi_enabled(s)) {
        tachyum_fdt_spi(fdt,
            MEM_BASE(s, VIRT_SPI), MEM_SIZE(s, VIRT_SPI),
            tic_phandles[IRQ_TIC(s, VIRT_SPI)], IRQ_NUM(s, VIRT_SPI));
        tachyum_fdt_sdcard_on_spi(fdt, MEM_BASE(s, VIRT_SPI));
    }

    if (prodigy_virt_is_i2c_enabled(s)) {
        tachyum_fdt_i2c(fdt,
            MEM_BASE(s, VIRT_I2C), MEM_SIZE(s, VIRT_I2C),
            tic_phandles[IRQ_TIC(s, VIRT_I2C)], IRQ_NUM(s, VIRT_I2C));
    }

    if (prodigy_virt_is_wdt_enabled(s)) {
        tachyum_fdt_watchdog(fdt, MEM_BASE(s, VIRT_WDT), MEM_SIZE(s, VIRT_WDT));
    }

    if (prodigy_virt_is_mcc_enabled(s)) {
        tachyum_fdt_mcc(fdt, MEM_BASE(s, VIRT_MCC), MEM_SIZE(s, VIRT_MCC));
    }

    if (prodigy_virt_is_thermal_enabled(s)) {
        tachyum_fdt_thermal(fdt, MEM_BASE(s, VIRT_THERMAL), MEM_SIZE(s, VIRT_THERMAL));
    }

    /* Create leading TILE_UARTs if 'tileuart=on' is set, followed by 8250 */
    for (i = s->uarts_count - 1; i >= 0; i--) {
        if (prodigy_virt_is_tile_uart_enabled(s) && (i < TILE_UART_MAX_COUNT)) {
            tachyum_fdt_create_tileuart(fdt, i, i == 0);
        } else {
            /* 'i == 0' means that UART0 is selected as boot UART */
            if(prodigy_virt_is_cdn_uart_enabled(s)) {
                tachyum_fdt_create_cdn_uart(fdt,
                    MEM_BASE_I(s, CDN_UART, i), MEM_FRAG(s, CDN_UART),
                    tic_phandles[IRQ_TIC(s, CDN_UART)], IRQ_NUM(s, CDN_UART) + i, i == 0);
            } else {
                tachyum_fdt_create_uart(fdt,
                    MEM_BASE_I(s, VIRT_UART, i), MEM_FRAG(s, VIRT_UART),
                    tic_phandles[IRQ_TIC(s, VIRT_UART)], IRQ_NUM(s, VIRT_UART) + i, i == 0);
            }
        }
    }

    /* PCIe */
    tachyum_fdt_create_pcie(fdt, MEM_BASE(s, VIRT_PCIE_ECAM), MEM_SIZE(s, VIRT_PCIE_ECAM),
                               MEM_BASE(s, VIRT_PCIE_PIO), MEM_SIZE(s, VIRT_PCIE_PIO),
                               MEM_BASE(s, VIRT_PCIE_MMIO), MEM_SIZE(s, VIRT_PCIE_MMIO),
                               tic_phandles[IRQ_TIC(s, VIRT_PCIE)], IRQ_NUM(s, VIRT_PCIE),
                               GPEX_NUM_IRQS);

    /* Kernel bootargs */
    tachyum_fdt_set_bootargs(fdt, ms->kernel_cmdline);

    /* Initrd location */
    if(s->initrd_loaded) {
        tachyum_fdt_set_initrd_range(fdt, s->initrd_start, s->initrd_start + s->initrd_size);
    }

    s->fdt = fdt;
    /* Publish the FDT on the MachineState so -machine dumpdtb / QMP dumpdtb work. */
    ms->fdt = fdt;
}

static void init_boot_rom(ProdigyMachineState *pms, AddressSpace *as)
{
    hwaddr entry_address, fdt_address = 0;
    hwaddr base = MEM_BASE(pms, VIRT_MROM);

    assert(base == DEFAULT_RSTVEC);

    /* select entry address */
    if(pms->firmware_loaded) {
        entry_address = pms->firmware_start;
    } else {
        entry_address = pms->kernel_start;
        if (prodigy_virt_is_nodtb_disabled(pms))
            fdt_address = pms->fdt_start;
    }

    /* ROM code */
    uint32_t rom_blob[] = {
    /* 0x00*/ TACHYUM_CTOR_INSN_LI(24,0),                       // r24 <- 0
    /* 0x04*/ TACHYUM_CTOR_INSN_LD8PC(25, false, base+4, 0x14), // r25 <- [pc + 0x14]
    /* 0x08*/ TACHYUM_CTOR_INSN_LD8PC(8,  false, base+8, 0x8),  // r8  <- [pc + 0x8]
    /* 0x0C*/ TACHYUM_CTOR_INSN_JMPR(8),                        // jmpr r8
    /* 0x10*/ entry_address,                                    // 64 bit entry address
    /* 0x14*/ entry_address >> 32,                              //
    /* 0x18*/ fdt_address,                                      // 64 bit fdt address
    /* 0x1C*/ fdt_address >> 32                                 //
    };

    /* fix rom_blob endian: must be in little endian byte order */
    for (int i = 0; i < sizeof(rom_blob) >> 2; i++) {
        rom_blob[i] = cpu_to_le32(rom_blob[i]);
    }

    rom_add_blob_fixed_as("mrom.reset", rom_blob, sizeof(rom_blob), base, as);
}


static void load_fdt(ProdigyMachineState *s, AddressSpace *as)
{
    CPUState *cs;

    /* create device tree (only if kernel loaded) */
    create_fdt(s);

    if (s->initrd_loaded) {
        s->fdt_start = ADDR_ALIGN(s->initrd_start + s->initrd_size, s->loader_align);
    } else if (s->kernel_loaded) {
        s->fdt_start = ADDR_ALIGN(s->kernel_start + s->kernel_size, s->loader_align);
    } else {
        //s->fdt_start = MEM_BASE(s, VIRT_DRAM);
        s->fdt_start = 0x1000;
    }

    /* load FDT blob to aligned address */
    rom_add_blob_fixed_as("mrom.fdt", s->fdt, fdt_totalsize(s->fdt),
                            s->fdt_start, as);

    /*
     * Re-randomize the /chosen/rng-seed on every reset so a guest reboot
     * doesn't reuse the same RNG seed. Operates on the ROM copy that gets
     * re-loaded into guest memory on reset.
     */
    qemu_register_reset_nosnapshotload(qemu_fdt_randomize_seeds,
        rom_ptr_for_as(as, s->fdt_start, fdt_totalsize(s->fdt)));

    for (cs = first_cpu; cs; cs = CPU_NEXT(cs)) {
        TACHYUMCPU *cpu = TACHYUM_CPU(cs);
        cpu->env.fdt_start = s->fdt_start;
    }
}

static void load_kernel(ProdigyMachineState *pms, AddressSpace *as)
{
    int size;
    uint64_t entry, start, end, offset;
    CPUState *cs;
    MachineState *ms = MACHINE(pms);

    if (ms->kernel_filename == NULL) {
        pms->kernel_loaded = false;
        return;
    }

    // Try to load kernel image as ELF file
    size = load_elf_as(ms->kernel_filename, NULL, NULL, NULL, &entry,
                       &start, &end, NULL, 0, EM_TACHYUM, 1, 0, as);

    if(size > 0) {
        pms->kernel_start = entry;
        pms->kernel_size = (end - entry) + 1;
        pms->initrd_start = ADDR_ALIGN(end + 1, pms->loader_align);

    } else {
        gsize len;
        uint8_t *buffer;

        /* Load kernel image as raw file otherwise */
        if (!g_file_get_contents(ms->kernel_filename, (char **)&buffer, &len, NULL)) {
            error_report("qemu: could not load kernel '%s'", ms->kernel_filename);
            exit(1);
        }

        /* Check kernel image size */
        if (len < sizeof(TachyumKernelImageHeader)) {
            error_report("qemu: Invalid size of image '%s'", ms->kernel_filename);
            exit(1);
        }

        /* Check the Tachyum magic header value */
        if (((TachyumKernelImageHeader*) buffer)->magic != TACHYUM_KERNEL_IMAGE_MAGIC) {
            error_report("qemu: Invalid magic number of image '%s'", ms->kernel_filename);
            exit(1);
        }

        /* Get real image size from header */
        size = ((TachyumKernelImageHeader*) buffer)->image_size;
        offset = ((TachyumKernelImageHeader*) buffer)->text_offset;

        /* Temporary fix, if header is broken */
        if(size <= len) {
            size = len + 0x10000;
        }

        pms->kernel_start = pms->memmap[VIRT_DRAM].base + offset;
        pms->kernel_size = size;
        pms->initrd_start = ADDR_ALIGN(pms->kernel_start + pms->kernel_size, pms->loader_align);

        rom_add_blob_fixed_as(ms->kernel_filename, buffer, len,
                              pms->kernel_start, as);

        g_free(buffer);
    }

    // Set kernel loaded flag
    pms->kernel_loaded = true;

    for (cs = first_cpu; cs; cs = CPU_NEXT(cs)) {
        TACHYUMCPU *cpu = TACHYUM_CPU(cs);
        cpu->env.loader_start = pms->kernel_start;
    }

    // Allow to disable 'fw-cfg' device, which triggers an assertion when kernel size exceeds 4G
    if (prodigy_virt_is_nofwcfg_enabled(pms)) {
        // Add kernel info into fw-cfg device
        fw_cfg_add_i64(pms->fw_cfg, FW_CFG_KERNEL_ADDR, pms->kernel_start);
        load_image_to_fw_cfg(pms->fw_cfg, FW_CFG_KERNEL_SIZE, FW_CFG_KERNEL_DATA,
                            ms->kernel_filename, false);
        if (ms->kernel_cmdline) {
            fw_cfg_add_string(pms->fw_cfg, FW_CFG_CMDLINE_DATA, ms->kernel_cmdline);
            fw_cfg_add_i32(pms->fw_cfg, FW_CFG_CMDLINE_SIZE,
                        strlen(ms->kernel_cmdline) + 1);
        }
    }
}

static void load_initrd(ProdigyMachineState *pms, AddressSpace *as)
{
    int size;
    MachineState *ms = MACHINE(pms);
    uint64_t ram_end = MEM_BASE(pms, VIRT_DRAM) + ms->ram_size;

    if(!pms->kernel_loaded) {
        // skip if kernel not loaded
        return;
    }

    if (ms->initrd_filename == NULL) {
        pms->initrd_loaded = false;
        return;
    }

    size = load_image_targphys_as(ms->initrd_filename,
                                  pms->initrd_start,
                                  ram_end - pms->initrd_start, as, NULL);
    if (size < 0) {
        error_report("could not load initrd '%s'", ms->initrd_filename);
        exit(1);
    }
    if (pms->initrd_start + size > ram_end) {
        error_report("could not load initrd '%s': "
                     "too big to fit into RAM after the kernel",
                     ms->initrd_filename);
        exit(1);
    }

    pms->initrd_size = size;
    pms->initrd_loaded = true;

    // Add initrd info into fw-cfg device
    if (prodigy_virt_is_nofwcfg_enabled(pms)) {
        fw_cfg_add_i64(pms->fw_cfg, FW_CFG_INITRD_ADDR, pms->initrd_start);
        load_image_to_fw_cfg(pms->fw_cfg, FW_CFG_INITRD_SIZE, FW_CFG_INITRD_DATA,
                            ms->initrd_filename, false);
    }
}

#define VIRT_FLASH_SECTOR_SIZE (256 * KiB)

static inline void firmware_flash_create(ProdigyMachineState *pms,
                                         const char *name,
                                         const char *alias_prop_name)
{
    /*
     * Create a single flash device.  We use the same parameters as
     * the flash devices on the Versatile Express board.
     */
    DeviceState *dev = qdev_new(TYPE_PFLASH_CFI01);

    qdev_prop_set_uint64(dev, "sector-length", VIRT_FLASH_SECTOR_SIZE);
    qdev_prop_set_uint8(dev, "width", 4);
    qdev_prop_set_uint8(dev, "device-width", 2);
    qdev_prop_set_bit(dev, "big-endian", false);
    qdev_prop_set_uint16(dev, "id0", 0x89);
    qdev_prop_set_uint16(dev, "id1", 0x18);
    qdev_prop_set_uint16(dev, "id2", 0x00);
    qdev_prop_set_uint16(dev, "id3", 0x00);
    qdev_prop_set_string(dev, "name", name);

    object_property_add_child(OBJECT(pms), name, OBJECT(dev));
    object_property_add_alias(OBJECT(pms), alias_prop_name,
                              OBJECT(dev), "drive");

    pms->flash = PFLASH_CFI01(dev);
}

static inline void firmware_flash_map(ProdigyMachineState *pms,
                                      MemoryRegion *mr)
{
    DeviceState *dev = DEVICE(pms->flash);
    hwaddr flash_base = pms->memmap[VIRT_FLASH].base;
    hwaddr flash_size = pms->memmap[VIRT_FLASH].size;

    assert(QEMU_IS_ALIGNED(flash_size, VIRT_FLASH_SECTOR_SIZE));
    assert(flash_size / VIRT_FLASH_SECTOR_SIZE <= UINT32_MAX);

    qdev_prop_set_uint32(dev, "num-blocks", flash_size/VIRT_FLASH_SECTOR_SIZE);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    memory_region_add_subregion(mr, flash_base,
                                sysbus_mmio_get_region(SYS_BUS_DEVICE(dev), 0));

    pms->firmware_start = flash_base;
}

static void load_firmware(ProdigyMachineState *pms, MemoryRegion *sys_mem)
{
#ifdef RW_BOOT_FLASH
    char *fname;
    int size;
    char *bios_name = MACHINE(pms)->firmware;

    if (bios_name) {
        fname = qemu_find_file(QEMU_FILE_TYPE_BIOS, bios_name);
        if (!fname) {
            error_report("Could not find firmware image '%s'", bios_name);
            exit(1);
        }

        size = load_image_targphys(fname, MEM_BASE(pms, VIRT_FLASH),
                                MEM_SIZE(pms, VIRT_FLASH), NULL);
        if (size < 0) {
            error_report("could not load firmware '%s'", fname);
            exit(1);
        }

        pms->firmware_start = MEM_BASE(pms, VIRT_FLASH);
        pms->firmware_loaded = true;
    }
#else
    BlockBackend *pflash_blk0;

    /* Map legacy -drive if=pflash to machine properties */
    pflash_cfi01_legacy_drive(pms->flash, drive_get(IF_PFLASH, 0, 0));

    firmware_flash_map(pms, sys_mem);

    pflash_blk0 = pflash_cfi01_get_blk(pms->flash);

    if (bios_name) {
        char *fname;
        int image_size;
        MemoryRegion *fw_mem;

        if (pflash_blk0) {
            error_report("The contents of the firmware flash device may be "
                         "specified with -bios or with -drive if=pflash... "
                         "but you cannot use both options at once");
            exit(1);
        }

        fname = qemu_find_file(QEMU_FILE_TYPE_BIOS, bios_name);
        if (!fname) {
            error_report("Could not find firmware image '%s'", bios_name);
            exit(1);
        }
        fw_mem = sysbus_mmio_get_region(SYS_BUS_DEVICE(pms->flash), 0);
        image_size = load_image_mr(fname, fw_mem);
        g_free(fname);
        if (image_size < 0) {
            error_report("Could not load firmware image '%s'", bios_name);
            exit(1);
        }
    }

    if (pflash_blk0 || bios_name) {
        pms->firmware_loaded = true;
    }
#endif
}

static inline void cdn_uart_init(MemoryRegion *sys_mem, hwaddr base_addr, qemu_irq irq)
{
    DeviceState *dev;
    SysBusDevice *busdev;

    dev = qdev_new(TYPE_CADENCE_UART);
    busdev = SYS_BUS_DEVICE(dev);
    qdev_prop_set_chr(dev, "chardev", serial_hd(0));
    //qdev_connect_clock_in(dev, "refclk", qdev_get_clock_out(slcr, "uart0_ref_clk"));
    sysbus_realize_and_unref(busdev, &error_fatal);
    sysbus_mmio_map(busdev, 0, base_addr);
    sysbus_connect_irq(busdev, 0, irq);
}

static inline DeviceState *spi_periph_init(MemoryRegion *sys_mem,
    hwaddr spi_base, hwaddr spi_size, qemu_irq irq)
{
    DeviceState *mspi_dev = qdev_new("xlnx.xps-spi");

    qdev_prop_set_enum(mspi_dev, "endianness", ENDIAN_MODE_LITTLE);
    qdev_prop_set_uint8(mspi_dev, "num-ss-bits", NUM_SPI_FLASHES);
    SysBusDevice *busdev = SYS_BUS_DEVICE(mspi_dev);
    sysbus_realize_and_unref(busdev, &error_fatal);
    sysbus_mmio_map(busdev, 0, spi_base);
    sysbus_connect_irq(busdev, 0, irq);
    return mspi_dev;
}

static inline void sdcard_on_spi_init(DeviceState *mspi_dev)
{
    BlockBackend *blk;
    DriveInfo *dinfo;

    /* Connect an SD card to SPI2 */
    SSIBus *spi = (SSIBus *)qdev_get_child_bus(mspi_dev, "spi");
    DeviceState *sd_dev = ssi_create_peripheral(spi, "ssi-sd");
    dinfo = drive_get(IF_SD, 0, 0);
    blk = dinfo ? blk_by_legacy_dinfo(dinfo) : NULL;
    DeviceState *card_dev = qdev_new(TYPE_SD_CARD_SPI);
    qdev_prop_set_drive_err(card_dev, "drive", blk, &error_fatal);
    qemu_irq sd_cs = qdev_get_gpio_in_named(sd_dev, SSI_GPIO_CS, 0);
    sysbus_connect_irq(SYS_BUS_DEVICE(mspi_dev), 1, sd_cs);
    qdev_realize_and_unref(card_dev,
                           qdev_get_child_bus(sd_dev, "sd-bus"),
                           &error_fatal);
}

static inline void spd_on_i2c_init(MachineState *ms, DeviceState *i2c_dev)
{
    I2CBus *i2c_bus = (I2CBus *)qdev_get_child_bus(i2c_dev, "i2c");
    uint8_t *spd_data = spd_data_generate(ms->ram_size < 128 * MiB ? DDR : DDR2,
                                 ms->ram_size);
    /* NOTE: spd is 256B buffer */
    spd_data[20] = 4; /* SO-DIMM module */
    smbus_eeprom_init_one(i2c_bus, 0x50, spd_data);
}

static inline DeviceState *i2c_periph_init(MemoryRegion *sys_mem,
    hwaddr base, hwaddr size, qemu_irq irq)
{
    DeviceState *i2c_dev = qdev_new("allwinner.i2c");
    SysBusDevice *busdev = SYS_BUS_DEVICE(i2c_dev);

    sysbus_realize_and_unref(busdev, &error_fatal);
    sysbus_mmio_map(busdev, 0, base);
    sysbus_connect_irq(busdev, 0, irq);
    return i2c_dev;
}

static inline DeviceState *gpex_pcie_init(MemoryRegion *sys_mem,
                                          hwaddr ecam_base, hwaddr ecam_size,
                                          hwaddr mmio_base, hwaddr mmio_size,
                                          hwaddr pio_base, int first_irq,
                                          DeviceState *tic, bool link_up)
{
    DeviceState *dev;
    MemoryRegion *ecam_alias, *ecam_reg;
    MemoryRegion *mmio_alias, *mmio_reg;
    qemu_irq irq;
    int i;

    dev = qdev_new(TYPE_GPEX_HOST);

    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);

    /* Map only the first ecam_size bytes of ECAM space */
    ecam_alias = g_new0(MemoryRegion, 1);
    ecam_reg = sysbus_mmio_get_region(SYS_BUS_DEVICE(dev), 0);
    memory_region_init_alias(ecam_alias, OBJECT(dev), "pcie-ecam",
                             ecam_reg, 0, ecam_size);
    memory_region_add_subregion(get_system_memory(), ecam_base, ecam_alias);

    /* Map the MMIO window into system address space so as to expose
     * the section of PCI MMIO space which starts at the same base address
     * (ie 1:1 mapping for that part of PCI MMIO space visible through
     * the window).
     */
    mmio_alias = g_new0(MemoryRegion, 1);
    mmio_reg = sysbus_mmio_get_region(SYS_BUS_DEVICE(dev), 1);
    memory_region_init_alias(mmio_alias, OBJECT(dev), "pcie-mmio",
                             mmio_reg, (uint32_t)mmio_base, mmio_size);
    memory_region_add_subregion(get_system_memory(), mmio_base, mmio_alias);

    /* Map IO port space */
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 2, pio_base);

    for (i = 0; i < GPEX_NUM_IRQS; i++) {
        irq = qdev_get_gpio_in(tic, first_irq + i);

        sysbus_connect_irq(SYS_BUS_DEVICE(dev), i, irq);
        gpex_set_irq_num(GPEX_HOST(dev), i, first_irq + i);
    }

    GPEX_HOST(dev)->gpex_cfg.bus = PCI_HOST_BRIDGE(GPEX_HOST(dev))->bus;

    return dev;
}

static void tachyum_set_memmap(ProdigyMachineState *pms, MachineState *ms)
{
    pms->memmap = virt_memmap;
    pms->memmap[VIRT_DRAM].size = ms->ram_size;
    pms->memmap[VIRT_DRAM].frag = ms->ram_size / tachyum_numa_socket_count(ms);
}

static void tachyum_set_irqmap(ProdigyMachineState *pms, MachineState *ms)
{
    pms->irqmap = prodigy_irqmap;
    if (tachyum_numa_socket_count(ms) > 1) {
        pms->irqmap[VIRT_UART].tic = 1;
    }
}

static void tachyum_powerdown_req(Notifier *n, void *opaque)
{
    CPUState *cpu_obj;
    cpu_obj = qemu_get_cpu(0);
    assert(cpu_obj);

    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    cpu_obj->exception_index = V_INIT;
    cpu_interrupt(cpu_obj, CPU_INTERRUPT_EXITTB);

    if (!is_locked) bql_unlock();
}

static Notifier tachyum_system_powerdown_notifier = {
    .notify = tachyum_powerdown_req,
};

static void prodigy_virt_board_init(MachineState *ms)
{
    int i;
    ProdigyMachineState *s = PRODIGY_VIRT_MACHINE(ms);
    MemoryRegion *system_memory = get_system_memory();
    MemoryRegion *main_mem = g_new(MemoryRegion, 1);
    MemoryRegion *mask_rom = g_new(MemoryRegion, 1);

    s->smp_cpus = ms->smp.cpus;

    qemu_register_powerdown_notifier(&tachyum_system_powerdown_notifier);

    /* Initialize SOC */
    object_initialize_child(OBJECT(ms), "soc", &s->soc, TYPE_TACHYUM_HART_ARRAY);
    object_property_set_str(OBJECT(&s->soc), "cpu-type", ms->cpu_type, &error_abort);
    object_property_set_int(OBJECT(&s->soc), "num-harts", s->smp_cpus, &error_abort);
    sysbus_realize(SYS_BUS_DEVICE(&s->soc), &error_abort);

    tachyum_set_irqmap(s, ms);
    tachyum_set_memmap(s, ms);

    /* register system main memory (actual RAM) */
    memory_region_init_ram(main_mem, NULL, "prodigy_virt_board.ram",
                           ms->ram_size, &error_fatal);
    memory_region_add_subregion(system_memory, s->memmap[VIRT_DRAM].base,
                                main_mem);

    /* boot rom */
    memory_region_init_rom(mask_rom, NULL, "prodigy_virt_board.mrom",
                           s->memmap[VIRT_MROM].size, &error_fatal);
    memory_region_add_subregion(system_memory, s->memmap[VIRT_MROM].base,
                                mask_rom);

#ifdef RW_BOOT_FLASH
    MemoryRegion *flash_mem = g_new(MemoryRegion, 1);

    /* RW Flash Memory */
    memory_region_init_ram(flash_mem, NULL, "prodigy_virt_board.flash",
                           MEM_SIZE(s, VIRT_FLASH), &error_fatal);
    memory_region_add_subregion(system_memory, MEM_BASE(s, VIRT_FLASH),
                                flash_mem);
#endif

    /* Create Interrupt controller devices, 100 interrupts max */
    uint32_t socket_nr = tachyum_numa_socket_count(ms);
    uint32_t cpus_per_socket = s->smp_cpus / socket_nr;
    for (int socket = (socket_nr - 1); socket >= 0; socket--) {
        s->tic[socket] = tachyum_tic_create(socket, s->memmap[VIRT_TIC].base + TACHYUM_TIC_MMIO_SIZE * socket,
                                    TACHYUM_TIC_MMIO_SIZE, cpus_per_socket, cpus_per_socket * socket, 100);
        s->ipi[socket] = tachyum_ipi_create(socket, socket_nr, cpus_per_socket,
                                    cpus_per_socket * socket);
    }

    tachyum_timer_create(s->smp_cpus);
    tachyum_pmu_create(s->smp_cpus);

    if (prodigy_virt_is_mcrgen_enabled(s)) {
        tachyum_mcrgen_create(s->smp_cpus);
    }

    for (i = 0; i < VIRTIO_COUNT; i++) {
        sysbus_create_simple("virtio-mmio", MEM_BASE_I(s, VIRT_VIRTIO, i),
            qdev_get_gpio_in(DEVICE(s->tic[IRQ_TIC(s, VIRT_VIRTIO)]), IRQ_NUM(s, VIRT_VIRTIO) + i));
    }

    gpex_pcie_init(system_memory,
        MEM_BASE(s, VIRT_PCIE_ECAM), MEM_SIZE(s, VIRT_PCIE_ECAM),
        MEM_BASE(s, VIRT_PCIE_MMIO), MEM_SIZE(s, VIRT_PCIE_MMIO),
        MEM_BASE(s, VIRT_PCIE_PIO), IRQ_NUM(s, VIRT_PCIE),
        DEVICE(s->tic[IRQ_TIC(s, VIRT_PCIE)]), true);

    DeviceState * spi_periph = spi_periph_init(system_memory,
        MEM_BASE(s, VIRT_SPI),
        MEM_SIZE(s, VIRT_SPI),
        qdev_get_gpio_in(DEVICE(s->tic[IRQ_TIC(s, VIRT_SPI)]), IRQ_NUM(s, VIRT_SPI)));

    if (prodigy_virt_is_spi_enabled(s)) {
        sdcard_on_spi_init(spi_periph);
    }

    if (prodigy_virt_is_i2c_enabled(s)) {
        DeviceState * i2c_periph = i2c_periph_init(system_memory,
            MEM_BASE(s, VIRT_I2C),
            MEM_SIZE(s, VIRT_I2C),
            qdev_get_gpio_in(DEVICE(s->tic[IRQ_TIC(s, VIRT_I2C)]), IRQ_NUM(s, VIRT_I2C)));

        spd_on_i2c_init(ms, i2c_periph);
    }

    if (prodigy_virt_is_wdt_enabled(s)) {
        tachyum_wdt_create(MEM_BASE(s, VIRT_WDT), MEM_SIZE(s, VIRT_WDT), s->smp_cpus);
    }

    if (prodigy_virt_is_mcc_enabled(s)) {
        tachyum_mcc_create(MEM_BASE(s, VIRT_MCC), MEM_SIZE(s, VIRT_MCC), s->smp_cpus);
    }

    if (prodigy_virt_is_thermal_enabled(s)) {
        tachyum_thermal_create(MEM_BASE(s, VIRT_THERMAL), MEM_SIZE(s, VIRT_THERMAL), s->smp_cpus);
    }

    if (prodigy_virt_is_rtc_enabled(s)) {
        sysbus_create_simple("goldfish_rtc", MEM_BASE(s, VIRT_RTC),
            qdev_get_gpio_in(DEVICE(s->tic[IRQ_TIC(s, VIRT_RTC)]),
            IRQ_NUM(s, VIRT_RTC)));
    }

    /* Use serial char backend */
    Chardev *serial;

    /* Create leading TILE_UARTs if 'tileuart=on' is set, followed by 8250 */
    for (s->uarts_count = 0; s->uarts_count < UART_MAX_COUNT; s->uarts_count++) {
        if ((serial = serial_hd(s->uarts_count)) == NULL)
            break;
        if (prodigy_virt_is_tile_uart_enabled(s) && (s->uarts_count < TILE_UART_MAX_COUNT)) {
            tachyum_tile_uart_create(serial_hd(s->uarts_count), s->uarts_count, s->smp_cpus);
        } else {
            if(prodigy_virt_is_cdn_uart_enabled(s)) {
                cdn_uart_init(system_memory,
                    MEM_BASE_I(s, CDN_UART, s->uarts_count),
                    qdev_get_gpio_in(DEVICE(s->tic[IRQ_TIC(s, CDN_UART)]),
                        IRQ_NUM(s, CDN_UART) + s->uarts_count));
            } else {
                serial_mm_init(system_memory,
                    MEM_BASE_I(s, VIRT_UART, s->uarts_count), 0,
                    qdev_get_gpio_in(DEVICE(s->tic[IRQ_TIC(s, VIRT_UART)]),
                    IRQ_NUM(s, VIRT_UART) + s->uarts_count), 399193, serial, DEVICE_LITTLE_ENDIAN);
            }
        }
    }

    /* register qemu fw-cfg device (cover ACPI, SMBIOS, RAMFB, ...) */
    if (prodigy_virt_is_nofwcfg_enabled(s))
        create_fw_cfg(s, &address_space_memory);

    /* load firmware if specified with -bios option */
    load_firmware(s, system_memory);

    /* load kernel image if specified with -kernel option */
    load_kernel(s, &address_space_memory);

    /* load initrd image if specified with -initrd option */
    load_initrd(s, &address_space_memory);

    /* load generated fdt image */
    if (prodigy_virt_is_nodtb_disabled(s))
        load_fdt(s, &address_space_memory);

    if (s->firmware_loaded) {
        // Add SMBIOS tables
        tachyum_smbios_build(s);

        // Add ACPI tables
        tachyum_acpi_build(s);
    }

    /* Initialize Boot-ROM */
    init_boot_rom(s, &address_space_memory);
}

static void prodigy_virt_machine_instance_init(Object *obj)
{
    ProdigyMachineState *pms = PRODIGY_VIRT_MACHINE(obj);

    pms->oem_id = g_strndup(ACPI_BUILD_APPNAME6, 6);
    pms->oem_table_id = g_strndup(ACPI_BUILD_APPNAME8, 8);

#ifndef RW_BOOT_FLASH
    firmware_flash_create(pms, "prodigy_virt_board.flash", "pflash");
#endif

    /* Current protection level (CPL) is by default HYP */
    pms->cpl = HYPV_LVL;
    pms->loader_align = 4096;
    object_property_add_str(obj, "cpl", virt_get_cpl,
                             virt_set_cpl);
    object_property_set_description(obj, "cpl",
                                    "Set SEC, HYP, or KERN to set Protection "
                                    "Level at startup");
    object_property_add_str(obj, "loader-align", virt_get_loader_align,
                             virt_set_loader_align);
    object_property_set_description(obj, "loader-align",
                                    "Required address alignement for memory blocks used by Qemu loader (external initrd, dtb, ...)");
}

static void prodigy_virt_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Tachyum Prodigy Virtual Machine";
    mc->init = prodigy_virt_board_init;
    mc->max_cpus = TACHYUM_CPU_MAX_NR;
    mc->default_cpu_type = VIRT_CPU;
    mc->pci_allow_0_address = true;
    mc->is_default = true;
    mc->possible_cpu_arch_ids = tachyum_numa_possible_cpu_arch_ids;
    mc->cpu_index_to_instance_props = tachyum_numa_cpu_index_to_instance_props;
    mc->get_default_cpu_node_id = tachyum_numa_get_default_cpu_node_id;
    mc->numa_mem_supported = true;

    object_class_property_add(oc, "mcrgen", "OnOff",
        prodigy_virt_get_mcrgen, prodigy_virt_set_mcrgen, NULL, NULL);
    object_class_property_add(oc, "nodtb", "OnOff",
        prodigy_virt_get_nodtb, prodigy_virt_set_nodtb, NULL, NULL);
    object_class_property_add(oc, "nofwcfg", "OnOff",
            prodigy_virt_get_nofwcfg, prodigy_virt_set_nofwcfg, NULL, NULL);
    object_class_property_add(oc, "isr-info", "OffOn",
        prodigy_virt_get_isr_info, prodigy_virt_set_isr_info, NULL, NULL);
    object_class_property_add(oc, "fpga-mode", "OffOn",
        prodigy_virt_get_fpga_mode, prodigy_virt_set_fpga_mode, NULL, NULL);
    object_class_property_add(oc, "precise-purge", "OffOn",
        prodigy_virt_get_precise_purge, prodigy_virt_set_precise_purge, NULL, NULL);
    object_class_property_add(oc, "cdn-uart", "OffOn",
        prodigy_virt_get_cdn_uart, prodigy_virt_set_cdn_uart, NULL, NULL);
    object_class_property_add(oc, "tileuart", "OffOn",
        prodigy_virt_get_tile_uart, prodigy_virt_set_tile_uart, NULL, NULL);
    object_class_property_set_description(oc, "tileuart",
        "Present the leading UARTs as Tachyum TILE_UARTs instead of 8250/Cadence");
    object_class_property_add(oc, "spi", "OnOff",
        prodigy_virt_get_spi, prodigy_virt_set_spi, NULL, NULL);
    object_class_property_add(oc, "i2c", "OnOff",
        prodigy_virt_get_i2c, prodigy_virt_set_i2c, NULL, NULL);
    object_class_property_add(oc, "wdt", "OnOff",
        prodigy_virt_get_wdt, prodigy_virt_set_wdt, NULL, NULL);
    object_class_property_add(oc, "rtc", "OnOff",
        prodigy_virt_get_rtc, prodigy_virt_set_rtc, NULL, NULL);
    object_class_property_add(oc, "mcc", "OnOff",
        prodigy_virt_get_mcc, prodigy_virt_set_mcc, NULL, NULL);
    object_class_property_add(oc, "thermal", "OnOff",
            prodigy_virt_get_thermal, prodigy_virt_set_thermal, NULL, NULL);

    machine_class_allow_dynamic_sysbus_dev(mc, TYPE_RAMFB_DEVICE);
}

static const TypeInfo prodigy_virt_machine_typeinfo = {
    .name       = MACHINE_TYPE_NAME("virt"),
    .parent     = TYPE_MACHINE,
    .class_init = prodigy_virt_machine_class_init,
    .instance_init = prodigy_virt_machine_instance_init,
    .instance_size = sizeof(ProdigyMachineState),
};

static void prodigy_virt_machine_init_register_types(void)
{
    type_register_static(&prodigy_virt_machine_typeinfo);
}

type_init(prodigy_virt_machine_init_register_types)
