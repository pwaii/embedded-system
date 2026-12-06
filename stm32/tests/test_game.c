#include "game.h"

/* Keep checks active when the host compiler defines NDEBUG for optimization. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void start_four_player_game(game_t *game, uint32_t now_ms)
{
    game_init(game, 0x12345678);
    game_events_t events = game_configure(game, 4, 20, now_ms);
    assert(events.result == GAME_OK && events.count == 1);
    assert(events.messages[0].u.state.state == PS_READY);
    assert(!events.messages[0].u.state.has_game);

    events = game_command(game, PC_START, now_ms);
    assert(events.result == GAME_OK && events.count == 2);
    assert(events.messages[0].type == PM_START);
    assert(events.messages[0].u.start.game_id == 0x12345678);
    assert(events.messages[1].type == PM_STATE);
    assert(events.messages[1].u.state.state == PS_RUN);
    assert(events.messages[1].u.state.remaining_ms == 20000);
}

static void check_wire_message(const proto_msg_t *message, const char *expected)
{
    char line[PROTO_MAX_LINE + 1];
    proto_msg_t parsed;
    assert(proto_format(message, line, sizeof(line)) > 0);
    assert(proto_parse_line(line, &parsed) == PP_OK && parsed.type == message->type);
    if (expected != NULL) {
        assert(strcmp(line, expected) == 0);
    }
}

static void test_local_setup_and_player_order(void)
{
    game_t game;
    game_init(&game, 0);
    assert(game_snapshot(&game, 20).u.state.remaining_ms == 60000);
    assert(game_command(&game, PC_NEXT, 20).result == GAME_BUSY);
    assert(game_rotate(&game, INT32_MAX, 20).messages[0].u.state.players == 6);
    assert(game_rotate(&game, -2, 20).messages[0].u.state.players == 4);
    assert(game_encoder_press(&game, 20).count == 0);
    assert(game_rotate(&game, INT32_MIN, 20).messages[0].u.state.limit_s == 10);
    assert(game_rotate(&game, 2, 20).messages[0].u.state.limit_s == 20);
    game_events_t events = game_encoder_press(&game, 100);
    check_wire_message(&events.messages[0], "START,00000000,4,20\n");
    assert(events.messages[1].u.state.has_game);
    assert(game_rotate(&game, 1, 200).count == 0);

    for (uint16_t turn = 1; turn <= 4; ++turn) {
        events = game_command(&game, PC_NEXT, 100 + turn * 4000U);
        assert(events.result == GAME_OK && events.count == 2);
        assert(events.messages[0].type == PM_TURN);
        assert(events.messages[0].u.turn.turn_no == turn);
        assert(events.messages[0].u.turn.player == turn);
        assert(events.messages[0].u.turn.duration_ms == 4000);
        assert(events.messages[1].u.state.turn_no == turn + 1);
        assert(events.messages[1].u.state.player == turn % 4 + 1);
        assert(events.messages[1].u.state.remaining_ms == 20000);
    }
}

static void test_pause_and_overtime(void)
{
    game_t game;
    start_four_player_game(&game, 1000);
    assert(game_configure(&game, 3, 17, 1000).result == GAME_RANGE);
    assert(game_configure(&game, 3, 15, 1000).result == GAME_BUSY);
    game_events_t events = game_encoder_press(&game, 6000);
    assert(events.messages[0].u.state.state == PS_PAUSE);
    assert(game_command(&game, PC_NEXT, 10000).result == GAME_BUSY);
    assert(game_snapshot(&game, 16000).u.state.remaining_ms == 15000);
    assert(game_encoder_press(&game, 16000).messages[0].u.state.state == PS_RUN);
    assert(game_snapshot(&game, 31000).u.state.remaining_ms == 0);
    assert(game_snapshot(&game, 36000).u.state.remaining_ms == -5000);
    events = game_command(&game, PC_NEXT, 36000);
    check_wire_message(&events.messages[0], "TURN,12345678,1,1,25000,5000\n");
    check_wire_message(&events.messages[1], "STATE,12345678,RUN,4,20,2,2,20000\n");
}

static void test_press_edge_lockout_and_stale_press(void)
{
    game_t game;
    start_four_player_game(&game, 1000);
    game_ky_press(&game, 3000);
    game_events_t events = game_ky_resolve(&game, false, 3300);
    check_wire_message(&events.messages[0], "TURN,12345678,1,1,2000,0\n");
    assert(events.messages[1].u.state.remaining_ms == 20000);
    game_ky_press(&game, 3599);
    assert(game_ky_resolve(&game, false, 3800).count == 0);
    game_ky_press(&game, 3800);
    assert(game_command(&game, PC_NEXT, 3810).messages[1].u.state.turn_no == 3);
    assert(game_ky_resolve(&game, false, 4000).count == 0);
    game_ky_press(&game, 4110);
    events = game_ky_resolve(&game, false, 4300);
    check_wire_message(&events.messages[0], "TURN,12345678,3,3,300,0\n");
}

static void test_end_while_paused_and_reset(void)
{
    game_t game;
    start_four_player_game(&game, 0);
    game_ky_press(&game, 8000);
    assert(game_command(&game, PC_PAUSE, 8200).result == GAME_OK);
    game_events_t events = game_ky_resolve(&game, true, 10000);
    assert(events.count == 3);
    check_wire_message(&events.messages[0], "TURN,12345678,1,1,8000,0\n");
    check_wire_message(&events.messages[1], "END,12345678,1,USER\n");
    assert(events.messages[2].u.state.state == PS_OVER);
    assert(game_snapshot(&game, 20000).u.state.remaining_ms == 12000);
    assert(game_ky_resolve(&game, false, 20400).count == 0);

    assert(game_configure(&game, 3, 90, 21000).messages[0].u.state.state == PS_READY);
    assert(game_rotate(&game, 1, 21100).messages[0].u.state.players == 4);
    events = game_command(&game, PC_START, 22000);
    assert(events.messages[0].u.start.game_id == 0x12345679);
    assert(game_command(&game, PC_NEXT, 23000).count == 2);
    assert(game_command(&game, PC_PAUSE, 24000).result == GAME_OK);
    events = game_command(&game, PC_RESET, 25000);
    assert(events.count == 2);
    check_wire_message(&events.messages[0], "END,12345679,1,RESET\n");
    check_wire_message(&events.messages[1], "STATE,-,SETUP,4,90,0,0,90000\n");
}

static void test_tick_rollover_and_wire_bounds(void)
{
    game_t game;
    start_four_player_game(&game, UINT32_MAX - 1000U);
    assert(game_command(&game, PC_PAUSE, UINT32_MAX - 500U).result == GAME_OK);
    assert(game_command(&game, PC_RESUME, 499).result == GAME_OK);
    game_events_t events = game_command(&game, PC_NEXT, 999);
    assert(events.messages[0].u.turn.duration_ms == 1000);

    const uint32_t late = 10000999U + 20000U;
    assert(game_snapshot(&game, late).u.state.remaining_ms == -9999999);
    events = game_command(&game, PC_NEXT, late);
    check_wire_message(&events.messages[0], "TURN,12345678,2,2,9999999,9999999\n");

    for (uint16_t turn = 3; turn <= 999; ++turn) {
        events = game_command(&game, PC_NEXT, late + turn * 100U);
        assert(events.messages[0].u.turn.turn_no == turn);
    }
    assert(events.count == 3);
    check_wire_message(&events.messages[1], "END,12345678,999,USER\n");
    assert(events.messages[2].u.state.state == PS_OVER);
    assert(game_command(&game, PC_NEXT, late + 100000U).result == GAME_BUSY);
}

int main(void)
{
    test_local_setup_and_player_order();
    test_pause_and_overtime();
    test_press_edge_lockout_and_stale_press();
    test_end_while_paused_and_reset();
    test_tick_rollover_and_wire_bounds();
    puts("5 game scenarios passed");
    return 0;
}
