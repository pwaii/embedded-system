#include "game.h"

enum {
    MIN_PLAYERS = 2,
    MAX_PLAYERS = 6,
    MIN_LIMIT_S = 10,
    MAX_LIMIT_S = 300,
    LIMIT_STEP_S = 5,
    TURN_LOCKOUT_MS = 300,
    MAX_TURN_NO = 999,
    MAX_WIRE_MS = 9999999
};

static bool game_active(const game_t *game)
{
    return game->state == PS_RUN || game->state == PS_PAUSE;
}

static uint32_t turn_limit_ms(const game_t *game)
{
    return (uint32_t)game->limit_s * 1000U;
}

static uint32_t elapsed_at(const game_t *game, uint32_t now_ms)
{
    if (game->state != PS_RUN) {
        return game->elapsed_ms;
    }

    /* Stop accumulating once all wire timing fields are saturated. Unsigned
     * subtraction also handles a tick wrap during a normal turn or pause. */
    uint32_t interval_ms = now_ms - game->running_since_ms;
    uint32_t room_ms = turn_limit_ms(game) + MAX_WIRE_MS - game->elapsed_ms;
    return game->elapsed_ms + (interval_ms < room_ms ? interval_ms : room_ms);
}

void game_init(game_t *game, uint32_t first_game_id)
{
    *game = (game_t){
        .state = PS_SETUP,
        .setup_field = GAME_EDIT_PLAYERS,
        .players = 4,
        .limit_s = 60,
        .next_game_id = first_game_id
    };
}

proto_msg_t game_snapshot(const game_t *game, uint32_t now_ms)
{
    return (proto_msg_t){
        .type = PM_STATE,
        .u.state = {
            .has_game = game_active(game) || game->state == PS_OVER,
            .game_id = game->game_id,
            .state = game->state,
            .players = game->players,
            .limit_s = game->limit_s,
            .turn_no = game->turn_no,
            .player = game->player,
            .remaining_ms = (int32_t)turn_limit_ms(game) - (int32_t)elapsed_at(game, now_ms)
        }
    };
}

static game_events_t report_state(const game_t *game, uint32_t now_ms)
{
    game_events_t events = {0};
    events.messages[events.count++] = game_snapshot(game, now_ms);
    return events;
}

static void leave_game(game_t *game, proto_state_t state)
{
    game->state = state;
    game->setup_field = GAME_EDIT_PLAYERS;
    game->game_id = 0;
    game->turn_no = 0;
    game->player = 0;
    game->elapsed_ms = 0;
    game->turn_lockout = false;
    game->press_pending = false;
}

game_events_t game_configure(game_t *game, uint8_t players, uint16_t limit_s, uint32_t now_ms)
{
    if (players < MIN_PLAYERS || players > MAX_PLAYERS || limit_s < MIN_LIMIT_S ||
        limit_s > MAX_LIMIT_S || limit_s % LIMIT_STEP_S != 0) {
        return (game_events_t){.result = GAME_RANGE};
    }
    if (game_active(game)) {
        return (game_events_t){.result = GAME_BUSY};
    }

    leave_game(game, PS_READY);
    game->players = players;
    game->limit_s = limit_s;
    return report_state(game, now_ms);
}

static game_events_t start_game(game_t *game, uint32_t now_ms)
{
    game->game_id = game->next_game_id++;
    game->state = PS_RUN;
    game->turn_no = 1;
    game->player = 1;
    game->running_since_ms = now_ms;

    game_events_t events = {0};
    events.messages[events.count++] = (proto_msg_t){
        .type = PM_START,
        .u.start = {game->game_id, game->players, game->limit_s}
    };
    events.messages[events.count++] = game_snapshot(game, now_ms);
    return events;
}

static proto_msg_t end_message(const game_t *game, uint16_t total_turns, proto_end_reason_t reason)
{
    return (proto_msg_t){
        .type = PM_END,
        .u.end = {game->game_id, total_turns, reason}
    };
}

static game_events_t finish_turn(game_t *game, uint32_t duration_ms, uint32_t now_ms, bool end_game)
{
    uint32_t limit_ms = turn_limit_ms(game);
    game_events_t events = {0};
    events.messages[events.count++] = (proto_msg_t){
        .type = PM_TURN,
        .u.turn = {
            .game_id = game->game_id,
            .turn_no = game->turn_no,
            .player = game->player,
            .duration_ms = duration_ms < MAX_WIRE_MS ? duration_ms : MAX_WIRE_MS,
            .overtime_ms = duration_ms > limit_ms ? duration_ms - limit_ms : 0
        }
    };
    game->press_pending = false;

    /* Closing on the last representable turn keeps records unique on the wire. */
    if (end_game || game->turn_no == MAX_TURN_NO) {
        game->elapsed_ms = duration_ms;
        game->state = PS_OVER;
        events.messages[events.count++] = end_message(game, game->turn_no, PR_USER);
    } else {
        game->turn_no++;
        game->player = game->player == game->players ? 1 : game->player + 1;
        game->elapsed_ms = 0;
        game->running_since_ms = now_ms;
        game->last_turn_end_ms = now_ms;
        game->turn_lockout = true;
    }

    events.messages[events.count++] = game_snapshot(game, now_ms);
    return events;
}

game_events_t game_command(game_t *game, proto_cmd_t command, uint32_t now_ms)
{
    switch (command) {
    case PC_START:
        if (game->state == PS_SETUP || game->state == PS_READY) {
            return start_game(game, now_ms);
        }
        break;
    case PC_PAUSE:
        if (game->state == PS_RUN) {
            game->elapsed_ms = elapsed_at(game, now_ms);
            game->state = PS_PAUSE;
            return report_state(game, now_ms);
        }
        break;
    case PC_RESUME:
        if (game->state == PS_PAUSE) {
            game->running_since_ms = now_ms;
            game->state = PS_RUN;
            return report_state(game, now_ms);
        }
        break;
    case PC_END:
        if (game_active(game)) {
            return finish_turn(game, elapsed_at(game, now_ms), now_ms, true);
        }
        break;
    case PC_RESET: {
        game_events_t events = {0};
        if (game_active(game)) {
            events.messages[events.count++] = end_message(game, game->turn_no - 1, PR_RESET);
        }
        leave_game(game, PS_SETUP);
        events.messages[events.count++] = game_snapshot(game, now_ms);
        return events;
    }
    case PC_NEXT:
        if (game->state == PS_RUN) {
            return finish_turn(game, elapsed_at(game, now_ms), now_ms, false);
        }
        break;
    default:
        return (game_events_t){.result = GAME_RANGE};
    }
    return (game_events_t){.result = GAME_BUSY};
}

static uint16_t edit_value(uint16_t current, int32_t detents, int step, uint16_t low, uint16_t high)
{
    int64_t value = current + (int64_t)detents * step;
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return (uint16_t)value;
}

game_events_t game_rotate(game_t *game, int32_t detents, uint32_t now_ms)
{
    if ((game->state != PS_SETUP && game->state != PS_READY) || detents == 0) {
        return (game_events_t){0};
    }

    game->state = PS_SETUP;
    if (game->setup_field == GAME_EDIT_PLAYERS) {
        game->players = (uint8_t)edit_value(game->players, detents, 1, MIN_PLAYERS, MAX_PLAYERS);
    } else {
        game->limit_s = edit_value(game->limit_s, detents, LIMIT_STEP_S, MIN_LIMIT_S, MAX_LIMIT_S);
    }
    return report_state(game, now_ms);
}

game_events_t game_encoder_press(game_t *game, uint32_t now_ms)
{
    switch (game->state) {
    case PS_SETUP:
        if (game->setup_field == GAME_EDIT_PLAYERS) {
            game->setup_field = GAME_EDIT_LIMIT;
            return (game_events_t){0};
        }
        return start_game(game, now_ms);
    case PS_READY:
        return start_game(game, now_ms);
    case PS_RUN:
        return game_command(game, PC_PAUSE, now_ms);
    case PS_PAUSE:
        return game_command(game, PC_RESUME, now_ms);
    case PS_OVER:
        return game_command(game, PC_RESET, now_ms);
    }
    return (game_events_t){0};
}

void game_ky_press(game_t *game, uint32_t pressed_at_ms)
{
    if (game->press_pending || (!game_active(game) && game->state != PS_OVER)) {
        return;
    }
    if (game_active(game) && game->turn_lockout) {
        uint32_t since_end_ms = pressed_at_ms - game->last_turn_end_ms;
        if (since_end_ms < TURN_LOCKOUT_MS || since_end_ms > UINT32_MAX - TURN_LOCKOUT_MS) {
            return;
        }
        game->turn_lockout = false;
    }

    game->press_pending = true;
    game->pressed_while_running = game->state == PS_RUN;
    /* A GPIO edge may arrive as the foreground processes a resume command. */
    game->pressed_elapsed_ms = game->pressed_while_running &&
        pressed_at_ms - game->running_since_ms > UINT32_MAX - TURN_LOCKOUT_MS
        ? game->elapsed_ms : elapsed_at(game, pressed_at_ms);
}

void game_ky_cancel(game_t *game)
{
    game->press_pending = false;
}

game_events_t game_ky_resolve(game_t *game, bool long_press, uint32_t now_ms)
{
    if (!game->press_pending) {
        return (game_events_t){0};
    }
    game->press_pending = false;

    if (game->state == PS_OVER) {
        return game_command(game, PC_RESET, now_ms);
    }
    if ((long_press && game_active(game)) ||
        (game->pressed_while_running && game->state == PS_RUN)) {
        return finish_turn(game, game->pressed_elapsed_ms, now_ms, long_press);
    }
    return (game_events_t){0};
}
