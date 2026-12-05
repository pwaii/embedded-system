#include "board_config.h"
#include "input.h"
#include "led.h"
#include "link.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char lines[2][64][PROTO_MAX_LINE + 1];
    unsigned count[2];
    bool bridge_blocked;
} wire_t;

static bool record_line(void *context, link_port_t port, const char *line, uint8_t length)
{
    wire_t *wire = context;
    if (port == LINK_BRIDGE && wire->bridge_blocked) {
        return false;
    }
    assert(length <= PROTO_MAX_LINE && wire->count[port] < 64);
    char *output = wire->lines[port][wire->count[port]++];
    memcpy(output, line, length);
    output[length] = '\0';
    proto_msg_t parsed;
    assert(proto_parse_line(output, &parsed) == PP_OK);
    return true;
}

static void receive(link_t *link, const char *line, uint32_t now_ms)
{
    while (*line) {
        link_receive(link, *line++, now_ms);
    }
    link_service(link, now_ms);
}

static unsigned count_type(const wire_t *wire, link_port_t port, const char *prefix)
{
    unsigned matches = 0;
    for (unsigned i = 0; i < wire->count[port]; ++i) {
        if (!strncmp(wire->lines[port][i], prefix, strlen(prefix))) {
            ++matches;
        }
    }
    return matches;
}

static void test_inputs(void)
{
    input_t input;
    const input_edge_t released = {0, false};
    const uint32_t start = UINT32_MAX - 1U;
    input_init(&input, start, released, released);
    assert(input_update(&input, 1, start + BOARD_ENCODER_COUNTS_PER_DETENT - 1U,
                        released, released).detents == 0);
    assert(input_update(&input, 2, start + BOARD_ENCODER_COUNTS_PER_DETENT,
                        released, released).detents == BOARD_ENCODER_SIGN);
    assert(input_update(&input, 3, start, released, released).detents == -BOARD_ENCODER_SIGN);

    input_edge_t enc = {100, true};
    input_edge_t ky = {100, true};
    assert(input_update(&input, 100, start, enc, ky).buttons == INPUT_KY_EDGE);
    ky = (input_edge_t){109, false};
    assert(input_update(&input, 109, start, enc, ky).buttons == INPUT_KY_CANCEL);
    ky = (input_edge_t){112, true};
    assert(input_update(&input, 129, start, enc, ky).buttons == INPUT_KY_EDGE);
    assert(input_update(&input, 130, start, enc, ky).buttons == INPUT_ENCODER_PRESS);
    assert(input_update(&input, 142, start, enc, ky).buttons == 0);
    ky = (input_edge_t){2111, false};
    assert(input_update(&input, 2112, start, enc, ky).buttons == 0);
    assert(input_update(&input, 2141, start, enc, ky).buttons == INPUT_KY_SHORT);

    ky = (input_edge_t){2200, true};
    assert(input_update(&input, 2200, start, enc, ky).buttons == INPUT_KY_EDGE);
    assert(input_update(&input, 4199, start, enc, ky).buttons == 0);
    assert(input_update(&input, 4200, start, enc, ky).buttons == INPUT_KY_LONG);
    ky = (input_edge_t){4500, false};
    assert(input_update(&input, 4530, start, enc, ky).buttons == 0);
}

static void test_led_patterns(void)
{
    led_t led;
    led_init(&led, 0);
    proto_msg_t snapshot = {.type = PM_STATE, .u.state = {.state = PS_SETUP, .limit_s = 20}};
    assert(led_update(&led, &snapshot, false, 200).blue == LED_DUTY_MAX);
    led_detent(&led, 200);
    assert(led_update(&led, &snapshot, false, 279).blue == 0);
    assert(led_update(&led, &snapshot, false, 280).blue == LED_DUTY_MAX);
    led_rgb_t color = led_update(&led, &snapshot, false, 5000);
    assert(color.red == LED_DUTY_MAX && color.blue == LED_DUTY_MAX);

    snapshot.u.state.state = PS_RUN;
    snapshot.u.state.remaining_ms = 6001;
    color = led_update(&led, &snapshot, true, 6000);
    assert(color.red == 0 && color.green == LED_DUTY_MAX);
    snapshot.u.state.remaining_ms = 6000;
    color = led_update(&led, &snapshot, true, 6001);
    assert(color.red == LED_DUTY_MAX && color.green == LED_DUTY_MAX);
    snapshot.u.state.remaining_ms = 1999;
    color = led_update(&led, &snapshot, true, 6002);
    assert(color.red == LED_DUTY_MAX && color.green == 0);
    snapshot.u.state.remaining_ms = -1;
    assert(led_update(&led, &snapshot, true, 6250).red == 0);
    assert(led_update(&led, &snapshot, true, 6500).red == LED_DUTY_MAX);
    snapshot.u.state.state = PS_PAUSE;
    assert(led_update(&led, &snapshot, true, 7000).blue == 0);
    assert(led_update(&led, &snapshot, true, 8000).blue == LED_DUTY_MAX);
    snapshot.u.state.state = PS_OVER;
    assert(led_update(&led, &snapshot, true, 9000).blue == LED_DUTY_MAX);
    assert(led_update(&led, &snapshot, true, 12000).blue == 0);
}

static void test_link_control_and_telemetry(void)
{
    game_t game;
    link_t link;
    wire_t wire = {0};
    game_init(&game, 0x100U);
    link_init(&link, &game, record_line, &wire, true, 0);
    link_service(&link, 0);
    assert(!strcmp(wire.lines[LINK_BRIDGE][0], "HELLO,STM,1.1\n"));
    assert(!strcmp(wire.lines[LINK_USB][0], "STATE,-,SETUP,4,60,0,0,60000\n"));
    receive(&link, "HELLO,ESP,1.1\r\nWIFI,1\nCFG,4,20\nCMD,START\n", 10);
    assert(count_type(&wire, LINK_BRIDGE, "HELLO,") == 2);
    assert(count_type(&wire, LINK_BRIDGE, "ACK,CFG") == 1);
    assert(count_type(&wire, LINK_USB, "START,00000100,4,20") == 1);
    assert(link_online(&link, 10));
    receive(&link, "CFG,4,13\nCFG,3,30\nCMD,PAUSE\nCMD,NEXT\nCMD,RESUME\nCMD,END\n", 90);
    assert(count_type(&wire, LINK_BRIDGE, "ERR,CFG,RANGE") == 1);
    assert(count_type(&wire, LINK_BRIDGE, "ERR,CFG,BUSY") == 1);
    assert(count_type(&wire, LINK_BRIDGE, "ERR,CMD,BUSY") == 1);
    assert(count_type(&wire, LINK_USB, "ACK,") == 0);
    assert(count_type(&wire, LINK_USB, "ERR,") == 0);
    unsigned n = wire.count[LINK_BRIDGE];
    assert(!strcmp(wire.lines[LINK_BRIDGE][n - 3], "TURN,00000100,1,1,80,0\n"));
    assert(!strcmp(wire.lines[LINK_BRIDGE][n - 2], "END,00000100,1,USER\n"));
    assert(!strcmp(wire.lines[LINK_BRIDGE][n - 1], "STATE,00000100,OVER,4,20,1,1,19920\n"));
    assert(link_online(&link, 12089));
    assert(!link_online(&link, 12090));
    receive(&link, "HELLO,ESP,1.1\n", 12091);
    assert(!link_online(&link, 12091));
    receive(&link, "WIFI,1\nWIFI,0\n", 12092);
    assert(!link_online(&link, 12092));
}

static void test_retries_and_backpressure(void)
{
    game_t game;
    link_t link;
    wire_t wire = {.bridge_blocked = true};
    game_init(&game, 0x200U);
    link_init(&link, &game, record_line, &wire, true, 0);
    receive(&link, "CMD,START\nCMD,NEXT\n", 100);
    assert(wire.count[LINK_BRIDGE] == 0 && count_type(&wire, LINK_USB, "TURN,") == 1);
    wire.bridge_blocked = false;
    link_service(&link, 110);
    assert(count_type(&wire, LINK_BRIDGE, "TURN,") == 1);
    link_service(&link, 609);
    assert(count_type(&wire, LINK_BRIDGE, "TURN,") == 1);
    link_service(&link, 610);
    assert(count_type(&wire, LINK_BRIDGE, "TURN,") == 2);
    receive(&link, "ACK,TURN,2\n", 800);
    link_service(&link, 1110);
    assert(count_type(&wire, LINK_BRIDGE, "TURN,") == 3);
    link_service(&link, 1610);
    assert(link.pending_count == 0 && count_type(&wire, LINK_BRIDGE, "TURN,") == 3);
    assert(count_type(&wire, LINK_USB, "TURN,") == 1);

    receive(&link, "CMD,NEXT\nACK,TURN,2\n", 1700);
    /* The service sends queued frames after RX. An ACK for an unsent TURN is ignored. */
    assert(link.pending_count == 1);
    receive(&link, "ACK,TURN,2\n", 1701);
    link_service(&link, 2400);
    assert(link.pending_count == 0 && count_type(&wire, LINK_BRIDGE, "TURN,") == 4);
    assert(count_type(&wire, LINK_USB, "STATE,") == 5);
}

static void test_serial_recovery(void)
{
    game_t game;
    link_t link;
    wire_t wire = {0};
    game_init(&game, 1);
    link_init(&link, &game, record_line, &wire, false, 0);
    receive(&link, "CFG,4,20\nCMD,ST\rART\n", 1);
    assert(game.state == PS_READY);
    receive(&link, "CMD,STARTxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n", 2);
    assert(game.state == PS_READY);
    receive(&link, "BAD,1\nACK,WHAT\nERR,WHAT,WHAT\n", 3);
    assert(count_type(&wire, LINK_BRIDGE, "ERR,") == 1);
    receive(&link, "CMD,ST", 4);
    link_rx_lost(&link);
    receive(&link, "ART\nCMD,START\r\n", 5);
    assert(game.state == PS_RUN);
    assert(count_type(&wire, LINK_BRIDGE, "START,") == 1);
    assert(wire.count[LINK_USB] == 0);
}

int main(void)
{
    test_inputs();
    test_led_patterns();
    test_link_control_and_telemetry();
    test_retries_and_backpressure();
    test_serial_recovery();
    puts("5 firmware integration scenarios passed");
    return 0;
}
