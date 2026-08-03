/*
 * Tachyum VirtIO Board
 *
 * Copyright (c) 2017 SiFive, Inc.
 * Copyright (c) 2019 Tachyum, Inc.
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

#ifndef HW_TACHYUM_VIRT_H
#define HW_TACHYUM_VIRT_H

#include "target/tachyum/cpu.h"
#include "hw/boards.h"
#include "hw/sysbus.h"
#include "hw/block/flash.h"
#include "hw/acpi/acpi.h"
#include "hw/tachy/tachy_hart.h"

enum {
    VIRT_DEBUG,
    VIRT_FW_CFG,
    VIRT_TEST,
    VIRT_DRAM,
    VIRT_MROM,
    VIRT_TIMER,
    VIRT_UART,
    CDN_UART,
    VIRT_TIC,
    VIRT_VIRTIO,
    VIRT_IPI,
    VIRT_PCIE,
    VIRT_PCIE_MMIO,
    VIRT_PCIE_PIO,
    VIRT_PCIE_ECAM,
    VIRT_FLASH,
    VIRT_RTC,
    VIRT_SPI,
    VIRT_I2C,
    VIRT_WDT,
    VIRT_MCC,
    VIRT_THERMAL,
    VIRT_LOWMEMMAP_LAST
};

/* indices of IO regions located after RAM */
enum {
    VIRT_HIGH_IO = VIRT_LOWMEMMAP_LAST,
    VIRT_HIGH_PCIE_ECAM,
    VIRT_HIGH_PCIE_MMIO,
};

enum {
    VIRTIO_COUNT    = 8,
    TIC_MAX_COUNT   = 4,
    UART_MAX_COUNT  = 4,
    VIRTIO_NDEV     = 53	/* Arbitrary maximum number of interrupts */
};

enum {
    UART0_CLK_FREQ = 3686400
};

#define TACHYUM_KERNEL_IMAGE_MAGIC	 0x48434154 /* 'TACH' in reverse order (little endian) */

typedef struct {
	uint32_t code0;
	uint32_t code1;
	uint64_t text_offset;
	uint64_t image_size;
	uint64_t flags;
	uint64_t res2;
	uint64_t res3;
	uint64_t res4;
	uint32_t magic;
	uint32_t res5;
} TachyumKernelImageHeader;

typedef struct {
    uint16_t irqnum;
    uint8_t  tic;
} TachyumIRQMap;

typedef struct {
    hwaddr base;    /* Base address of region */
    hwaddr size;    /* Region size */
    hwaddr frag;    /* Fragment size per device */
} TachyumMemMapEntry;

struct ProdigyMachineState{
    /*< private >*/
    MachineState parent_obj;

    /*< public >*/
    TACHYUMHartArrayState soc;
    TachyumMemMapEntry *memmap;
    TachyumIRQMap *irqmap;
    PFlashCFI01 *flash;
    FWCfgState *fw_cfg;
    DeviceState *tic[TIC_MAX_COUNT];
    DeviceState *ipi[TIC_MAX_COUNT];
    uint8_t tics_per_socket;
    OnOffAuto mcrgen;
    enum TachyumPrivLvl cpl;
    OnOffAuto no_dtb;
    OnOffAuto isr_info;
    OnOffAuto fpga_mode;
    OnOffAuto precise_purge;
    OnOffAuto cdn_uart_periph_enabled;
    OnOffAuto tile_uart_enabled;
    OnOffAuto spi_periph_enabled;
    OnOffAuto i2c_periph_enabled;
    OnOffAuto wdt_periph_enabled;
    OnOffAuto rtc_periph_enabled;
    OnOffAuto mcc_periph_enabled;
    OnOffAuto thermal_periph_enabled;
    OnOffAuto no_fwcfg;
    uint8_t uarts_count;
    uint64_t loader_align;

    void *fdt;
    int smp_cpus;
    hwaddr firmware_start;
    hwaddr kernel_start;
    hwaddr initrd_start;
    hwaddr fdt_start;
    int kernel_size;
    int initrd_size;
    int fdt_size;
    /* Boot firmware has been loaded with -bios or -pflash. */
    bool firmware_loaded;
    /* Kernel image has been loaded with -kernel */
    bool kernel_loaded;
    /* Initialization ramdisk image has been loaded with -initrd */
    bool initrd_loaded;

    OnOffAuto acpi;
    char *oem_id;
    char *oem_table_id;
};

#define TYPE_PRODIGY_VIRT_MACHINE MACHINE_TYPE_NAME("virt")
typedef struct ProdigyMachineState ProdigyMachineState;
DECLARE_INSTANCE_CHECKER(ProdigyMachineState, PRODIGY_VIRT_MACHINE,
                         TYPE_PRODIGY_VIRT_MACHINE)

void virt_acpi_setup(ProdigyMachineState *vms);

#define VIRT_CPU TYPE_TACHYUM_CPU_FOR_VIRTIO_HART

#define ADDR_ALIGN(a, b) (((a) + ((b) - 1)) & ~((b) - 1))

#endif
