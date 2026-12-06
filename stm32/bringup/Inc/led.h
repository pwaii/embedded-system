#ifndef LED_H
#define LED_H

#include "proto.h"

enum { LED_DUTY_MAX = 999 };

typedef struct { uint16_t red, green, blue; } led_rgb_t;

typedef struct {
    proto_state_t state;
    uint32_t state_since_ms;
    uint32_t offline_since_ms;
    uint32_t detent_at_ms;
    bool online;
    bool detent_pending;
} led_t;

void led_init(led_t *led, uint32_t now_ms);
void led_detent(led_t *led, uint32_t now_ms);
led_rgb_t led_update(led_t *led, const proto_msg_t *snapshot, bool online, uint32_t now_ms);
led_rgb_t led_bench_color(uint32_t now_ms);

#endif
