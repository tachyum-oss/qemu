#include "qemu/osdep.h"
#include "hw/hw.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "hw/tachy/tachy_tile_uart.h"
#include "target/tachyum/cpu.h"
#include "include/hw/irq.h"

#define FIFO_THRESHOLD      (128)
#define FIFO_MAX_NR         (1024)
#define FIFO_IDX_MASK       ((FIFO_MAX_NR) - 1)
#define FIFO_TX_THLD_NR     (0)
#define FIFO_RX_THLD_NR     (1)
#define TILE_UART_MAX_COUNT (2)

static TachyumTileUARTState *uarts[TILE_UART_MAX_COUNT] = {0};
static uint32_t uart_interrupt_request = 0;

static void tachyum_tile_update_irq(TachyumTileUARTState *state)
{
    if (((state->kuart_ctrl & R_KUART0_RD_INT_EN_MASK) && (state->rx_count >= FIFO_RX_THLD_NR)) ||
        ((state->kuart_ctrl & R_KUART0_WR_INT_EN_MASK) && (state->tx_count <= FIFO_TX_THLD_NR))) {
        // qemu_irq_raise(state->irq);
        qatomic_or(&uart_interrupt_request, (1 << state->tile_id));
    } else {
        //qemu_irq_lower(state->irq);
        qatomic_and(&uart_interrupt_request, ~(1 << state->tile_id));
    }

    if (uart_interrupt_request) {
        cpu_interrupt(state->cpu_obj, CPU_TILEUART_INT);
    } else {
        cpu_reset_interrupt(state->cpu_obj, CPU_TILEUART_INT);
    }
}

static inline uint64_t tachyum_tile_current_kuart_value_without_data(TachyumTileUARTState *state)
{
    uint64_t value = state->kuart_ctrl;
    value = FIELD_DP64(value, KUART0, WR_INT, state->tx_count <= FIFO_TX_THLD_NR);
    value = FIELD_DP64(value, KUART0, RD_INT, state->rx_count >= FIFO_RX_THLD_NR);
    value = FIELD_DP64(value, KUART0, WR_SPACE, state->tx_count > FIFO_THRESHOLD ? 0 : FIFO_THRESHOLD - state->tx_count);
    value = FIELD_DP64(value, KUART0, READ_AVAIL, state->rx_count > FIFO_THRESHOLD ? FIFO_THRESHOLD : state->rx_count);
    return value;
}

uint64_t tachyum_tile_uart_write(CPUTACHYUMState *env, uint32_t kuart_id, uint64_t value)
{
    assert(kuart_id < TILE_UART_MAX_COUNT);
    TachyumTileUARTState *state = uarts[kuart_id];

    /* UART not present */
    if (state == NULL)
        return 0;

    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    if (value & R_KUART0_INT_WR_EN_MASK) {
        state->kuart_ctrl = value & (R_KUART0_WR_INT_EN_MASK | R_KUART0_RD_INT_EN_MASK);
    } else {
        uint8_t char_to_write = FIELD_EX64(value, KUART0, FIFO_DATA);
        qemu_chr_fe_write_all(&state->chr, &char_to_write, 1);
    }

    uint64_t result = tachyum_tile_current_kuart_value_without_data(state);
    tachyum_tile_update_irq(state);

    if (!is_locked) bql_unlock();

    return result;
}

uint64_t tachyum_tile_uart_read(CPUTACHYUMState *env, uint32_t kuart_id, bool read_pop)
{
    assert(kuart_id < TILE_UART_MAX_COUNT);
    TachyumTileUARTState *state = uarts[kuart_id];

    /* UART not present */
    if (state == NULL) {
        return FIELD_DP64(0, KUART0, WR_SPACE, FIFO_THRESHOLD) | FIELD_DP64(0, KUART0, READ_AVAIL, 0);
    }

    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    uint64_t value = tachyum_tile_current_kuart_value_without_data(state);

    if (state->rx_count) {
        value = FIELD_DP64(value, KUART0, RX_VALID, 1);
        value = FIELD_DP64(value, KUART0, FIFO_DATA, state->rx_fifo[state->rx_tail_idx & FIFO_IDX_MASK]);
        if (read_pop) {
            state->rx_tail_idx++;
            qatomic_sub(&state->rx_count, 1);
            tachyum_tile_update_irq(state);
        }
    }

    if (!is_locked) bql_unlock();

    return value;
}

static void tachyum_tile_uart_instance_init(Object *obj)
{ }

static void tachyum_tile_uart_realize(DeviceState *dev, Error **errp)
{
    TachyumTileUART *uart = TACHYUM_TILE_UART(dev);
    TachyumTileUARTState *state = &uart->state;

    state->rx_fifo = g_new0(char, FIFO_MAX_NR);
    assert(state->rx_fifo);
    uarts[uart->state.tile_id] = state;
}

static void tachyum_tile_uart_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->user_creatable = false;
    dc->realize = tachyum_tile_uart_realize;
}

static const TypeInfo tachyum_tile_uart_info = {
    .name          = TYPE_TACHYUM_TILE_UART,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(TachyumTileUART),
    .instance_init = tachyum_tile_uart_instance_init,
    .class_init    = tachyum_tile_uart_class_init,
};

static void tachyum_tile_uart_register_types(void)
{
    type_register_static(&tachyum_tile_uart_info);
}

type_init(tachyum_tile_uart_register_types)

static int uart_can_rx(void *opaque)
{
    TachyumTileUARTState *state = opaque;

    return state->rx_count < FIFO_MAX_NR;
}

static void uart_rx(void *opaque, const uint8_t *buf, int size)
{
    target_ulong is_locked = bql_locked();
    if (!is_locked) bql_lock();

    TachyumTileUARTState *state = opaque;

    if (state->rx_count < FIFO_MAX_NR) {
        state->rx_fifo[state->rx_head_idx & FIFO_IDX_MASK] = *buf;
        state->rx_head_idx++;
        qatomic_add(&state->rx_count, 1);
    } else {
        printf("tile RX FIFO overflows !\n");
    }

    tachyum_tile_update_irq(state);

    if (!is_locked) bql_unlock();
}

static int uart_be_change(void *opaque)
{
    // should not happen
    assert(0);
    return 0;
}

static void uart_event(void *opaque, QEMUChrEvent event)
{

}

uint64_t tachyum_uart_offers_irqattr(CPUTACHYUMState *env, tachyum_irqattr *irqattr, uint64_t *isr, TachyumCPL cpu_cpl)
{
    tachyum_irqattr irqattr0, irqattr1;
    uint64_t isr0, isr1;

    /* No pending interrupt */
    if (!uart_interrupt_request)
        return 0;

    if (cpu_cpl == SYSM_LVL)
        return false;

    /* Lowest possible level as default value */
    irqattr0 = irqattr1 = create_irqattr(USER_LVL, PRIO_IDLE);

    /* Kuart0 has pending interrupt */
    if (uart_interrupt_request & (1 << 0)) {
        isr0 = ASSEMBLE_xISR_RWX(V_TILE_UART0, 0, 0);
        irqattr0 = create_irqattr(cpu_cpl, FIELD_EX64(env->spr[CSR_KIE0CR], xIE0CR, IRQL));
    }

    /* Kuart1 has pending interrupt */
    if (uart_interrupt_request & (1 << 1)) {
        isr1 = ASSEMBLE_xISR_RWX(V_TILE_UART1, 0, 0);
        irqattr1 = create_irqattr(cpu_cpl, FIELD_EX64(env->spr[CSR_KIE1CR], xIE1CR, IRQL));
    }

    /* Offers higher priority interrupt */
    if (tachyum_has_higher_irqattr(irqattr0, irqattr1)) {
        *isr = isr0;
        *irqattr = irqattr0;
    } else {
        *isr = isr1;
        *irqattr = irqattr1;
    }

    return 1;
}

DeviceState *tachyum_tile_uart_create(Chardev *chr, uint32_t tile_id, uint32_t cpu_nr)
{
    struct TachyumTileUART *uart = TACHYUM_TILE_UART(qdev_new(TYPE_TACHYUM_TILE_UART));
    CPUState *cpu_obj = qemu_get_cpu(0);

    uart->state.kuart_ctrl = 0;
    uart->state.rx_head_idx = 0;
    uart->state.rx_tail_idx = 0;
    uart->state.rx_count = 0;
    uart->state.tx_count = 0;
    uart->state.cpu_obj = cpu_obj;
    uart->cpu_nr = cpu_nr;
    uart->state.tile_id = tile_id;
    sysbus_realize_and_unref(SYS_BUS_DEVICE(uart), &error_fatal);
    qemu_chr_fe_init(&uart->state.chr, chr ?: qemu_chr_new("null", "null", NULL), &error_abort);
    qemu_chr_fe_set_handlers(&uart->state.chr, uart_can_rx, uart_rx, uart_event, uart_be_change, &uart->state, NULL, true);
    return DEVICE(uart);
}
