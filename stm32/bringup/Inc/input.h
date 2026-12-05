#ifndef INPUT_H
#define INPUT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t at_ms;
    bool pressed;
} input_edge_t;

typedef struct {
    input_edge_t edge;
    bool stable_pressed;
} input_button_t;

typedef struct {
    uint32_t count;
    int32_t remainder;
    input_button_t encoder;
    input_button_t ky;
    uint32_t ky_down_ms;
    bool ky_long_sent;
} input_t;

enum {
    INPUT_ENCODER_PRESS = 1U << 0,
    INPUT_KY_EDGE = 1U << 1,
    INPUT_KY_CANCEL = 1U << 2,
    INPUT_KY_SHORT = 1U << 3,
    INPUT_KY_LONG = 1U << 4
};

typedef struct {
    unsigned buttons;
    int32_t detents;
} input_events_t;

void input_init(input_t *input, uint32_t count, input_edge_t encoder, input_edge_t ky);
input_events_t input_update(input_t *input, uint32_t now_ms, uint32_t count,
                            input_edge_t encoder, input_edge_t ky);

#endif
