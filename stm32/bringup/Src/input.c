#include "input.h"

#include "board_config.h"

enum { DEBOUNCE_MS = 30, LONG_PRESS_MS = 2000 };

#if (BOARD_ENCODER_COUNTS_PER_DETENT != 2 && BOARD_ENCODER_COUNTS_PER_DETENT != 4) || \
    BOARD_ENCODER_SIGN * BOARD_ENCODER_SIGN != 1
#error Invalid encoder configuration
#endif

void input_init(input_t *input, uint32_t count, input_edge_t encoder, input_edge_t ky)
{
    *input = (input_t){
        .count = count,
        .encoder = {encoder, encoder.pressed},
        .ky = {ky, ky.pressed},
        .ky_down_ms = ky.at_ms,
        .ky_long_sent = ky.pressed
    };
}

static bool settle_button(input_button_t *button, input_edge_t edge, uint32_t now_ms)
{
    button->edge = edge;
    if (edge.pressed == button->stable_pressed || now_ms - edge.at_ms < DEBOUNCE_MS) {
        return false;
    }
    button->stable_pressed = edge.pressed;
    return true;
}

static int32_t read_detents(input_t *input, uint32_t count)
{
    uint32_t delta = count - input->count;
    input->count = count;
    int64_t counts = delta;
    if (delta > INT32_MAX) {
        counts -= INT64_C(4294967296);
    }
    counts = counts * BOARD_ENCODER_SIGN + input->remainder;
    input->remainder = (int32_t)(counts % BOARD_ENCODER_COUNTS_PER_DETENT);
    return (int32_t)(counts / BOARD_ENCODER_COUNTS_PER_DETENT);
}

input_events_t input_update(input_t *input, uint32_t now_ms, uint32_t count,
                            input_edge_t encoder, input_edge_t ky)
{
    input_events_t events = {.detents = read_detents(input, count)};
    if (settle_button(&input->encoder, encoder, now_ms) && encoder.pressed) {
        events.buttons |= INPUT_ENCODER_PRESS;
    }

    input_edge_t previous = input->ky.edge;
    if (!input->ky.stable_pressed && (ky.pressed != previous.pressed || ky.at_ms != previous.at_ms)) {
        if (previous.pressed) {
            events.buttons |= INPUT_KY_CANCEL;
        }
        if (ky.pressed) {
            events.buttons |= INPUT_KY_EDGE;
        }
    }
    if (settle_button(&input->ky, ky, now_ms)) {
        if (ky.pressed) {
            input->ky_down_ms = ky.at_ms;
            input->ky_long_sent = false;
        } else if (!input->ky_long_sent) {
            events.buttons |= ky.at_ms - input->ky_down_ms < LONG_PRESS_MS ? INPUT_KY_SHORT : INPUT_KY_LONG;
        }
    }
    if (input->ky.stable_pressed && ky.pressed && !input->ky_long_sent &&
        now_ms - input->ky_down_ms >= LONG_PRESS_MS) {
        events.buttons |= INPUT_KY_LONG;
        input->ky_long_sent = true;
    }
    return events;
}
