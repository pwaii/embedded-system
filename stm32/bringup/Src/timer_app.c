#include "timer_app.h"

#include "board_config.h"
#include "input.h"
#include "led.h"
#include "link.h"
#include "main.h"
#include "uart_transport.h"

#if BOARD_BENCH_MODE
#include <stdio.h>
#endif

static TIM_HandleTypeDef *encoder_timer;
static TIM_HandleTypeDef *rgb_timer;
static volatile input_edge_t encoder_edge;
static volatile input_edge_t ky_edge;
static game_t game;
static input_t input;
static led_t led;
static link_t link;
static bool id_seeded;

static bool encoder_pressed(void)
{
    return HAL_GPIO_ReadPin(ENC_SW_GPIO_Port, ENC_SW_Pin) == GPIO_PIN_RESET;
}

static bool ky_pressed(void)
{
    return HAL_GPIO_ReadPin(KY_SW_GPIO_Port, KY_SW_Pin) ==
        (BOARD_KY_ACTIVE_LOW ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == ENC_SW_Pin) {
        encoder_edge = (input_edge_t){HAL_GetTick(), encoder_pressed()};
    } else if (pin == KY_SW_Pin) {
        ky_edge = (input_edge_t){HAL_GetTick(), ky_pressed()};
    }
}

static uint32_t pwm_level(uint16_t duty)
{
    const uint32_t period = LED_DUTY_MAX + 1U;
    uint32_t level = duty == LED_DUTY_MAX ? period : duty;
    return BOARD_RGB_COMMON_ANODE ? period - level : level;
}

static void set_rgb(led_rgb_t color)
{
    __HAL_TIM_SET_COMPARE(rgb_timer, TIM_CHANNEL_1, pwm_level(color.red));
    __HAL_TIM_SET_COMPARE(rgb_timer, TIM_CHANNEL_2, pwm_level(color.green));
    __HAL_TIM_SET_COMPARE(rgb_timer, TIM_CHANNEL_3, pwm_level(color.blue));
}

static uint32_t sample_game_id(void)
{
    /* Mix the board UID with the CPU cycle count at the first start request. */
    uint32_t sample = HAL_GetUIDw0() ^ (HAL_GetUIDw1() * UINT32_C(16777619)) ^
                      HAL_GetUIDw2() ^ DWT->CYCCNT;
    sample ^= sample >> 16;
    return sample * UINT32_C(0x7feb352d);
}

void timer_app_init(TIM_HandleTypeDef *encoder, TIM_HandleTypeDef *rgb,
                    UART_HandleTypeDef *bridge, UART_HandleTypeDef *usb)
{
    encoder_timer = encoder;
    rgb_timer = rgb;
    set_rgb((led_rgb_t){0});
    if (HAL_TIM_Encoder_Start(encoder, TIM_CHANNEL_ALL) != HAL_OK ||
        HAL_TIM_PWM_Start(rgb, TIM_CHANNEL_1) != HAL_OK ||
        HAL_TIM_PWM_Start(rgb, TIM_CHANNEL_2) != HAL_OK ||
        HAL_TIM_PWM_Start(rgb, TIM_CHANNEL_3) != HAL_OK) {
        Error_Handler();
    }

#if !BOARD_KY_ACTIVE_LOW
    GPIO_InitTypeDef key = {.Pin = KY_SW_Pin, .Mode = GPIO_MODE_IT_RISING_FALLING, .Pull = GPIO_PULLDOWN};
    HAL_GPIO_Init(KY_SW_GPIO_Port, &key);
#endif
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint32_t now_ms = HAL_GetTick();
    encoder_edge = (input_edge_t){now_ms, encoder_pressed()};
    ky_edge = (input_edge_t){now_ms, ky_pressed()};
    input_init(&input, __HAL_TIM_GET_COUNTER(encoder), encoder_edge, ky_edge);
    __set_PRIMASK(mask);

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    game_init(&game, sample_game_id());
    led_init(&led, now_ms);
    uart_transport_init(bridge, usb);
    link_init(&link, &game, uart_transport_write, NULL, !BOARD_BENCH_MODE, now_ms);
}

static void publish(game_events_t events, uint32_t now_ms)
{
    link_publish(&link, &events, now_ms);
}

static void handle_input(input_events_t events, uint32_t ky_at_ms, uint32_t now_ms)
{
    if (events.buttons & INPUT_KY_CANCEL) {
        game_ky_cancel(&game);
    }
    if (events.buttons & INPUT_KY_EDGE) {
        game_ky_press(&game, ky_at_ms);
    }
    if (events.buttons & (INPUT_KY_SHORT | INPUT_KY_LONG)) {
        publish(game_ky_resolve(&game, (events.buttons & INPUT_KY_LONG) != 0, now_ms), now_ms);
    }
    if (events.detents != 0) {
        led_detent(&led, now_ms);
        publish(game_rotate(&game, events.detents, now_ms), now_ms);
    }
    if (events.buttons & INPUT_ENCODER_PRESS) {
        publish(game_encoder_press(&game, now_ms), now_ms);
    }
}

#if BOARD_BENCH_MODE
static void bench_write(const char *line, int length)
{
    if (length > 0 && length < PROTO_MAX_LINE) {
        uart_transport_write(NULL, LINK_USB, line, (uint8_t)length);
    }
}

static void bench_report(input_events_t events, uint32_t count, uint32_t now_ms)
{
    static int32_t detent_total;
    char line[PROTO_MAX_LINE];

    if (events.detents != 0) {
        detent_total += events.detents;
        int length = snprintf(line, sizeof(line), "ENC raw=%lu detents=%ld\r\n",
                              (unsigned long)count, (long)detent_total);
        bench_write(line, length);
    }
    if (events.buttons & (INPUT_KY_SHORT | INPUT_KY_LONG)) {
        uint32_t resolved_ms = input.ky.edge.pressed ? now_ms : input.ky.edge.at_ms;
        int length = snprintf(line, sizeof(line), "KEY %s held=%lu ms\r\n",
                              (events.buttons & INPUT_KY_LONG) ? "LONG" : "SHORT",
                              (unsigned long)(resolved_ms - input.ky_down_ms));
        bench_write(line, length);
    }
    if (events.buttons & INPUT_ENCODER_PRESS) {
        bench_write("ENC SW\r\n", sizeof("ENC SW\r\n") - 1U);
    }
}
#endif

void timer_app_poll(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint32_t now_ms = HAL_GetTick();
    input_edge_t encoder = encoder_edge;
    input_edge_t ky = ky_edge;
    __set_PRIMASK(mask);
    uint32_t count = __HAL_TIM_GET_COUNTER(encoder_timer);

    uint32_t candidate = game.next_game_id;
    if (!id_seeded) {
        candidate = sample_game_id();
        game.next_game_id = candidate;
    }
    input_events_t events = input_update(&input, now_ms, count, encoder, ky);
    handle_input(events, ky.at_ms, now_ms);
    for (unsigned i = 0; i < 2U * PROTO_MAX_LINE; ++i) {
        char byte;
        uart_rx_result_t result = uart_transport_read(&byte);
        if (result == UART_RX_EMPTY) {
            break;
        }
        if (result == UART_RX_LOST) {
            link_rx_lost(&link);
        } else {
            link_receive(&link, byte, now_ms);
        }
    }
    if (game.next_game_id != candidate) {
        id_seeded = true;
    }

#if BOARD_BENCH_MODE
    bench_report(events, count, now_ms);
    set_rgb(led_bench_color(now_ms));
#else
    proto_msg_t snapshot = game_snapshot(&game, now_ms);
    set_rgb(led_update(&led, &snapshot, link_online(&link, now_ms), now_ms));
#endif
    link_service(&link, now_ms);
    uart_transport_service();
}
