#include "led.h"

static const led_rgb_t off = {0, 0, 0};
static const led_rgb_t red = {LED_DUTY_MAX, 0, 0};
static const led_rgb_t green = {0, LED_DUTY_MAX, 0};
static const led_rgb_t yellow = {LED_DUTY_MAX, LED_DUTY_MAX, 0};
static const led_rgb_t blue = {0, 0, LED_DUTY_MAX};
static const led_rgb_t white = {LED_DUTY_MAX, LED_DUTY_MAX, LED_DUTY_MAX};
static const led_rgb_t magenta = {LED_DUTY_MAX, 0, LED_DUTY_MAX};

void led_init(led_t *led, uint32_t now_ms)
{
    *led = (led_t){.state = PS_SETUP, .state_since_ms = now_ms, .offline_since_ms = now_ms};
}

void led_detent(led_t *led, uint32_t now_ms)
{
    led->detent_at_ms = now_ms;
    led->detent_pending = true;
}

static led_rgb_t blue_pulse(uint32_t elapsed_ms, uint32_t half_period_ms)
{
    uint32_t phase = elapsed_ms % (half_period_ms * 2U);
    uint32_t ramp = phase < half_period_ms ? phase : half_period_ms * 2U - phase;
    uint32_t level = ramp * LED_DUTY_MAX / half_period_ms;
    return (led_rgb_t){0, 0, (uint16_t)(level * level / LED_DUTY_MAX)};
}

static led_rgb_t running_color(int32_t remaining_ms, uint16_t limit_s, uint32_t elapsed_ms)
{
    if (remaining_ms < 0) {
        return elapsed_ms % 500U < 250U ? red : off;
    }
    uint32_t limit_ms = (uint32_t)limit_s * 1000U;
    if ((uint32_t)remaining_ms > limit_ms * 3U / 10U) {
        return green;
    }
    return (uint32_t)remaining_ms >= limit_ms / 10U ? yellow : red;
}

led_rgb_t led_update(led_t *led, const proto_msg_t *snapshot, bool online, uint32_t now_ms)
{
    proto_state_t state = snapshot->u.state.state;
    if (led->state != state) {
        led->state = state;
        led->state_since_ms = now_ms;
    }
    if (led->online && !online) {
        led->offline_since_ms = now_ms;
    }
    led->online = online;
    if (led->detent_pending && now_ms - led->detent_at_ms >= 80U) {
        led->detent_pending = false;
    }
    if (!online && (now_ms - led->offline_since_ms) % 5000U < 120U) {
        return magenta;
    }

    uint32_t elapsed_ms = now_ms - led->state_since_ms;
    switch (state) {
    case PS_SETUP: return led->detent_pending ? off : blue;
    case PS_READY: return blue_pulse(elapsed_ms, 500U);
    case PS_RUN: return running_color(snapshot->u.state.remaining_ms, snapshot->u.state.limit_s, elapsed_ms);
    case PS_PAUSE: return blue_pulse(elapsed_ms, 1000U);
    case PS_OVER: return elapsed_ms < 3000U ? white : off;
    }
    return off;
}

led_rgb_t led_bench_color(uint32_t now_ms)
{
    switch (now_ms / 2000U % 7U) {
    case 0: return green;
    case 1: return yellow;
    case 2: return red;
    case 3: return blue;
    case 4: return white;
    case 5: return now_ms % 500U < 250U ? red : off;
    default: return blue_pulse(now_ms, 1000U);
    }
}
