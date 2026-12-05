#include "uart_transport.h"

#include <string.h>

enum { RX_CAPACITY = 256, TX_CAPACITY = 16 };

typedef struct {
    uint8_t data[PROTO_MAX_LINE];
    uint8_t length;
} tx_frame_t;

typedef struct {
    UART_HandleTypeDef *uart;
    tx_frame_t frames[TX_CAPACITY];
    volatile uint8_t read;
    uint8_t write;
    volatile bool active;
} tx_channel_t;

static tx_channel_t tx[2];
static uint8_t received_byte;
static uint8_t rx_buffer[RX_CAPACITY];
static volatile uint8_t rx_read;
static volatile uint8_t rx_write;
static volatile bool rx_lost;

static uint32_t lock_interrupts(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    return mask;
}

void uart_transport_init(UART_HandleTypeDef *bridge, UART_HandleTypeDef *usb)
{
    tx[LINK_BRIDGE].uart = bridge;
    tx[LINK_USB].uart = usb;
    uart_transport_service();
}

bool uart_transport_write(void *context, link_port_t port, const char *line, uint8_t length)
{
    (void)context;
    if (length == 0 || length > PROTO_MAX_LINE) {
        return false;
    }

    tx_channel_t *channel = &tx[port];
    uint8_t next = (channel->write + 1U) % TX_CAPACITY;
    uint32_t mask = lock_interrupts();
    bool space = next != channel->read;
    if (space) {
        tx_frame_t *frame = &channel->frames[channel->write];
        memcpy(frame->data, line, length);
        frame->length = length;
        channel->write = next;
    }
    __set_PRIMASK(mask);
    return space;
}

uart_rx_result_t uart_transport_read(char *byte)
{
    uint32_t mask = lock_interrupts();
    uart_rx_result_t result = UART_RX_EMPTY;
    if (rx_lost) {
        rx_read = rx_write;
        rx_lost = false;
        result = UART_RX_LOST;
    } else if (rx_read != rx_write) {
        *byte = (char)rx_buffer[rx_read];
        rx_read = (rx_read + 1U) % RX_CAPACITY;
        result = UART_RX_BYTE;
    }
    __set_PRIMASK(mask);
    return result;
}

void uart_transport_service(void)
{
    uint32_t mask = lock_interrupts();
    UART_HandleTypeDef *bridge = tx[LINK_BRIDGE].uart;
    if (bridge->RxState == HAL_UART_STATE_READY) {
        HAL_UART_Receive_IT(bridge, &received_byte, 1);
    }
    for (unsigned i = 0; i < sizeof(tx) / sizeof(tx[0]); ++i) {
        tx_channel_t *channel = &tx[i];
        if (!channel->active && channel->read != channel->write) {
            tx_frame_t *frame = &channel->frames[channel->read];
            channel->active = HAL_UART_Transmit_IT(channel->uart, frame->data, frame->length) == HAL_OK;
        }
    }
    __set_PRIMASK(mask);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
    if (uart != tx[LINK_BRIDGE].uart) {
        return;
    }
    uint8_t next = (rx_write + 1U) % RX_CAPACITY;
    if (next == rx_read) {
        rx_lost = true;
    } else {
        rx_buffer[rx_write] = received_byte;
        rx_write = next;
    }
    HAL_UART_Receive_IT(uart, &received_byte, 1);
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *uart)
{
    for (unsigned i = 0; i < sizeof(tx) / sizeof(tx[0]); ++i) {
        tx_channel_t *channel = &tx[i];
        if (uart == channel->uart && channel->active) {
            channel->read = (channel->read + 1U) % TX_CAPACITY;
            channel->active = false;
            return;
        }
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
    if (uart == tx[LINK_BRIDGE].uart) {
        /* HAL ends an overrun receive. The foreground rearms it when ready. */
        rx_lost = true;
    }
}
