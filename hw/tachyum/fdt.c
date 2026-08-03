#include <stdint.h>
#include <libfdt.h>
#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "system/device_tree.h"
#include <libfdt.h>
#include "hw/tachy/tachy_fdt.h"
#include "qemu/error-report.h"
#include "qemu/guest-random.h"
#include "hw/pci/pci.h"
#include "hw/pci/pcie_host.h"

#define CELL32_HI(base_64) ((uint32_t)((base_64) >> 32))
#define CELL32_LO(base_64) ((uint32_t)(base_64))

void *tachyum_fdt_create_document(int *fdt_size, uint32_t clk_freq)
{
    void *fdt = create_device_tree(fdt_size);
    const char *compat[] = { "prodigy-virt-soc", "simple-bus" };

    if (!fdt) {
        error_report("create_device_tree() failed");
        exit(1);
    }

    qemu_fdt_setprop_string(fdt, "/", "model", "prodigy-virt,qemu");
    qemu_fdt_setprop_string(fdt, "/", "compatible", "prodigy-virt");
    qemu_fdt_setprop_cell(fdt, "/", "#size-cells", 0x2);
    qemu_fdt_setprop_cell(fdt, "/", "#address-cells", 0x2);

    qemu_fdt_add_subnode(fdt, "/cpus");
    qemu_fdt_setprop_cell(fdt, "/cpus", "timebase-frequency", clk_freq);
    qemu_fdt_setprop_cell(fdt, "/cpus", "#size-cells", 0x0);
    qemu_fdt_setprop_cell(fdt, "/cpus", "#address-cells", 0x1);

    qemu_fdt_add_subnode(fdt, "/cpus/cpu-map");

    qemu_fdt_add_subnode(fdt, "/chosen");

    /*
     * Provide an initial RNG seed to the guest via /chosen/rng-seed. The
     * seed is re-randomized on every machine reset by qemu_fdt_randomize_seeds
     * (registered in load_fdt()), so reboots don't reuse the same seed.
     */
    {
        uint8_t rng_seed[32];
        qemu_guest_getrandom_nofail(rng_seed, sizeof(rng_seed));
        qemu_fdt_setprop(fdt, "/chosen", "rng-seed", rng_seed, sizeof(rng_seed));
    }

    qemu_fdt_add_subnode(fdt, "/soc");
    qemu_fdt_setprop(fdt, "/soc", "ranges", NULL, 0);

    qemu_fdt_setprop_string_array(fdt, "/soc", "compatible", (char **)&compat, ARRAY_SIZE(compat));
    qemu_fdt_setprop_cell(fdt, "/soc", "#size-cells", 0x2);
    qemu_fdt_setprop_cell(fdt, "/soc", "#address-cells", 0x2);

    return fdt;
}

void tachyum_fdt_create_memory(void *fdt, uint64_t base, uint64_t size, tachyum_numagr numagr)
{
    char *nodename = g_strdup_printf("/memory@%" PRIx64, base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_string(fdt, nodename, "device_type", "memory");

    if (tachyum_numagr_is_enabled(numagr))
        qemu_fdt_setprop_cell(fdt, nodename, "numa-node-id", tachyum_numagr_to_sock(numagr));

    g_free(nodename);
}

void tachyum_fdt_create_reserved_memory(void *fdt, uint64_t base, uint64_t size, tachyum_numagr numagr)
{
    char *nodename;

    qemu_fdt_add_subnode(fdt, "/reserved-memory");
    qemu_fdt_setprop_cells(fdt, "/reserved-memory", "#size-cells", 0x2);
    qemu_fdt_setprop_cells(fdt, "/reserved-memory", "#address-cells", 0x2);
    qemu_fdt_setprop(fdt, "/reserved-memory", "ranges", NULL, 0);

    /* The unit address must match the first cell pair of "reg". */
    nodename = g_strdup_printf("/reserved-memory/firmware@%" PRIx64, base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    g_free(nodename);
}

void tachyum_fdt_create_cpu_cluster(void *fdt, tachyum_numagr numagr)
{
    char *cluster_name = g_strdup_printf("/cpus/cpu-map/cluster%d",  tachyum_numagr_to_sock(numagr));
    assert(cluster_name);
    qemu_fdt_add_subnode(fdt, cluster_name);
    g_free(cluster_name);
}

void tachyum_fdt_create_cpu(void *fdt, uint32_t cpu_id, uint32_t cpu_in_sock, uint64_t clk_freq, tachyum_numagr numagr)
{
    int sock_id = tachyum_numagr_to_sock(numagr);
    uint32_t cpu_interrupt_phandle, cpu_phandle;
    char *cpu_name, *core_name, *icontroller_name;

    cpu_interrupt_phandle = qemu_fdt_alloc_phandle(fdt);
    cpu_phandle = qemu_fdt_alloc_phandle(fdt);
    cpu_name = g_strdup_printf("/cpus/cpu@%d", cpu_id);
    assert(cpu_name);

    qemu_fdt_add_subnode(fdt, cpu_name);
    qemu_fdt_setprop_cell(fdt, cpu_name, "phandle", cpu_phandle);
    qemu_fdt_setprop_cell(fdt, cpu_name, "clock-frequency", clk_freq);
    /* TODO: rename 'tachyum,va57' ASAP */
    qemu_fdt_setprop_string(fdt, cpu_name, "mmu-type", "tachyum,va57");
    /* TODO: rename 'isa' ASAP */
    qemu_fdt_setprop_string(fdt, cpu_name, "tachyum,isa", "tachyum");
    qemu_fdt_setprop_string(fdt, cpu_name, "compatible", "tachyum");
    qemu_fdt_setprop_string(fdt, cpu_name, "status", "okay");
    qemu_fdt_setprop_cell(fdt, cpu_name, "reg", cpu_id);
    qemu_fdt_setprop_string(fdt, cpu_name, "device_type", "cpu");

    if (tachyum_numagr_is_enabled(numagr))
        qemu_fdt_setprop_cell(fdt, cpu_name, "numa-node-id", sock_id);

    /* CPU interrupt controller subnode */
    icontroller_name = g_strdup_printf("/cpus/cpu@%d/interrupt-controller", cpu_id);
    assert(icontroller_name);
    qemu_fdt_add_subnode(fdt, icontroller_name);
    qemu_fdt_setprop_cell(fdt, icontroller_name, "phandle", cpu_interrupt_phandle);
    qemu_fdt_setprop_string(fdt, icontroller_name, "compatible", "tachyum,cpu-intc");
    qemu_fdt_setprop(fdt, icontroller_name, "interrupt-controller", NULL, 0);
    qemu_fdt_setprop_cell(fdt, icontroller_name, "#interrupt-cells", 1);
    //qemu_fdt_setprop_cell(fdt, icontroller_name, "#address-cells", 2);

    /* Assign CPU to cluster */
    core_name = g_strdup_printf("/cpus/cpu-map/cluster%d/core%d", sock_id, cpu_in_sock);
    assert(core_name);
    qemu_fdt_add_subnode(fdt, core_name);
    qemu_fdt_setprop_cell(fdt, core_name, "cpu", cpu_phandle);

    g_free(cpu_name);
    g_free(core_name);
    g_free(icontroller_name);
}

static inline void tachyum_fdt_cpu_cache_prop_val(void *fdt, uint32_t cpu_id, const char *name, uint32_t val)
{
    char *cpu_name;
    cpu_name = g_strdup_printf("/cpus/cpu@%d", cpu_id);
    assert(cpu_name);
    qemu_fdt_setprop_cell(fdt, cpu_name, name, val);
    g_free(cpu_name);
}

static inline void tachyum_fdt_cpu_cache_prop(void *fdt, uint32_t cpu_id, const char *name)
{
    char *cpu_name;
    cpu_name = g_strdup_printf("/cpus/cpu@%d", cpu_id);
    assert(cpu_name);
    qemu_fdt_setprop(fdt, cpu_name, name, NULL, 0);
    g_free(cpu_name);
}

void tachyum_fdt_cpu_icache(void *fdt, uint32_t cpu_id, uint32_t size, uint32_t sets, uint32_t block_sz)
{
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "i-cache-size", size);
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "i-cache-sets", sets);
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "i-cache-block-size", block_sz);
}

void tachyum_fdt_cpu_dcache(void *fdt, uint32_t cpu_id, uint32_t size, uint32_t sets, uint32_t block_sz)
{
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "d-cache-size", size);
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "d-cache-sets", sets);
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "d-cache-block-size", block_sz);
}

void tachyum_fdt_cpu_itlb_cache(void *fdt, uint32_t cpu_id, uint32_t entries_nr, uint32_t sets_nr)
{
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "i-tlb-size", entries_nr);
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "i-tlb-sets", sets_nr);
}

void tachyum_fdt_cpu_dtlb_cache(void *fdt, uint32_t cpu_id, uint32_t entries_nr, uint32_t sets_nr)
{
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "d-tlb-size", entries_nr);
    tachyum_fdt_cpu_cache_prop_val(fdt, cpu_id, "d-tlb-sets", sets_nr);
    tachyum_fdt_cpu_cache_prop(fdt, cpu_id, "tlb-split");
}

void tachyum_fdt_cpu_next_cache(void *fdt, uint32_t cpu_id, uint32_t cache_id)
{
    char *cpu_name, *cache_name;
    cpu_name = g_strdup_printf("/cpus/cpu@%d", cpu_id);
    assert(cpu_name);
    cache_name = g_strdup_printf("/cpus/cpu@%d/l2-cache-%d", cpu_id, cache_id);
    assert(cache_name);
    qemu_fdt_setprop_phandle(fdt, cpu_name, "next-level-cache", cache_name);
    g_free(cache_name);
    g_free(cpu_name);
}

void tachyum_fdt_create_level2_cache(void *fdt, uint32_t cpu_id, uint32_t cache_id, uint32_t size, uint32_t sets_nr, uint32_t block_sz)
{
    uint32_t phandle;
    char *nodename = g_strdup_printf("/cpus/cpu@%d/l2-cache-%d", cpu_id, cache_id);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "cache");
    qemu_fdt_setprop(fdt, nodename, "cache-unified", NULL, 0);
    qemu_fdt_setprop_cell(fdt, nodename, "cache-size", size);
    qemu_fdt_setprop_cell(fdt, nodename, "cache-sets", sets_nr);
    qemu_fdt_setprop_cell(fdt, nodename, "cache-block-size", block_sz);
    qemu_fdt_setprop_cell(fdt, nodename, "cache-level", 2);
    phandle = qemu_fdt_alloc_phandle(fdt);
    qemu_fdt_setprop_cell(fdt, nodename, "phandle", phandle);
    g_free(nodename);
}

void tachyum_fdt_create_flash(void *fdt, uint64_t base, uint64_t size)
{
    char *nodename = g_strdup_printf("/flash@%" PRIx64, base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "cfi-flash");
    qemu_fdt_setprop_sized_cells(fdt, nodename, "reg", 2, base + size, 2, size);
    qemu_fdt_setprop_cell(fdt, nodename, "bank-width", 4);
    g_free(nodename);
}

/*
 * The timer is driven entirely through CSRs - it has no MMIO window (there is
 * no VIRT_TIMER entry in the machine memmap) and the Linux driver never looks
 * at "reg". So it gets no unit address and no "reg", and it lives at the root
 * rather than under /soc: /soc is a simple-bus, whose children are required to
 * carry a "reg" matching their unit address.
 */
void tachyum_fdt_create_timer(void *fdt)
{
    qemu_fdt_add_subnode(fdt, "/timer");
    qemu_fdt_setprop_string(fdt, "/timer", "status", "okay");
    qemu_fdt_setprop_string(fdt, "/timer", "compatible", "tachyum,timer");
}

void tachyum_fdt_create_uart(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq, bool use_at_boot)
{
    char *nodename = g_strdup_printf("/uart@%" PRIx64, base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupts", irq);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_cell(fdt, nodename, "clock-frequency", 3686400);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "ns16550a");
    if (use_at_boot) {
        qemu_fdt_setprop_string(fdt, "/chosen", "stdout-path", nodename);
    }
    g_free(nodename);
}

void tachyum_fdt_create_cdn_uart(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq, bool use_at_boot)
{
    const char *clocks[] = {"uart_clk", "pclk"};
    char *nodename = g_strdup_printf("/uart@%" PRIx64, base);
    uint32_t clock_phandle = 0;

    clock_phandle = fdt_get_phandle(fdt, fdt_path_offset(fdt, "/clock-default"));
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupts", irq);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_cell(fdt, nodename, "clock-frequency", 3686400);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "cdns,uart-r1p8");
    qemu_fdt_setprop_cells(fdt, nodename, "clocks", clock_phandle, clock_phandle);
    qemu_fdt_setprop_string_array(fdt, nodename, "clock-names", (char **)&clocks, 2);
    if (use_at_boot) {
        qemu_fdt_setprop_string(fdt, "/chosen", "stdout-path", nodename);
    }
    g_free(nodename);
}

void tachyum_fdt_create_tileuart(void *fdt, uint32_t uart_id, bool use_at_boot)
{
    /*
     * "reg" holds the tile UART index (that is what the Linux driver reads),
     * not an address - there is no MMIO window for it. The unit address stays
     * 1-based so that tile UART 0 does not collide with /memory@0, the node
     * being a root child rather than a child of an addressable bus.
     */
    char *nodename = g_strdup_printf("/tile-uart@%x", uart_id + 1);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    // qemu_fdt_setprop_cells(fdt, nodename, "interrupts", irq);
    // qemu_fdt_setprop_cells(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_cell(fdt, nodename, "clock-frequency", 3686400);
    //qemu_fdt_setprop_cells(fdt, nodename, "reg", 0x0, s->memmap[VIRT_UART].base, 0x0, s->memmap[VIRT_UART].size);
    qemu_fdt_setprop_cells(fdt, nodename, "reg", uart_id, 0x0, 0x0, 0x1);
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "tachyum,tile-uart");
    if (use_at_boot) {
        qemu_fdt_setprop_string(fdt, "/chosen", "stdout-path", nodename);
    }
    g_free(nodename);
}

void tachyum_fdt_create_virtio(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq)
{
    char *nodename = g_strdup_printf("/virtio_mmio@%" PRIx64, base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupts", irq);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "virtio,mmio");
    g_free(nodename);
}

/* TODO: need rework, taken from RiscV */
#define FDT_PCI_ADDR_CELLS    3
#define FDT_PCI_INT_CELLS     1
#define FDT_PLIC_ADDR_CELLS   0
#define FDT_PLIC_INT_CELLS    1
#define FDT_INT_MAP_WIDTH     (FDT_PCI_ADDR_CELLS + FDT_PCI_INT_CELLS + 1 + \
                               FDT_PLIC_ADDR_CELLS + FDT_PLIC_INT_CELLS)

static void tachyum_fdt_create_pcie_irq_map(void *fdt, char *nodename, uint32_t tic_handle, uint32_t first_irq, uint32_t irq_nr)
{
    int pin, dev;
    uint32_t *full_irq_map, *irq_map;
    const uint32_t map_size = irq_nr * irq_nr * FDT_INT_MAP_WIDTH;

    irq_map = full_irq_map = g_new0(uint32_t, map_size);
    assert(full_irq_map);

    /* This code creates a standard swizzle of interrupts such that
     * each device's first interrupt is based on it's PCI_SLOT number.
     * (See pci_swizzle_map_irq_fn())
     *
     * We only need one entry per interrupt in the table (not one per
     * possible slot) seeing the interrupt-map-mask will allow the table
     * to wrap to any number of devices.
     */
    for (dev = 0; dev < irq_nr; dev++) {
        int devfn = dev * 0x8;

        for (pin = 0; pin < irq_nr; pin++) {
            int irq = first_irq + ((pin + PCI_SLOT(devfn)) % irq_nr);
            int i = 0;

            irq_map[i] = cpu_to_be32(devfn << 8);

            i += FDT_PCI_ADDR_CELLS;
            irq_map[i] = cpu_to_be32(pin + 1);

            i += FDT_PCI_INT_CELLS;
            irq_map[i++] = cpu_to_be32(tic_handle);

            i += FDT_PLIC_ADDR_CELLS;
            irq_map[i] = cpu_to_be32(irq);

            irq_map += FDT_INT_MAP_WIDTH;
        }
    }

    qemu_fdt_setprop(fdt, nodename, "interrupt-map", full_irq_map, sizeof(full_irq_map[0]) * map_size);
    qemu_fdt_setprop_cells(fdt, nodename, "interrupt-map-mask", 0x1800, 0, 0, 0x7);
    g_free(full_irq_map);
}

void tachyum_fdt_create_pcie(void *fdt,
    uint64_t ecam_base, uint64_t ecam_size,
    uint64_t pio_base, uint64_t pio_size,
    uint64_t mmio_base, uint64_t mmio_size,
    uint32_t tic_phandle, uint32_t first_irq, uint32_t irq_nr)
{
    char *nodename = g_strdup_printf("/pcie@%" PRIx64, mmio_base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "pci-host-ecam-generic");
    qemu_fdt_setprop_string(fdt, nodename, "device_type", "pci");
    qemu_fdt_setprop_cells(fdt, nodename, "#address-cells", FDT_PCI_ADDR_CELLS);
    qemu_fdt_setprop_cells(fdt, nodename, "#size-cells", 0x2);
    qemu_fdt_setprop_cell(fdt, nodename, "linux,pci-domain", 0);
    qemu_fdt_setprop_cells(fdt, nodename, "bus-range", 0, ecam_size / PCIE_MMCFG_SIZE_MIN - 1);
    qemu_fdt_setprop(fdt, nodename, "dma-coherent", NULL, 0);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(ecam_base), CELL32_LO(ecam_base), CELL32_HI(ecam_size), CELL32_LO(ecam_size));
    qemu_fdt_setprop_sized_cells(fdt, nodename, "ranges",
    /* IO */        1, FDT_PCI_RANGE_IOPORT, 2, 0, 2, pio_base, 2, pio_size,
    /* MMIO32 */    1, FDT_PCI_RANGE_MMIO, 2, CELL32_LO(mmio_base), 2, mmio_base, 2, mmio_size);
    qemu_fdt_setprop_cells(fdt, nodename, "#interrupt-cells", FDT_PCI_INT_CELLS);
    tachyum_fdt_create_pcie_irq_map(fdt, nodename, tic_phandle, first_irq, irq_nr);
    g_free(nodename);
}

void tachyum_fdt_set_bootargs(void *fdt, const char *cmdline)
{
    qemu_fdt_setprop_string(fdt, "/chosen", "bootargs", cmdline);
}

typedef struct cpus_intc {
    uint32_t phandle;
} cpus_intc;

uint32_t tachyum_fdt_create_tic(void *fdt, uint32_t ticid, uint64_t base, uint64_t size, uint32_t cpu_id,
                                uint32_t cpus_nr, tachyum_numagr numagr)
{
    uint32_t tic_phandle, cpu_ofs, intc_phandle;
    uint32_t cpus_found_nr = 0;
    char *nodename;
    cpus_intc *cpus_cells;

    cpus_cells = g_new0(cpus_intc, cpus_nr);
    memset(cpus_cells, 0, sizeof(cpus_intc) * cpus_nr);
    for (cpu_ofs = 0; cpu_ofs < cpus_nr; cpu_ofs++) {
        nodename = g_strdup_printf("/cpus/cpu@%d/interrupt-controller", cpu_ofs + cpu_id);
        assert(nodename);
        /* Try to get cpu handle, skip if cpu does not exist */
        intc_phandle = fdt_get_phandle(fdt, fdt_path_offset(fdt, nodename));
        if (!intc_phandle) continue;
        cpus_cells[cpus_found_nr].phandle = bswap32(intc_phandle);
        g_free(nodename);
        cpus_found_nr++;
    }

    tic_phandle = qemu_fdt_alloc_phandle(fdt);
    nodename = g_strdup_printf("/soc/interrupt-controller@%" PRIx64, base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop(fdt, nodename, "cpus", cpus_cells, cpus_found_nr * sizeof(cpus_intc));

    if (tachyum_numagr_is_enabled(numagr))
        qemu_fdt_setprop_cell(fdt, nodename, "numa-node-id", tachyum_numagr_to_sock(numagr));

    qemu_fdt_setprop_string(fdt, nodename, "reg-names", "control");
    // qemu_fdt_setprop_cell(fdt, nodename, "tachyum,max-priority", 256);
    qemu_fdt_setprop_cell(fdt, nodename, "tachyum,ndev", 8000);
    qemu_fdt_setprop_cells(fdt, nodename, "phandle", tic_phandle);
    qemu_fdt_setprop(fdt, nodename, "interrupt-controller", NULL, 0);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "tachyum,tic");
    qemu_fdt_setprop_cell(fdt, nodename, "#interrupt-cells", 1);
    //qemu_fdt_setprop_cell(fdt, nodename, "#address-cells", 2);
    g_free(nodename);
    g_free(cpus_cells);

    return tic_phandle;
}

void tachyum_fdt_set_initrd_range(void *fdt, uint64_t initrd_start, uint64_t initrd_end)
{
    qemu_fdt_setprop_cells(fdt, "/chosen", "linux,initrd-start", CELL32_HI(initrd_start), CELL32_LO(initrd_start));
    qemu_fdt_setprop_cells(fdt, "/chosen", "linux,initrd-end", CELL32_HI(initrd_end), CELL32_LO(initrd_end));
}

void tachyum_fdt_create_ipi(void *fdt, uint32_t ipi_node, uint32_t cpu_id, uint32_t cpus_nr, tachyum_numagr numagr)
{
    uint32_t tic_phandle, cpu_ofs, intc_phandle;
    uint32_t cpus_found_nr = 0;
    char *nodename;
    cpus_intc *cpus_cells;

    cpus_cells = g_new0(cpus_intc, cpus_nr);
    memset(cpus_cells, 0, sizeof(cpus_intc) * cpus_nr);
    for (cpu_ofs = 0; cpu_ofs < cpus_nr; cpu_ofs++) {
        nodename = g_strdup_printf("/cpus/cpu@%d/interrupt-controller", cpu_ofs + cpu_id);
        assert(nodename);
        /* Try to get cpu handle, skip if cpu does not exist */
        intc_phandle = fdt_get_phandle(fdt, fdt_path_offset(fdt, nodename));
        if (!intc_phandle) continue;
        cpus_cells[cpus_found_nr].phandle = bswap32(intc_phandle);
        g_free(nodename);
        cpus_found_nr++;
    }

    /*
     * The IPI block is not memory-mapped (no VIRT_IPI entry in the machine
     * memmap): it is reached through the 'ipi' instruction, and the Linux
     * driver reads the first cell of "reg" as the NUMA node id. That makes it
     * an ID, not an address, so the controllers hang off a plain container
     * with #address-cells = <1> / #size-cells = <0> instead of off /soc, whose
     * simple-bus children must have a "reg" holding a real bus address.
     */
    if (fdt_path_offset(fdt, "/ipi-controllers") < 0) {
        qemu_fdt_add_subnode(fdt, "/ipi-controllers");
        qemu_fdt_setprop_cell(fdt, "/ipi-controllers", "#address-cells", 0x1);
        qemu_fdt_setprop_cell(fdt, "/ipi-controllers", "#size-cells", 0x0);
    }

    tic_phandle = qemu_fdt_alloc_phandle(fdt);
    nodename = g_strdup_printf("/ipi-controllers/ipi-controller@%" PRIx32,
                               ipi_node);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop(fdt, nodename, "cpus", cpus_cells, cpus_found_nr * sizeof(cpus_intc));

    if (tachyum_numagr_is_enabled(numagr))
        qemu_fdt_setprop_cell(fdt, nodename, "numa-node-id", tachyum_numagr_to_sock(numagr));

    qemu_fdt_setprop_cells(fdt, nodename, "phandle", tic_phandle);
    qemu_fdt_setprop(fdt, nodename, "interrupt-controller", NULL, 0);
    qemu_fdt_setprop_cell(fdt, nodename, "reg", ipi_node);
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "tachyum,ipi");
    qemu_fdt_setprop_cell(fdt, nodename, "#interrupt-cells", 1);

    g_free(nodename);
    g_free(cpus_cells);
}

void tachyum_fdt_create_rtc(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq)
{
    char *nodename = g_strdup_printf("/rtc@%lx", (long)base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "google,goldfish-rtc");
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_cell(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_cell(fdt, nodename, "interrupts", irq);
    g_free(nodename);
}

void tachyum_fdt_distance_matrix(void *fdt, uint32_t sockets, NumaState *numa_state)
{
    int i, j, idx;
    uint32_t *dist_matrix, dist_matrix_size;

    if (numa_state->have_numa_distance) {
        dist_matrix_size = sockets * sockets;
        dist_matrix_size *= (3 * sizeof(uint32_t));
        dist_matrix = g_malloc0(dist_matrix_size);

        for (i = 0; i < sockets; i++) {
            for (j = 0; j < sockets; j++) {
                idx = (i * sockets + j) * 3;
                dist_matrix[idx + 0] = cpu_to_be32(i);
                dist_matrix[idx + 1] = cpu_to_be32(j);
                dist_matrix[idx + 2] =
                    cpu_to_be32(numa_state->nodes[i].distance[j]);
            }
        }

        qemu_fdt_add_subnode(fdt, "/distance-map");
        qemu_fdt_setprop_string(fdt, "/distance-map", "compatible", "numa-distance-map-v1");
        qemu_fdt_setprop(fdt, "/distance-map", "distance-matrix", dist_matrix, dist_matrix_size);
        g_free(dist_matrix);
    }
}

void tachyum_fdt_spi(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq)
{
    char *nodename = g_strdup_printf("/spi@%lx", (long)base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "xlnx,xps-spi-2.00.a");
    /* SPI bus: children are addressed by chip select, so no size cell. */
    qemu_fdt_setprop_cell(fdt, nodename, "#address-cells", 0x1);
    qemu_fdt_setprop_cell(fdt, nodename, "#size-cells", 0x0);
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_cell(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_cell(fdt, nodename, "interrupts", irq);

    qemu_fdt_setprop_cell(fdt, nodename, "xlnx,num-ss-bits", 0x1); //TODO
    qemu_fdt_setprop_cell(fdt, nodename, "xlnx,num-transfer-bits", 8);
    qemu_fdt_setprop_cell(fdt, nodename, "spi-max-frequency", 10000000); //TODO
    qemu_fdt_setprop_cell(fdt, nodename, "num-cs", 0); //TODO
    /* This is a workaround. It sets SPI-DMA capable memory in range 0 to 0xF0000000_00000000 so
     * "swiotlb" is not triggered and the MMC_SPI Linux driver can happily work in fallback IRQ mode
     * even for buffers with PFN over 4G. */
    // Does not work with Linux kernel 6.1, DMA mask for device is taken from parent bus configuration
    //qemu_fdt_setprop_cells(fdt, nodename, "dma-ranges", 0x0, 0x0, 0x0, 0x0, 0xF0000000, 0x0);
    g_free(nodename);

}

void tachyum_fdt_sdcard_on_spi(void *fdt, uint64_t spi_base)
{
    char *nodename = g_strdup_printf("/spi@%lx/mmc@0", (long)spi_base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "mmc-spi-slot");
    qemu_fdt_setprop_cell(fdt, nodename, "reg", 0);
    qemu_fdt_setprop_cells(fdt, nodename, "voltage-ranges", 3300, 3300); //TODO
    qemu_fdt_setprop_cell(fdt, nodename, "spi-max-frequency", 10000000); //TODO
    qemu_fdt_setprop(fdt, nodename, "disable-wp", NULL, 0);
    qemu_fdt_setprop_cell(fdt, nodename, "non-removable", 1);
    //qemu_fdt_setprop_cell(fdt, nodename, "broken-cd", 1);
    g_free(nodename);
}

void tachyum_fdt_i2c(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq)
{
    char *nodename = g_strdup_printf("/i2c0@%lx", (long)base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "allwinner,sun4i-a10-i2c");
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    qemu_fdt_setprop_cell(fdt, nodename, "interrupt-parent", tic_phandle);
    qemu_fdt_setprop_cell(fdt, nodename, "interrupts", irq);
    g_free(nodename);
}

void tachyum_fdt_watchdog(void *fdt, uint64_t base, uint64_t size)
{
    char *nodename = g_strdup_printf("/watchdog@%lx", (long)base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "tachyum,wdt");
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    g_free(nodename);
}

void tachyum_fdt_mcc(void *fdt, uint64_t base, uint64_t size)
{
    char *nodename = g_strdup_printf("/mcc@%lx", (long)base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "tachyum,mcc");
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    g_free(nodename);
}

void tachyum_fdt_thermal(void *fdt, uint64_t base, uint64_t size)
{
    char *nodename = g_strdup_printf("/thermal@%lx", (long)base);
    assert(nodename);
    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "status", "okay");
    qemu_fdt_setprop_string(fdt, nodename, "compatible", "tachyum,thermal");
    qemu_fdt_setprop_cells(fdt, nodename, "reg",
        CELL32_HI(base), CELL32_LO(base), CELL32_HI(size), CELL32_LO(size));
    g_free(nodename);
}

void tachyum_fdt_clocks_core_clock(void *fdt, uint32_t clock_speed)
{
    //NOTE: 32bit clock limits frequency to 4.29 GHz
    uint32_t clock_phandle = qemu_fdt_alloc_phandle(fdt);
    qemu_fdt_add_subnode(fdt, "/clock-default");
    qemu_fdt_setprop_cells(fdt, "/clock-default", "#clock-cells", 0x0);
    qemu_fdt_setprop_string(fdt, "/clock-default", "compatible", "fixed-clock");
    qemu_fdt_setprop_cells(fdt, "/clock-default", "clock-frequency", clock_speed);
    qemu_fdt_setprop_cells(fdt, "/clock-default", "phandle", clock_phandle);
}
