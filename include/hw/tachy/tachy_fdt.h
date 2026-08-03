#ifndef HW_TACHYUM_FDT_H
#define HW_TACHYUM_FDT_H

#include "hw/boards.h"

typedef uint64_t tachyum_numagr;

static inline tachyum_numagr tachyum_to_numagroup(bool enabled, uint32_t sock)
{
    return (sock | ((uint64_t)(enabled) << 63));
}

static inline bool tachyum_numagr_is_enabled(tachyum_numagr numagr)
{
    return !!(numagr >> 32);
}

static inline uint32_t tachyum_numagr_to_sock(tachyum_numagr numagr)
{
    return (uint32_t)numagr;
}

void *tachyum_fdt_create_document(int *fdt_size, uint32_t clk_freq);
void tachyum_fdt_create_memory(void *fdt, uint64_t base, uint64_t size, tachyum_numagr numagr);
void tachyum_fdt_create_reserved_memory(void *fdt, uint64_t base, uint64_t size, tachyum_numagr numagr);
void tachyum_fdt_create_cpu_cluster(void *fdt, tachyum_numagr numagr);
void tachyum_fdt_create_cpu(void *fdt, uint32_t cpu_id, uint32_t cpu_in_sock, uint64_t clk_freq, tachyum_numagr numagr);
void tachyum_fdt_cpu_icache(void *fdt, uint32_t cpu_id, uint32_t size, uint32_t sets, uint32_t block_sz);
void tachyum_fdt_cpu_dcache(void *fdt, uint32_t cpu_id, uint32_t size, uint32_t sets, uint32_t block_sz);
void tachyum_fdt_cpu_itlb_cache(void *fdt, uint32_t cpu_id, uint32_t entries_nr, uint32_t sets_nr);
void tachyum_fdt_cpu_dtlb_cache(void *fdt, uint32_t cpu_id, uint32_t entries_nr, uint32_t sets_nr);
void tachyum_fdt_cpu_next_cache(void *fdt, uint32_t cpu_id, uint32_t cache_id);
void tachyum_fdt_create_level2_cache(void *fdt, uint32_t cpu_id, uint32_t cache_id, uint32_t size, uint32_t sets_nr, uint32_t block_sz);
void tachyum_fdt_create_flash(void *fdt, uint64_t base, uint64_t size);
void tachyum_fdt_create_timer(void *fdt);
void tachyum_fdt_create_ipi(void *fdt, uint32_t ipi_id, uint32_t cpu_id, uint32_t cpus_nr, tachyum_numagr numagr);
void tachyum_fdt_create_uart(void *fdt, uint64_t base, uint64_t size, uint32_t tic_handle, uint32_t irq, bool choosen);
void tachyum_fdt_create_cdn_uart(void *fdt, uint64_t base, uint64_t size, uint32_t tic_handle, uint32_t irq, bool choosen);
void tachyum_fdt_create_tileuart(void *fdt, uint32_t uart_id, bool use_at_boot);
void tachyum_fdt_set_bootargs(void *fdt, const char *cmdline);
void tachyum_fdt_create_virtio(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq);
uint32_t tachyum_fdt_create_tic(void *fdt, uint32_t tic_id, uint64_t base, uint64_t size, uint32_t cpu_id, uint32_t cpus_nr, tachyum_numagr numagr);
void tachyum_fdt_create_pcie(void *fdt, uint64_t ecam_base, uint64_t ecam_size, uint64_t pio_base, uint64_t pio_size, uint64_t mmio_base, uint64_t mmio_size, uint32_t tic_phandle, uint32_t first_irq, uint32_t irq_nr);
void tachyum_fdt_set_initrd_range(void *fdt, uint64_t initrd_start, uint64_t initrd_end);
void tachyum_fdt_create_rtc(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq);
void tachyum_fdt_distance_matrix(void *fdt, uint32_t sockets, NumaState *numa_state);
void tachyum_fdt_spi(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq);
void tachyum_fdt_sdcard_on_spi(void *fdt, uint64_t spi_base);
void tachyum_fdt_i2c(void *fdt, uint64_t base, uint64_t size, uint32_t tic_phandle, uint32_t irq);
void tachyum_fdt_watchdog(void *fdt, uint64_t base, uint64_t size);
void tachyum_fdt_mcc(void *fdt, uint64_t base, uint64_t size);
void tachyum_fdt_thermal(void *fdt, uint64_t base, uint64_t size);
void tachyum_fdt_clocks_core_clock(void *fdt, uint32_t clock_speed);

#endif
