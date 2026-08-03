#ifndef HW_TACHYUM_TILE_UART_H
#define HW_TACHYUM_TILE_UART_H

#include "target/tachyum/cpu.h"
#include "chardev/char-fe.h"
#include "chardev/char.h"
#include "hw/sysbus.h"
#include "qom/object.h"

struct TachyumTileUARTState {
    DeviceState parent;
    CharFrontend chr;
    uint64_t kuart_ctrl;
    char *rx_fifo;
    uint64_t rx_count;
    uint64_t rx_head_idx;
    uint64_t rx_tail_idx;
    uint64_t tx_count;
    CPUState *cpu_obj;
    uint64_t tile_id;
};

typedef struct TachyumTileUARTState TachyumTileUARTState;

struct TachyumTileUART {
    SysBusDevice parent_obj;
    TachyumTileUARTState state;
    uint32_t cpu_nr;
};

typedef struct TachyumTileUART TachyumTileUART;

#define TYPE_TACHYUM_TILE_UART "tachy.tile_uart"
OBJECT_DECLARE_SIMPLE_TYPE(TachyumTileUART, TACHYUM_TILE_UART)

DeviceState *tachyum_tile_uart_create(Chardev *chr, uint32_t tile_id, uint32_t cpu_nr);

uint64_t tachyum_tile_uart_write(CPUTACHYUMState *env, uint32_t kuart_id, uint64_t value);
uint64_t tachyum_tile_uart_read(CPUTACHYUMState *env, uint32_t kuart_id, bool read_pop);
uint64_t tachyum_tile_instance_of_exception(CPUTACHYUMState *env);

uint64_t tachyum_uart_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, uint64_t *isr, TachyumCPL cpu_cpl);

#endif
